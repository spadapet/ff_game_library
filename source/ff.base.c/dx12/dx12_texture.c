#include "pch.h"
#include "base/assert.h"
#include "base/assert_check.h"
#include "base/math.h"
#include "base/string.h"
#include "dx12/dx12_commands.h"
#include "dx12/dx12_descriptor_allocator.h"
#include "dx12/dx12_format.h"
#include "dx12/dx12_globals.h"
#include "dx12/dx12_internal.h"
#include "dx12/dx12_mem_allocator.h"
#include "dx12/dx12_texture.h"

static int s_texture_counter;

ff_dx12_texture_params ff_dx12_texture_params_default(size_t width, size_t height)
{
    ff_dx12_texture_params params =
    {
        .width = width,
        .height = height,
        .format = DXGI_FORMAT_R8G8B8A8_UNORM,
        .mip_count = 1,
        .array_size = 1,
        .sample_count = 1,
    };

    return params;
}

bool ff_dx12_texture_init(ff_dx12_texture* texture, const ff_dx12_texture_params* params)
{
    FF_DX12_ASSERT_OWNER();
    FF_ASSERT_RET_VAL(texture && params, false);

    *texture = (ff_dx12_texture){ 0 };

    const size_t mip_count = params->mip_count ? params->mip_count : 1;
    const size_t array_size = params->array_size ? params->array_size : 1;
    const size_t sample_count = params->sample_count ? params->sample_count : 1;
    const DXGI_FORMAT format = ff_dx12_format_fix(params->format, params->width, params->height, mip_count);

    FF_ASSERT_RET_VAL(params->width && params->height, false);

    D3D12_FEATURE_DATA_FORMAT_SUPPORT support = { .Format = format };
    FF_CHECK_RET_VAL(SUCCEEDED(ID3D12Device6_CheckFeatureSupport(ff_dx12_device(),
        D3D12_FEATURE_FORMAT_SUPPORT, &support, sizeof(support))), false);
    const bool render_target = (support.Support1 & D3D12_FORMAT_SUPPORT1_RENDER_TARGET) != 0;
    FF_ASSERT_RET_VAL(!params->optimized_clear_color || render_target, false);

    // Mips and MSAA are mutually exclusive in D3D12.
    FF_ASSERT_RET_VAL(sample_count == 1 || mip_count == 1, false);

    D3D12_RESOURCE_DESC desc = { 0 };
    desc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
    desc.Width = (UINT64)params->width;
    desc.Height = (UINT)params->height;
    desc.DepthOrArraySize = (UINT16)array_size;
    desc.MipLevels = (UINT16)mip_count;
    desc.Format = format;
    desc.SampleDesc.Count = (UINT)internal_ff_dx12_fix_sample_count(format, sample_count);
    desc.Layout = D3D12_TEXTURE_LAYOUT_UNKNOWN;
    desc.Flags = (D3D12_RESOURCE_FLAGS)(render_target
        ? D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET
        : D3D12_RESOURCE_FLAG_NONE);

    D3D12_CLEAR_VALUE clear_value = { 0 };
    if (params->optimized_clear_color)
    {
        clear_value.Format = format;
        memcpy(clear_value.Color, params->optimized_clear_color, sizeof(clear_value.Color));
    }

    char name[64];
    _snprintf_s(name, _countof(name), _TRUNCATE, "Texture %d", s_texture_counter++);

    if (!ff_dx12_resource_init_committed(&texture->resource, ff_sz_view(name), &desc,
        params->optimized_clear_color ? &clear_value : NULL))
    {
        return false;
    }

    internal_ff_dx12_add_device_child(&texture->device_child, texture, ff_dx12_device_child_type_texture);
    return true;
}
void ff_dx12_texture_destroy(ff_dx12_texture* texture)
{
    FF_CHECK_RET(texture);

    internal_ff_dx12_remove_device_child(&texture->device_child);
    ff_dx12_descriptor_range_free(&texture->view);
    ff_dx12_resource_destroy(&texture->resource);

    *texture = (ff_dx12_texture){ 0 };
}

bool ff_dx12_texture_valid(const ff_dx12_texture* texture)
{
    return texture && ff_dx12_resource_valid(&texture->resource);
}

size_t ff_dx12_texture_width(const ff_dx12_texture* texture)
{
    FF_ASSERT_RET_VAL(ff_dx12_texture_valid(texture), 0);
    return (size_t)texture->resource.desc.Width;
}

size_t ff_dx12_texture_height(const ff_dx12_texture* texture)
{
    FF_ASSERT_RET_VAL(ff_dx12_texture_valid(texture), 0);
    return (size_t)texture->resource.desc.Height;
}

size_t ff_dx12_texture_mip_count(const ff_dx12_texture* texture)
{
    FF_ASSERT_RET_VAL(ff_dx12_texture_valid(texture), 0);
    return (size_t)texture->resource.desc.MipLevels;
}

size_t ff_dx12_texture_array_size(const ff_dx12_texture* texture)
{
    FF_ASSERT_RET_VAL(ff_dx12_texture_valid(texture), 0);
    return (size_t)texture->resource.desc.DepthOrArraySize;
}

size_t ff_dx12_texture_sample_count(const ff_dx12_texture* texture)
{
    FF_ASSERT_RET_VAL(ff_dx12_texture_valid(texture), 1);
    return (size_t)texture->resource.desc.SampleDesc.Count;
}

DXGI_FORMAT ff_dx12_texture_format(const ff_dx12_texture* texture)
{
    FF_ASSERT_RET_VAL(ff_dx12_texture_valid(texture), DXGI_FORMAT_UNKNOWN);
    return texture->resource.desc.Format;
}

D3D12_CLEAR_VALUE ff_dx12_texture_optimized_clear_value(const ff_dx12_texture* texture)
{
    FF_ASSERT_RET_VAL(ff_dx12_texture_valid(texture), (D3D12_CLEAR_VALUE){ 0 });
    return texture->resource.optimized_clear_value;
}

ff_dx12_resource* ff_dx12_texture_resource(ff_dx12_texture* texture)
{
    FF_ASSERT_RET_VAL(ff_dx12_texture_valid(texture), NULL);
    return &texture->resource;
}

D3D12_CPU_DESCRIPTOR_HANDLE ff_dx12_texture_view_handle(ff_dx12_texture* texture)
{
    FF_ASSERT_RET_VAL(ff_dx12_texture_valid(texture), (D3D12_CPU_DESCRIPTOR_HANDLE){ 0 });

    if (!ff_dx12_descriptor_range_valid(&texture->view))
    {
        texture->view = ff_dx12_cpu_descriptor_allocator_alloc(ff_dx12_cpu_buffer_descriptors(), 1);
        FF_ASSERT_RET_VAL(ff_dx12_descriptor_range_valid(&texture->view), (D3D12_CPU_DESCRIPTOR_HANDLE){ 0 });

        ff_dx12_resource_create_shader_view(&texture->resource,
            ff_dx12_descriptor_range_cpu_handle(&texture->view, 0), 0, 0, 0, 0);
    }

    return ff_dx12_descriptor_range_cpu_handle(&texture->view, 0);
}

bool ff_dx12_texture_update(ff_dx12_texture* texture, ff_dx12_commands* commands,
    size_t array_index, size_t mip_index, size_t dest_x, size_t dest_y,
    const void* data, size_t width, size_t height, size_t row_pitch)
{
    FF_DX12_ASSERT_OWNER();
    FF_ASSERT_RET_VAL(ff_dx12_texture_valid(texture) && ff_dx12_commands_valid(commands) && data && width && height, false);
    FF_ASSERT_RET_VAL(array_index < ff_dx12_texture_array_size(texture), false);
    FF_ASSERT_RET_VAL(mip_index < ff_dx12_texture_mip_count(texture), false);
    FF_ASSERT_RET_VAL(ff_dx12_texture_sample_count(texture) == 1, false);

    const DXGI_FORMAT format = ff_dx12_texture_format(texture);
    const size_t source_row_count = ff_dx12_format_row_count(format, height);
    const size_t min_row_pitch = ff_dx12_format_row_pitch(format, width);

    FF_ASSERT_RET_VAL(source_row_count && min_row_pitch && row_pitch >= min_row_pitch, false);
    FF_ASSERT_RET_VAL(source_row_count - 1 <= (SIZE_MAX - min_row_pitch) / row_pitch, false);

    const size_t mip_width = ff_math_max_size(ff_dx12_texture_width(texture) >> mip_index, 1);
    const size_t mip_height = ff_math_max_size(ff_dx12_texture_height(texture) >> mip_index, 1);
    FF_ASSERT_RET_VAL(dest_x < mip_width && width <= mip_width - dest_x, false);
    FF_ASSERT_RET_VAL(dest_y < mip_height && height <= mip_height - dest_y, false);

    const size_t block_width = ff_dx12_format_block_width(format);
    const size_t block_height = ff_dx12_format_block_height(format);
    FF_ASSERT_RET_VAL(!(dest_x % block_width) && !(dest_y % block_height), false);
    FF_ASSERT_RET_VAL(!(width % block_width) || width == mip_width - dest_x, false);
    FF_ASSERT_RET_VAL(!(height % block_height) || height == mip_height - dest_y, false);

    FF_ASSERT_RET_VAL(min_row_pitch <= UINT32_MAX - (D3D12_TEXTURE_DATA_PITCH_ALIGNMENT - 1), false);
    const size_t aligned_row_pitch = ff_math_round_up(min_row_pitch, D3D12_TEXTURE_DATA_PITCH_ALIGNMENT);
    FF_ASSERT_RET_VAL(source_row_count <= SIZE_MAX / aligned_row_pitch, false);

    const uint64_t upload_size = (uint64_t)aligned_row_pitch * source_row_count;

    ff_dx12_mem_range upload = ff_dx12_mem_allocator_ring_alloc_texture(
        ff_dx12_upload_allocator(), upload_size, ff_dx12_commands_next_fence_value(commands));
    FF_ASSERT_RET_VAL(ff_dx12_mem_range_valid(&upload), false);

    uint8_t* dest_data = (uint8_t*)ff_dx12_mem_range_cpu_data(&upload);
    FF_ASSERT_RET_VAL(dest_data, false);

    const uint8_t* source_data = (const uint8_t*)data;
    for (size_t y = 0; y < source_row_count; y++)
    {
        memcpy(dest_data + y * aligned_row_pitch, source_data + y * row_pitch, min_row_pitch);
    }

    D3D12_SUBRESOURCE_FOOTPRINT layout = { 0 };
    layout.Format = format;
    layout.Width = (UINT)ff_math_round_up(width, block_width);
    layout.Height = (UINT)ff_math_round_up(height, block_height);
    layout.Depth = 1;
    layout.RowPitch = (UINT)aligned_row_pitch;

    const size_t sub_index = mip_index + array_index * ff_dx12_texture_mip_count(texture);
    ff_dx12_commands_update_texture(commands, &texture->resource, sub_index, dest_x, dest_y, &upload, &layout);

    return true;
}

bool internal_ff_dx12_texture_reset(ff_dx12_texture* texture)
{
    FF_ASSERT_RET_VAL(texture && ff_dx12_resource_valid(&texture->resource), false);

    if (ff_dx12_descriptor_range_valid(&texture->view))
    {
        ff_dx12_resource_create_shader_view(&texture->resource,
            ff_dx12_descriptor_range_cpu_handle(&texture->view, 0), 0, 0, 0, 0);
    }

    return true;
}