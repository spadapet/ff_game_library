#include "pch.h"
#include "base/assert.h"
#include "base/assert_check.h"
#include "base/string.h"
#include "base/timer.h"
#include "dx12/dx12_descriptor_allocator.h"
#include "dx12/dx12_globals.h"
#include "dx12/dx12_internal.h"
#include "dx12/dx12_queue.h"
#include "dx12/dx12_target_window.h"

// Both are re-read whenever a window message reports a possible display change, so a failed query
// keeps the current value: a transient failure during a display change must not rebuild the swap
// chain at a default and then rebuild it back.
static double query_dpi_scale(const ff_dx12_target_window* target)
{
    const UINT dpi = GetDpiForWindow(target->hwnd);
    const double dpi_scale = dpi ? (double)dpi / (double)USER_DEFAULT_SCREEN_DPI : target->dpi_scale;
    return dpi_scale > 1.0 ? dpi_scale : 1.0;
}

static ff_dx12_rotation query_rotation(const ff_dx12_target_window* target)
{
    ff_dx12_rotation rotation = target->rotation;
    HMONITOR monitor = MonitorFromWindow(target->hwnd, MONITOR_DEFAULTTONEAREST);
    MONITORINFOEXW monitor_info = { .cbSize = sizeof(monitor_info) };
    DEVMODEW mode = { .dmSize = sizeof(mode) };

    if (monitor && GetMonitorInfoW(monitor, (MONITORINFO*)&monitor_info) &&
        EnumDisplaySettingsW(monitor_info.szDevice, ENUM_CURRENT_SETTINGS, &mode))
    {
        internal_ff_dx12_rotation_from_display_orientation(mode.dmDisplayOrientation, &rotation);
    }

    return rotation;
}

bool internal_ff_dx12_rotation_from_display_orientation(DWORD orientation, ff_dx12_rotation* rotation)
{
    FF_ASSERT_RET_VAL(rotation, false);

    switch (orientation)
    {
        case DMDO_DEFAULT:
            *rotation = ff_dx12_rotation_none;
            return true;

        case DMDO_90:
            *rotation = ff_dx12_rotation_90;
            return true;

        case DMDO_180:
            *rotation = ff_dx12_rotation_180;
            return true;

        case DMDO_270:
            *rotation = ff_dx12_rotation_270;
            return true;

        default:
            return false;
    }
}

DXGI_MODE_ROTATION internal_ff_dx12_rotation_to_dxgi(ff_dx12_rotation rotation)
{
    switch (rotation)
    {
        case ff_dx12_rotation_none:
            return DXGI_MODE_ROTATION_IDENTITY;

        case ff_dx12_rotation_90:
            return DXGI_MODE_ROTATION_ROTATE270;

        case ff_dx12_rotation_180:
            return DXGI_MODE_ROTATION_ROTATE180;

        case ff_dx12_rotation_270:
            return DXGI_MODE_ROTATION_ROTATE90;

        default:
            FF_DEBUG_FAIL();
            return DXGI_MODE_ROTATION_UNSPECIFIED;
    }
}

static bool apply_rotation(ff_dx12_target_window* target)
{
    if (FAILED(IDXGISwapChain4_SetRotation(target->swap_chain,
        internal_ff_dx12_rotation_to_dxgi(target->rotation))))
    {
        ff_dx12_device_fatal_error(FF_SVL("Swap chain rotation failed"));
        return false;
    }

    return true;
}

uint32_t ff_dx12_target_window_pacing_latency(const ff_dx12_target_window* target)
{
    FF_ASSERT_RET_VAL(target, 1);
    return internal_ff_dx12_pacing_latency(&target->pacing);
}

bool ff_dx12_target_window_pacing_vsync(const ff_dx12_target_window* target)
{
    FF_ASSERT_RET_VAL(target, true);
    return internal_ff_dx12_pacing_vsync(&target->pacing);
}

double ff_dx12_target_window_pacing_average_seconds(const ff_dx12_target_window* target)
{
    FF_ASSERT_RET_VAL(target, 0.0);
    return target->pacing.average_seconds;
}

uint64_t ff_dx12_target_window_pacing_late_frames(const ff_dx12_target_window* target)
{
    FF_ASSERT_RET_VAL(target, 0);
    return target->pacing.total_late_frames;
}

uint64_t ff_dx12_target_window_pacing_idle_late_frames(const ff_dx12_target_window* target)
{
    FF_ASSERT_RET_VAL(target, 0);
    return target->pacing.total_idle_late_frames;
}

size_t ff_dx12_target_window_pacing_stage(const ff_dx12_target_window* target)
{
    FF_ASSERT_RET_VAL(target, 0);
    return target->pacing.stage;
}

DXGI_FORMAT ff_dx12_target_window_format(void)
{
    return DXGI_FORMAT_B8G8R8A8_UNORM;
}

static void reset_pacing(ff_dx12_target_window* target)
{
    internal_ff_dx12_pacing_init(&target->pacing, internal_ff_dx12_pacing_refresh_seconds(target->hwnd),
        target->pacing.mode);
}

static void close_latency_handle(ff_dx12_target_window* target)
{
    if (target->latency_handle)
    {
        CloseHandle(target->latency_handle);
        target->latency_handle = NULL;
    }
}

// Drops every reference this object holds to the swap chain's buffers. ResizeBuffers fails unless
// all of them are gone, and ff_dx12_resource_destroy only defers the Release onto the keep-alive
// list, so the caller must also drain that list before resizing.
static void destroy_back_buffers(ff_dx12_target_window* target)
{
    for (size_t i = 0; i < target->back_buffers_created; i++)
    {
        ff_dx12_resource_destroy(&target->back_buffers[i]);
    }

    target->back_buffers_created = 0;
}

static bool create_back_buffers(ff_dx12_target_window* target)
{
    FF_ASSERT_RET_VAL(!target->back_buffers_created, false);

    for (size_t i = 0; i < FF_DX12_TARGET_WINDOW_BUFFER_COUNT; i++)
    {
        ID3D12Resource* resource = NULL;
        if (FAILED(IDXGISwapChain4_GetBuffer(target->swap_chain, (UINT)i, &IID_ID3D12Resource, (void**)&resource)))
        {
            destroy_back_buffers(target);
            ff_dx12_device_fatal_error(FF_SVL("Swap chain get buffer failed"));
            return false;
        }

        wchar_t name[64];
        _snwprintf_s(name, _countof(name), _TRUNCATE, L"Swap chain back buffer %zu", i);

        ff_arena_declare_stack(name_arena, 256);
        ff_string_view utf8_name = ff_wide_to_utf8(ff_wz_view(name), &name_arena, true);
        const bool init_ok = ff_dx12_resource_init_external(&target->back_buffers[i], utf8_name, resource);
        ff_arena_destroy(&name_arena);

        // init_external takes its own reference, so this one is always dropped.
        ID3D12Resource_Release(resource);

        if (!init_ok)
        {
            destroy_back_buffers(target);
            return false;
        }

        // Counted as created only once init succeeded, so a partial failure never destroys an
        // entry that was never initialized.
        target->back_buffers_created = i + 1;

        ff_dx12_resource_create_target_view(&target->back_buffers[i],
            ff_dx12_descriptor_range_cpu_handle(&target->views, i), 0, 1, 0);
    }

    return true;
}

static bool apply_latency(ff_dx12_target_window* target)
{
    close_latency_handle(target);

    if (FAILED(IDXGISwapChain4_SetMaximumFrameLatency(target->swap_chain,
        ff_dx12_target_window_pacing_latency(target))))
    {
        ff_dx12_device_fatal_error(FF_SVL("Swap chain failed to set frame latency"));
        return false;
    }

    target->latency_handle = IDXGISwapChain4_GetFrameLatencyWaitableObject(target->swap_chain);
    return true;
}

static bool create_swap_chain(ff_dx12_target_window* target, size_t width, size_t height)
{
    DXGI_SWAP_CHAIN_DESC1 desc = { 0 };
    desc.Width = (UINT)width;
    desc.Height = (UINT)height;
    desc.Format = ff_dx12_target_window_format();
    desc.SampleDesc.Count = 1;
    desc.BufferCount = FF_DX12_TARGET_WINDOW_BUFFER_COUNT;
    desc.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    desc.Scaling = DXGI_SCALING_NONE;
    desc.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
    desc.AlphaMode = DXGI_ALPHA_MODE_IGNORE;
    desc.Flags = DXGI_SWAP_CHAIN_FLAG_FRAME_LATENCY_WAITABLE_OBJECT;

    ID3D12CommandQueue* command_queue = ff_dx12_queue_command_queue(ff_dx12_direct_queue());
    FF_ASSERT_RET_VAL(command_queue, false);

    IDXGISwapChain1* new_swap_chain = NULL;
    if (FAILED(IDXGIFactory6_CreateSwapChainForHwnd(ff_dx12_factory(), (IUnknown*)command_queue,
        target->hwnd, &desc, NULL, NULL, &new_swap_chain)))
    {
        ff_dx12_device_fatal_error(FF_SVL("Swap chain creation failed"));
        return false;
    }

    HRESULT hr = IDXGISwapChain1_QueryInterface(new_swap_chain, &IID_IDXGISwapChain4, (void**)&target->swap_chain);
    IDXGISwapChain1_Release(new_swap_chain);

    if (FAILED(hr))
    {
        target->swap_chain = NULL;
        ff_dx12_device_fatal_error(FF_SVL("Swap chain creation failed"));
        return false;
    }

    // The swap chain, not DXGI, owns window mode changes here: full screen is a borderless window
    // style handled by the window layer, so DXGI must not react to alt-enter or window changes.
    IDXGIFactory6_MakeWindowAssociation(ff_dx12_factory(), target->hwnd, DXGI_MWA_NO_WINDOW_CHANGES);

    return true;
}

bool ff_dx12_target_window_init(ff_dx12_target_window* target, HWND hwnd)
{
    FF_ASSERT_RET_VAL(target && hwnd && IsWindow(hwnd), false);

    *target = (ff_dx12_target_window)
    {
        .hwnd = hwnd,
        .pacing = { .mode = ff_dx12_pacing_mode_aggressive },
    };
    reset_pacing(target);

    target->views = ff_dx12_cpu_descriptor_allocator_alloc(ff_dx12_cpu_target_descriptors(),
        FF_DX12_TARGET_WINDOW_BUFFER_COUNT);

    if (!ff_dx12_descriptor_range_valid(&target->views))
    {
        *target = (ff_dx12_target_window){ 0 };
        return false;
    }

    RECT rect = { 0 };
    GetClientRect(hwnd, &rect);

    if (!ff_dx12_target_window_set_size(target, (size_t)(rect.right - rect.left), (size_t)(rect.bottom - rect.top)))
    {
        ff_dx12_target_window_destroy(target);
        return false;
    }

    internal_ff_dx12_add_device_child(&target->device_child, target, ff_dx12_device_child_type_target_window);

    return true;
}

void ff_dx12_target_window_destroy(ff_dx12_target_window* target)
{
    FF_CHECK_RET(target);

    // Must happen before the object dies, or the deferred queue would hold a pointer to it.
    ff_dx12_cancel_deferred_target(target);

    internal_ff_dx12_remove_device_child(&target->device_child);

    // The GPU may still be presenting from these buffers, and the swap chain is about to go away,
    // so everything has to be retired before the references are dropped.
    ff_dx12_wait_for_idle();

    destroy_back_buffers(target);
    close_latency_handle(target);
    ff_dx12_descriptor_range_free(&target->views);

    if (target->swap_chain)
    {
        IDXGISwapChain4_Release(target->swap_chain);
        target->swap_chain = NULL;
    }

    *target = (ff_dx12_target_window){ 0 };
}

bool ff_dx12_target_window_valid(const ff_dx12_target_window* target)
{
    return target && target->swap_chain &&
        target->back_buffers_created == FF_DX12_TARGET_WINDOW_BUFFER_COUNT &&
        ff_dx12_device_valid();
}

bool ff_dx12_target_window_set_size(ff_dx12_target_window* target, size_t width, size_t height)
{
    FF_ASSERT_RET_VAL(target && target->hwnd, false);

    // Tears down back buffers and waits for idle, so the window thread must go through
    // ff_dx12_defer_resize_target instead of calling this directly.
    FF_DX12_ASSERT_OWNER();

    const ff_dx12_target_size size =
    {
        .pixel_size = ff_point_size_make(width ? width : 1, height ? height : 1),
        .rotation = query_rotation(target),
        .dpi_scale = query_dpi_scale(target),
    };
    const ff_point_size physical_size = ff_dx12_target_size_physical_pixel_size(size);

    target->dpi_scale = size.dpi_scale;

    // Nothing to do only when the swap chain is fully built at this size already. A previous
    // failure can leave the buffers missing at the right size, which still needs a rebuild.
    // DPI only scales drawing and never a buffer, so it alone is no reason to rebuild.
    const bool size_changed = size.pixel_size.x != target->width || size.pixel_size.y != target->height ||
        size.rotation != target->rotation;
    const bool fully_built = target->swap_chain &&
        target->back_buffers_created == FF_DX12_TARGET_WINDOW_BUFFER_COUNT;
    FF_CHECK_RET_VAL(size_changed || !fully_built, true);

    // ResizeBuffers requires every reference to the old buffers to be gone. Destroying them only
    // queues the Release on the keep-alive list, so the list has to be drained too; wait_for_idle
    // does both, and is also what makes it safe for the GPU to stop using them.
    ff_dx12_wait_for_idle();
    destroy_back_buffers(target);
    close_latency_handle(target);

    target->width = size.pixel_size.x;
    target->height = size.pixel_size.y;
    target->rotation = size.rotation;

    if (target->swap_chain)
    {
        DXGI_SWAP_CHAIN_DESC1 desc;
        if (FAILED(IDXGISwapChain4_GetDesc1(target->swap_chain, &desc)) ||
            FAILED(IDXGISwapChain4_ResizeBuffers(target->swap_chain, FF_DX12_TARGET_WINDOW_BUFFER_COUNT,
                (UINT)physical_size.x, (UINT)physical_size.y, desc.Format, desc.Flags)))
        {
            ff_dx12_device_fatal_error(FF_SVL("Swap chain resize failed"));
            return false;
        }
    }
    else if (!create_swap_chain(target, physical_size.x, physical_size.y))
    {
        return false;
    }

    // Resizing invalidates the in-flight measurements, since frame times spanning a resize say
    // nothing about how the new size performs. The learned stage is kept: a machine that could not
    // hold stage 0 a moment ago is unlikely to manage it now that it has more pixels to fill.
    // The monitor may also have changed, so re-read its refresh rate.
    target->pacing.refresh_seconds = internal_ff_dx12_pacing_refresh_seconds(target->hwnd);
    internal_ff_dx12_pacing_interrupt(&target->pacing);

    return apply_rotation(target) && apply_latency(target) && create_back_buffers(target);
}

size_t ff_dx12_target_window_width(const ff_dx12_target_window* target)
{
    FF_ASSERT_RET_VAL(target, 0);
    return target->width;
}

ff_dx12_target_size ff_dx12_target_window_size(const ff_dx12_target_window* target)
{
    FF_ASSERT_RET_VAL(target, ((ff_dx12_target_size){ 0 }));

    return (ff_dx12_target_size)
    {
        .pixel_size = ff_point_size_make(target->width, target->height),
        .rotation = target->rotation,
        .dpi_scale = target->dpi_scale,
    };
}

size_t ff_dx12_target_window_height(const ff_dx12_target_window* target)
{
    FF_ASSERT_RET_VAL(target, 0);
    return target->height;
}

void ff_dx12_target_window_handle_message(ff_dx12_target_window* target, UINT msg)
{
    FF_ASSERT_RET(target);
    FF_CHECK_RET(msg == WM_SIZE || msg == WM_MOVE || msg == WM_EXITSIZEMOVE ||
        msg == WM_DISPLAYCHANGE || msg == WM_DPICHANGED);

    // A minimized window reports an empty client area, and shrinking the swap chain to match would
    // only force another rebuild on restore.
    RECT client;
    FF_CHECK_RET(target->hwnd && !IsIconic(target->hwnd) && GetClientRect(target->hwnd, &client));

    ff_dx12_defer_resize_target(target, (size_t)(client.right - client.left), (size_t)(client.bottom - client.top));
}

size_t ff_dx12_target_window_buffer_count(const ff_dx12_target_window* target)
{
    FF_ASSERT_RET_VAL(target && target->swap_chain, 0);

    DXGI_SWAP_CHAIN_DESC desc;
    FF_CHECK_RET_VAL(SUCCEEDED(IDXGISwapChain4_GetDesc(target->swap_chain, &desc)), 0);

    return (size_t)desc.BufferCount;
}

ff_dx12_resource* ff_dx12_target_window_resource(ff_dx12_target_window* target)
{
    FF_ASSERT_RET_VAL(ff_dx12_target_window_valid(target), NULL);

    const UINT index = IDXGISwapChain4_GetCurrentBackBufferIndex(target->swap_chain);
    FF_ASSERT_RET_VAL(index < FF_DX12_TARGET_WINDOW_BUFFER_COUNT, NULL);

    return &target->back_buffers[index];
}

D3D12_CPU_DESCRIPTOR_HANDLE ff_dx12_target_window_view(ff_dx12_target_window* target)
{
    const D3D12_CPU_DESCRIPTOR_HANDLE empty = { 0 };
    FF_ASSERT_RET_VAL(ff_dx12_target_window_valid(target), empty);

    const UINT index = IDXGISwapChain4_GetCurrentBackBufferIndex(target->swap_chain);
    FF_ASSERT_RET_VAL(index < FF_DX12_TARGET_WINDOW_BUFFER_COUNT, empty);

    return ff_dx12_descriptor_range_cpu_handle(&target->views, index);
}

ff_dx12_target_range ff_dx12_target_window_range(const ff_dx12_target_window* target)
{
    FF_ASSERT_RET_VAL(target, ((ff_dx12_target_range) { 0 }));

    ff_dx12_target_range range =
    {
        .array_start = 0,
        .array_size = 1,
        .mip_start = 0,
        .mip_size = 1,
    };

    return range;
}

void ff_dx12_target_window_clear(ff_dx12_target_window* target, ff_dx12_commands* commands, const float color[4])
{
    FF_CHECK_RET(ff_dx12_target_window_valid(target) && commands && color);

    ff_dx12_commands_clear_target(commands, ff_dx12_target_window_resource(target),
        ff_dx12_target_window_view(target), color);
}

void ff_dx12_target_window_discard(ff_dx12_target_window* target, ff_dx12_commands* commands)
{
    FF_CHECK_RET(ff_dx12_target_window_valid(target) && commands);
    ff_dx12_commands_discard_target(commands, ff_dx12_target_window_resource(target));
}

bool ff_dx12_target_window_begin_render(ff_dx12_target_window* target, ff_dx12_commands* commands, const float* clear_color)
{
    FF_CHECK_RET_VAL(ff_dx12_target_window_valid(target) && commands, false);

    if (clear_color)
    {
        FF_ASSERT_MSG(!clear_color[0] && !clear_color[1] && !clear_color[2] && clear_color[3] == 1.0f,
            "Swap chain render targets must be cleared to black");
        ff_dx12_target_window_clear(target, commands, clear_color);
    }
    else
    {
        ff_dx12_target_window_discard(target, commands);
    }

    return true;
}

static bool update_pacing(ff_dx12_target_window* target, double busy_seconds)
{
    const int64_t now = ff_timer_perf_counter();
    const int64_t last = target->pacing.last_tick;
    const uint32_t latency_before = internal_ff_dx12_pacing_latency(&target->pacing);
    target->pacing.last_tick = now;

    // The first frame after init, a resize or a reset has no previous tick to measure against.
    FF_CHECK_RET_VAL(last, true);

    double frame_seconds = (double)(now - last) / ff_timer_perf_frequency();

    // After a missed vblank the latency handle is already signaled, so the following frame does
    // not block and is measured back-to-back with this one. That is the tail of one long frame,
    // not a genuinely fast frame, and feeding it in as-is is what made the old ladder see
    // above-refresh frame rates and oscillate. Charge it at the refresh interval instead.
    if (target->pacing.mode == ff_dx12_pacing_mode_conservative &&
        frame_seconds < target->pacing.refresh_seconds)
    {
        frame_seconds = target->pacing.refresh_seconds;
    }

    FF_CHECK_RET_VAL(internal_ff_dx12_pacing_add_frame_busy(&target->pacing, frame_seconds, busy_seconds), true);

    if (target->pacing.mode == ff_dx12_pacing_mode_aggressive &&
        latency_before == internal_ff_dx12_pacing_latency(&target->pacing))
    {
        return true;
    }

    return apply_latency(target);
}

bool ff_dx12_target_window_end_render(ff_dx12_target_window* target, ff_dx12_commands* commands)
{
    FF_CHECK_RET_VAL(ff_dx12_target_window_valid(target) && commands, false);

    // Pacing the CPU against the frame latency handle is the one place a wait on the GPU belongs.
    // It happens before this frame's work is submitted, so it never stalls in the middle of one.
    //
    // Time spent blocked here is not the app being slow, so it is measured and excluded from what
    // the pacing ladder blames on the app.
    const int64_t wait_start = ff_timer_perf_counter();

    if (target->latency_handle && WaitForSingleObjectEx(target->latency_handle, INFINITE, FALSE) == WAIT_FAILED)
    {
        ff_dx12_device_fatal_error(FF_SVL("Frame latency wait failed"));
        return false;
    }

    const double wait_seconds = (double)(ff_timer_perf_counter() - wait_start) / ff_timer_perf_frequency();

    ff_dx12_commands_resource_state(commands, ff_dx12_target_window_resource(target),
        D3D12_RESOURCE_STATE_PRESENT, 0, 1, 0, 1);
    ff_dx12_queue_execute(ff_dx12_commands_queue(commands), commands);

    const HRESULT hr = IDXGISwapChain4_Present(target->swap_chain,
        ff_dx12_target_window_pacing_vsync(target) ? 1 : 0, 0);

    if (FAILED(hr))
    {
        ff_dx12_device_fatal_error(FF_SVL("Swap chain present failed"));
    }

    const double frame_seconds = target->pacing.last_tick
        ? (double)(ff_timer_perf_counter() - target->pacing.last_tick) / ff_timer_perf_frequency()
        : 0.0;

    const double busy_seconds = (frame_seconds > wait_seconds) ? frame_seconds - wait_seconds : 0.0;
    const bool paced = update_pacing(target, busy_seconds);

    return paced && ff_dx12_device_valid() && SUCCEEDED(hr);
}

void internal_ff_dx12_target_window_before_reset(ff_dx12_target_window* target)
{
    FF_CHECK_RET(target);

    // No wait_for_idle here. The device is being torn down precisely because it can no longer
    // make progress, so waiting on its queues could block forever. Dropping the references is
    // safe for the same reason: the device dying is what retires the work.
    destroy_back_buffers(target);
    close_latency_handle(target);
    reset_pacing(target);

    if (target->swap_chain)
    {
        IDXGISwapChain4_Release(target->swap_chain);
        target->swap_chain = NULL;
    }
}

bool internal_ff_dx12_target_window_reset(ff_dx12_target_window* target)
{
    FF_ASSERT_RET_VAL(target && target->hwnd, false);
    FF_ASSERT_RET_VAL(!target->swap_chain, false);

    // The descriptor range survives the reset, but a destroyed window means there is nothing to
    // present to and no size to query.
    FF_CHECK_RET_VAL(IsWindow(target->hwnd), false);

    RECT rect = { 0 };
    GetClientRect(target->hwnd, &rect);

    // Forces a full rebuild rather than the early-out in set_size, since the swap chain is gone
    // even though the recorded size may be unchanged.
    target->width = 0;
    target->height = 0;

    return ff_dx12_target_window_set_size(target,
        (size_t)(rect.right - rect.left), (size_t)(rect.bottom - rect.top));
}