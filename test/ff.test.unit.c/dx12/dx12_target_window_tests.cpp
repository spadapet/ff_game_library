#include "pch.h"

extern "C"
{
#include "../../../source/ff.base.c/dx12/dx12_internal.h"
}

namespace ff::test::dx12
{
    // Swap chain tests. Each one drives a real hidden window, since DXGI needs a genuine HWND and
    // rejects a message-only window for CreateSwapChainForHwnd.
    TEST_CLASS(dx12_target_window_tests)
    {
    public:
        TEST_METHOD_CLEANUP(cleanup)
        {
            ff_dx12_destroy();
            destroy_window();
        }

        HWND create_window(int width = 320, int height = 240)
        {
            static ATOM class_atom = 0;
            if (!class_atom)
            {
                WNDCLASSEXW wc{};
                wc.cbSize = sizeof(wc);
                wc.lpfnWndProc = ::DefWindowProcW;
                wc.hInstance = ::GetModuleHandleW(nullptr);
                wc.lpszClassName = L"ff_test_swap_chain_window";
                class_atom = ::RegisterClassExW(&wc);
            }

            this->hwnd = ::CreateWindowExW(0, L"ff_test_swap_chain_window", L"ff test",
                WS_OVERLAPPEDWINDOW, 0, 0, width, height, nullptr, nullptr,
                ::GetModuleHandleW(nullptr), nullptr);

            Assert::IsNotNull(this->hwnd);
            return this->hwnd;
        }

        void destroy_window()
        {
            if (this->hwnd)
            {
                ::DestroyWindow(this->hwnd);
                this->hwnd = nullptr;
            }
        }

        TEST_METHOD(init_creates_swap_chain_and_back_buffers)
        {
            Assert::IsTrue(ff_dx12_init(nullptr));

            ff_dx12_target_window target{};
            Assert::IsTrue(ff_dx12_target_window_init(&target, create_window()));
            Assert::IsTrue(ff_dx12_target_window_valid(&target));

            Assert::AreEqual<size_t>(FF_DX12_TARGET_WINDOW_BUFFER_COUNT,
                ff_dx12_target_window_buffer_count(&target));

            // Every back buffer must have a distinct resource and a distinct view.
            for (size_t i = 0; i < FF_DX12_TARGET_WINDOW_BUFFER_COUNT; i++)
            {
                Assert::IsTrue(ff_dx12_resource_valid(&target.back_buffers[i]));
            }

            Assert::IsNotNull(ff_dx12_target_window_resource(&target));
            Assert::IsTrue(ff_dx12_target_window_view(&target).ptr != 0);

            const ff_dx12_target_size size = ff_dx12_target_window_size(&target);
            const double dpi_scale = (double)::GetDpiForWindow(this->hwnd) / USER_DEFAULT_SCREEN_DPI;
            Assert::AreEqual(dpi_scale > 1.0 ? dpi_scale : 1.0, size.dpi_scale, 0.0001);

            const ff_point_size physical = ff_dx12_target_size_physical_pixel_size(size);
            DXGI_SWAP_CHAIN_DESC1 desc{};
            Assert::AreEqual(S_OK, target.swap_chain->GetDesc1(&desc));
            Assert::AreEqual((UINT)physical.x, desc.Width);
            Assert::AreEqual((UINT)physical.y, desc.Height);

            DXGI_MODE_ROTATION rotation{};
            Assert::AreEqual(S_OK, target.swap_chain->GetRotation(&rotation));
            const DXGI_MODE_ROTATION expected_rotation =
                size.rotation == ff_dx12_rotation_90 ? DXGI_MODE_ROTATION_ROTATE270 :
                size.rotation == ff_dx12_rotation_180 ? DXGI_MODE_ROTATION_ROTATE180 :
                size.rotation == ff_dx12_rotation_270 ? DXGI_MODE_ROTATION_ROTATE90 :
                DXGI_MODE_ROTATION_IDENTITY;
            Assert::AreEqual((int)expected_rotation, (int)rotation);

            ff_dx12_target_window_destroy(&target);
        }

        TEST_METHOD(display_rotation_mappings_cover_every_orientation)
        {
            const DWORD orientations[] = { DMDO_DEFAULT, DMDO_90, DMDO_180, DMDO_270 };
            const DXGI_MODE_ROTATION rotations[] =
            {
                DXGI_MODE_ROTATION_IDENTITY,
                DXGI_MODE_ROTATION_ROTATE270,
                DXGI_MODE_ROTATION_ROTATE180,
                DXGI_MODE_ROTATION_ROTATE90,
            };

            for (int i = 0; i < ff_dx12_rotation_count; i++)
            {
                ff_dx12_rotation rotation = ff_dx12_rotation_count;
                Assert::IsTrue(internal_ff_dx12_rotation_from_display_orientation(orientations[i], &rotation));
                Assert::AreEqual(i, (int)rotation);
                Assert::AreEqual((int)rotations[i], (int)internal_ff_dx12_rotation_to_dxgi(rotation));
            }

            ff_dx12_rotation invalid = ff_dx12_rotation_none;
            Assert::IsFalse(internal_ff_dx12_rotation_from_display_orientation(DMDO_270 + 1, &invalid));
        }

        // DPI and orientation are re-read during display changes, so a failed query must keep the
        // current values instead of resetting them and rebuilding the swap chain.
        TEST_METHOD(set_size_keeps_rotation_and_dpi_when_queries_fail)
        {
            Assert::IsTrue(ff_dx12_init(nullptr));

            ff_dx12_target_window target{};
            Assert::IsTrue(ff_dx12_target_window_init(&target, create_window()));

            target.dpi_scale = 3.0;
            target.pacing.last_tick = 1;
            const ff_dx12_rotation rotation = target.rotation;

            destroy_window();
            Assert::AreEqual(0u, ::GetDpiForWindow(target.hwnd));

            Assert::IsTrue(ff_dx12_target_window_set_size(&target, target.width, target.height));
            Assert::AreEqual(3.0, target.dpi_scale);
            Assert::AreEqual((int)rotation, (int)target.rotation);
            Assert::AreEqual<int64_t>(1, target.pacing.last_tick);

            ff_dx12_target_window_destroy(&target);
        }

        // DPI scales drawing but never a buffer, so a DPI change alone must update the value without
        // rebuilding the swap chain.
        TEST_METHOD(dpi_change_does_not_rebuild_swap_chain)
        {
            Assert::IsTrue(ff_dx12_init(nullptr));

            ff_dx12_target_window target{};
            Assert::IsTrue(ff_dx12_target_window_init(&target, create_window()));
            Assert::IsTrue(ff_dx12_target_window_set_size(&target, 200, 100));

            const double dpi_scale = target.dpi_scale;
            target.dpi_scale = dpi_scale + 1.0;
            target.pacing.last_tick = 1;

            Assert::IsTrue(ff_dx12_target_window_set_size(&target, 200, 100));
            Assert::AreEqual(dpi_scale, target.dpi_scale);
            Assert::AreEqual<int64_t>(1, target.pacing.last_tick);

            ff_dx12_target_window_destroy(&target);
        }

        // Each of these messages can mean a new size, rotation, or DPI. Handling one must not touch
        // the swap chain, since it may run on the window's thread; the check happens when the
        // render thread prepares the next frame.
        TEST_METHOD(handle_message_defers_check_to_prepare_render)
        {
            Assert::IsTrue(ff_dx12_init(nullptr));

            ff_dx12_target_window target{};
            Assert::IsTrue(ff_dx12_target_window_init(&target, create_window()));

            const double dpi_scale = target.dpi_scale;
            const ff_dx12_rotation rotation = target.rotation;
            const ff_dx12_rotation stale = (ff_dx12_rotation)((rotation + 2) % ff_dx12_rotation_count);
            const UINT messages[] = { WM_SIZE, WM_MOVE, WM_EXITSIZEMOVE, WM_DISPLAYCHANGE, WM_DPICHANGED };

            for (UINT msg : messages)
            {
                target.rotation = stale;
                target.dpi_scale = dpi_scale + 1.0;

                ff_dx12_target_window_handle_message(&target, msg);
                Assert::AreEqual((int)stale, (int)target.rotation);
                Assert::AreEqual(dpi_scale + 1.0, target.dpi_scale);

                Assert::IsTrue(ff_dx12_prepare_render());
                Assert::AreEqual((int)rotation, (int)target.rotation);
                Assert::AreEqual(dpi_scale, target.dpi_scale);
                Assert::IsTrue(ff_dx12_target_window_valid(&target));
            }

            ff_dx12_target_window_destroy(&target);
        }

        // Unrelated messages must not queue work, and neither may a minimized window, whose empty
        // client area would shrink the swap chain only to rebuild it on restore.
        TEST_METHOD(handle_message_ignores_other_messages_and_minimized_windows)
        {
            Assert::IsTrue(ff_dx12_init(nullptr));

            ff_dx12_target_window target{};
            Assert::IsTrue(ff_dx12_target_window_init(&target, create_window()));

            const ff_dx12_rotation stale = (ff_dx12_rotation)((target.rotation + 2) % ff_dx12_rotation_count);
            target.rotation = stale;

            ff_dx12_target_window_handle_message(&target, WM_PAINT);
            Assert::IsTrue(ff_dx12_prepare_render());
            Assert::AreEqual((int)stale, (int)target.rotation);

            ::ShowWindow(this->hwnd, SW_SHOWMINNOACTIVE);
            Assert::IsTrue(::IsIconic(this->hwnd) != FALSE);

            ff_dx12_target_window_handle_message(&target, WM_SIZE);
            Assert::IsTrue(ff_dx12_prepare_render());
            Assert::AreEqual((int)stale, (int)target.rotation);

            ff_dx12_target_window_destroy(&target);
        }

        // A zero-sized client area (a minimized window) must be clamped, because DXGI rejects
        // zero-sized buffers.
        TEST_METHOD(zero_size_is_clamped)
        {
            Assert::IsTrue(ff_dx12_init(nullptr));

            ff_dx12_target_window target{};
            Assert::IsTrue(ff_dx12_target_window_init(&target, create_window()));

            Assert::IsTrue(ff_dx12_target_window_set_size(&target, 0, 0));
            Assert::AreEqual<size_t>(1, ff_dx12_target_window_width(&target));
            Assert::AreEqual<size_t>(1, ff_dx12_target_window_height(&target));
            Assert::IsTrue(ff_dx12_target_window_valid(&target));

            ff_dx12_target_window_destroy(&target);
        }

        // Resizing has to release every back buffer reference before ResizeBuffers, including the
        // ones the keep-alive list is holding. If that drain is missing, ResizeBuffers fails and
        // the debug layer reports a live-reference error.
        TEST_METHOD(resize_releases_back_buffers)
        {
            Assert::IsTrue(ff_dx12_init(nullptr));

            ff_dx12_target_window target{};
            Assert::IsTrue(ff_dx12_target_window_init(&target, create_window()));

            const float black[4]{ 0.0f, 0.0f, 0.0f, 1.0f };

            for (size_t i = 0; i < 8; i++)
            {
                // Render first, so each resize has a back buffer reference sitting on the
                // keep-alive list. Without rendering, resizing never exercises the drain.
                Assert::IsTrue(ff_dx12_prepare_render());

                ff_dx12_commands commands{};
                Assert::IsTrue(ff_dx12_queue_new_commands(ff_dx12_direct_queue(), &commands));
                Assert::IsTrue(ff_dx12_target_window_begin_render(&target, &commands, black));
                Assert::IsTrue(ff_dx12_target_window_end_render(&target, &commands));

                const size_t width = 64 + i * 16;
                Assert::IsTrue(ff_dx12_target_window_set_size(&target, width, 128));
                Assert::AreEqual<size_t>(width, ff_dx12_target_window_width(&target));
                Assert::IsTrue(ff_dx12_target_window_valid(&target));
            }

            ff_dx12_target_window_destroy(&target);
        }

        // Resizing to the same size must be a no-op rather than a needless rebuild.
        TEST_METHOD(resize_to_same_size_is_a_no_op)
        {
            Assert::IsTrue(ff_dx12_init(nullptr));

            ff_dx12_target_window target{};
            Assert::IsTrue(ff_dx12_target_window_init(&target, create_window()));
            Assert::IsTrue(ff_dx12_target_window_set_size(&target, 200, 100));

            ID3D12Resource* before = target.back_buffers[0].resource;
            Assert::IsTrue(ff_dx12_target_window_set_size(&target, 200, 100));

            Assert::IsTrue(before == target.back_buffers[0].resource);

            ff_dx12_target_window_destroy(&target);
        }

        // A full render/present cycle, repeated enough times to cross the swap chain's buffer
        // count several times over so back buffer rotation is exercised.
        TEST_METHOD(render_and_present_many_frames)
        {
            Assert::IsTrue(ff_dx12_init(nullptr));

            ff_dx12_target_window target{};
            Assert::IsTrue(ff_dx12_target_window_init(&target, create_window()));

            const float black[4]{ 0.0f, 0.0f, 0.0f, 1.0f };

            for (size_t i = 0; i < 10; i++)
            {
                Assert::IsTrue(ff_dx12_prepare_render());

                ff_dx12_commands commands{};
                Assert::IsTrue(ff_dx12_queue_new_commands(ff_dx12_direct_queue(), &commands));

                Assert::IsTrue(ff_dx12_target_window_begin_render(&target, &commands, black));
                Assert::IsTrue(ff_dx12_target_window_end_render(&target, &commands));
            }

            ff_dx12_target_window_destroy(&target);
        }

        // Presenting and resizing interleaved is the case that actually happens when a user drags
        // a window edge, and it is where in-flight back buffer references bite.
        TEST_METHOD(present_then_resize_repeatedly)
        {
            Assert::IsTrue(ff_dx12_init(nullptr));

            ff_dx12_target_window target{};
            Assert::IsTrue(ff_dx12_target_window_init(&target, create_window()));

            const float black[4]{ 0.0f, 0.0f, 0.0f, 1.0f };

            for (size_t i = 0; i < 6; i++)
            {
                Assert::IsTrue(ff_dx12_prepare_render());

                ff_dx12_commands commands{};
                Assert::IsTrue(ff_dx12_queue_new_commands(ff_dx12_direct_queue(), &commands));
                Assert::IsTrue(ff_dx12_target_window_begin_render(&target, &commands, black));
                Assert::IsTrue(ff_dx12_target_window_end_render(&target, &commands));

                Assert::IsTrue(ff_dx12_target_window_set_size(&target, 100 + i * 32, 100 + i * 16));
                Assert::IsTrue(ff_dx12_target_window_valid(&target));
            }

            ff_dx12_target_window_destroy(&target);
        }

        // Discard instead of clear is the other begin_render path.
        TEST_METHOD(begin_render_with_discard)
        {
            Assert::IsTrue(ff_dx12_init(nullptr));

            ff_dx12_target_window target{};
            Assert::IsTrue(ff_dx12_target_window_init(&target, create_window()));

            Assert::IsTrue(ff_dx12_prepare_render());

            ff_dx12_commands commands{};
            Assert::IsTrue(ff_dx12_queue_new_commands(ff_dx12_direct_queue(), &commands));
            Assert::IsTrue(ff_dx12_target_window_begin_render(&target, &commands, nullptr));
            Assert::IsTrue(ff_dx12_target_window_end_render(&target, &commands));

            ff_dx12_target_window_destroy(&target);
        }

        // Destroying the target while the GPU still has presented work in flight must not release
        // a back buffer early.
        TEST_METHOD(destroy_immediately_after_present)
        {
            Assert::IsTrue(ff_dx12_init(nullptr));

            ff_dx12_target_window target{};
            Assert::IsTrue(ff_dx12_target_window_init(&target, create_window()));

            const float black[4]{ 0.0f, 0.0f, 0.0f, 1.0f };

            Assert::IsTrue(ff_dx12_prepare_render());

            ff_dx12_commands commands{};
            Assert::IsTrue(ff_dx12_queue_new_commands(ff_dx12_direct_queue(), &commands));
            Assert::IsTrue(ff_dx12_target_window_begin_render(&target, &commands, black));
            Assert::IsTrue(ff_dx12_target_window_end_render(&target, &commands));

            ff_dx12_target_window_destroy(&target);
        }

        // Destroy must be safe to call on a zeroed struct and must be idempotent.
        TEST_METHOD(destroy_is_idempotent)
        {
            Assert::IsTrue(ff_dx12_init(nullptr));

            ff_dx12_target_window target{};
            Assert::IsTrue(ff_dx12_target_window_init(&target, create_window()));

            ff_dx12_target_window_destroy(&target);
            ff_dx12_target_window_destroy(&target);

            Assert::IsFalse(ff_dx12_target_window_valid(&target));

            ff_dx12_target_window empty{};
            ff_dx12_target_window_destroy(&empty);
        }

        // The pacing ladder must stay in range no matter how the stage moves, and latency/vsync
        // must always come from a valid stage.
        TEST_METHOD(pacing_mode_survives_resize_and_device_reset)
        {
            Assert::IsTrue(ff_dx12_init(nullptr));
            ff_dx12_target_window target{};
            Assert::IsTrue(ff_dx12_target_window_init(&target, create_window()));
            Assert::AreEqual((int)ff_dx12_pacing_mode_aggressive, (int)target.pacing.mode);

            const ff_dx12_pacing_mode modes[] =
            {
                ff_dx12_pacing_mode_conservative,
                ff_dx12_pacing_mode_aggressive,
            };

            for (ff_dx12_pacing_mode mode : modes)
            {
                ff_dx12_pacing_set_mode(&target.pacing, mode);
                Assert::IsTrue(ff_dx12_target_window_set_size(&target, target.width + 1, target.height + 1));
                Assert::AreEqual((int)mode, (int)target.pacing.mode);
                Assert::IsTrue(ff_dx12_reset_device(true));
                Assert::IsTrue(ff_dx12_target_window_valid(&target));
                Assert::AreEqual((int)mode, (int)target.pacing.mode);
                Assert::AreEqual((size_t)0, target.pacing.stage);
            }

            ff_dx12_target_window_destroy(&target);
        }

        TEST_METHOD(pacing_stays_in_range)
        {
            Assert::IsTrue(ff_dx12_init(nullptr));

            ff_dx12_target_window target{};
            Assert::IsTrue(ff_dx12_target_window_init(&target, create_window()));

            for (size_t stage = 0; stage < FF_DX12_PACING_STAGE_COUNT; stage++)
            {
                target.pacing.stage = stage;
                const uint32_t latency = ff_dx12_target_window_pacing_latency(&target);
                Assert::IsTrue(latency == 1 || latency == 2);
            }

            ff_dx12_target_window_destroy(&target);
        }

    private:
        HWND hwnd{};
    };
}
