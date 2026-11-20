#include "pch.h"

extern "C"
{
#include "../../../source/ff.base.c/dx12/dx12_internal.h"
}

namespace ff::test::dx12
{
    struct scoped_texture_assert_counter
    {
        scoped_texture_assert_counter()
        {
            count = 0;
            this->previous = ff_assert_listener(&handler);
        }

        ~scoped_texture_assert_counter()
        {
            ff_assert_listener(this->previous);
        }

        static bool handler(const char*, const char*, const char*, unsigned int)
        {
            count++;
            return true;
        }

        static inline size_t count = 0;
        ff_assert_listener_func previous;
    };

    static void assert_texture_upload_roundtrip(DXGI_FORMAT format, size_t width, size_t height, size_t mip_index)
    {
        ff_dx12_texture_params params = ff_dx12_texture_params_default(width, height);
        params.format = format;
        params.mip_count = mip_index + 1;
        params.array_size = 2;

        ff_dx12_texture texture{};
        Assert::IsTrue(ff_dx12_texture_init(&texture, &params));
        Assert::IsTrue(format == ff_dx12_texture_format(&texture));

        const size_t sub_index = params.mip_count + mip_index;
        D3D12_PLACED_SUBRESOURCE_FOOTPRINT footprint{};
        UINT row_count = 0;
        UINT64 row_bytes = 0;
        UINT64 total_bytes = 0;
        ff_dx12_device()->GetCopyableFootprints(&texture.resource.desc, (UINT)sub_index, 1, 0,
            &footprint, &row_count, &row_bytes, &total_bytes);
        Assert::IsTrue(total_bytes != UINT64_MAX && row_count && row_bytes);

        const size_t mip_width = ff_math_max_size(width >> mip_index, 1);
        const size_t mip_height = ff_math_max_size(height >> mip_index, 1);
        Assert::AreEqual((size_t)row_count, ff_dx12_format_row_count(format, mip_height));
        Assert::AreEqual((size_t)row_bytes, ff_dx12_format_row_pitch(format, mip_width));
        const size_t source_pitch = (size_t)row_bytes + 13;
        uint8_t source[1024];
        Assert::IsTrue(source_pitch * row_count <= sizeof(source));
        memset(source, 0xCD, sizeof(source));
        for (size_t y = 0; y < row_count; y++)
        {
            for (size_t x = 0; x < row_bytes; x++)
            {
                source[y * source_pitch + x] = (uint8_t)(y * 53 + x * 7 + 1);
            }
        }

        ff_dx12_commands commands{};
        Assert::IsTrue(ff_dx12_queue_new_commands(ff_dx12_direct_queue(), &commands));
        Assert::IsTrue(ff_dx12_texture_update(&texture, &commands, 1, mip_index, 0, 0,
            source, mip_width, mip_height, source_pitch));

        ff_dx12_mem_range readback = ff_dx12_mem_allocator_ring_alloc_texture(
            ff_dx12_readback_allocator(), total_bytes, ff_dx12_commands_next_fence_value(&commands));
        Assert::IsTrue(ff_dx12_mem_range_valid(&readback));
        D3D12_RECT rect{};
        rect.right = (LONG)footprint.Footprint.Width;
        rect.bottom = (LONG)footprint.Footprint.Height;
        ff_dx12_commands_readback_texture(&commands, &readback, &footprint.Footprint,
            &texture.resource, sub_index, &rect);

        ff_dx12_queue_execute(ff_dx12_direct_queue(), &commands);
        ff_dx12_wait_for_idle();
        const uint8_t* actual = (const uint8_t*)ff_dx12_mem_range_cpu_data(&readback);
        Assert::IsNotNull(actual);
        for (size_t y = 0; y < row_count; y++)
        {
            Assert::AreEqual(0, memcmp(source + y * source_pitch,
                actual + y * footprint.Footprint.RowPitch, (size_t)row_bytes));
        }

        Assert::IsTrue(ff_dx12_device_valid());
        ff_dx12_texture_destroy(&texture);
        ff_dx12_wait_for_idle();
    }

    TEST_CLASS(dx12_milestone4_tests)
    {
    public:
        TEST_METHOD_CLEANUP(cleanup)
        {
            ff_dx12_destroy();
        }

        TEST_METHOD(global_allocators_are_created_once_and_survive_destroy)
        {
            Assert::IsTrue(ff_dx12_init(nullptr));

            ff_dx12_mem_allocator* upload = ff_dx12_upload_allocator();
            Assert::IsNotNull(upload);
            Assert::IsTrue(upload == ff_dx12_upload_allocator());
            Assert::IsTrue(upload != ff_dx12_readback_allocator());
            Assert::IsTrue(ff_dx12_static_buffer_allocator() != ff_dx12_texture_allocator());

            ff_dx12_cpu_descriptor_allocator* targets = ff_dx12_cpu_target_descriptors();
            Assert::IsNotNull(targets);
            Assert::IsTrue(targets == ff_dx12_cpu_target_descriptors());
            Assert::IsTrue(targets != ff_dx12_cpu_depth_descriptors());

            ff_dx12_gpu_descriptor_allocator* views = ff_dx12_gpu_view_descriptors();
            Assert::IsNotNull(views);
            Assert::IsNotNull(ff_dx12_gpu_descriptor_allocator_heap(views));
            Assert::IsTrue(views != ff_dx12_gpu_sampler_descriptors());
        }

        TEST_METHOD(fix_sample_count_returns_supported_power_of_two)
        {
            Assert::IsTrue(ff_dx12_init(nullptr));

            Assert::AreEqual((size_t)1, internal_ff_dx12_fix_sample_count(DXGI_FORMAT_R8G8B8A8_UNORM, 0));
            Assert::AreEqual((size_t)1, internal_ff_dx12_fix_sample_count(DXGI_FORMAT_R8G8B8A8_UNORM, 1));

            // 4x MSAA is required of every D3D12 device for this format.
            Assert::AreEqual((size_t)4, internal_ff_dx12_fix_sample_count(DXGI_FORMAT_R8G8B8A8_UNORM, 4));

            // An unsupported count falls back to something the device does support.
            const size_t huge = internal_ff_dx12_fix_sample_count(DXGI_FORMAT_R8G8B8A8_UNORM, 64);
            Assert::IsTrue(huge >= 1 && huge <= 64);
        }

        TEST_METHOD(depth_creates_resource_and_view)
        {
            Assert::IsTrue(ff_dx12_init(nullptr));

            ff_dx12_depth depth{};
            Assert::IsTrue(ff_dx12_depth_init(&depth, 256, 128, 1));
            Assert::IsTrue(ff_dx12_depth_valid(&depth));
            Assert::AreEqual((size_t)256, ff_dx12_depth_width(&depth));
            Assert::AreEqual((size_t)128, ff_dx12_depth_height(&depth));
            Assert::AreEqual((size_t)1, ff_dx12_depth_sample_count(&depth));
            Assert::IsTrue(ff_dx12_depth_view(&depth).ptr != 0);

            ff_dx12_depth_destroy(&depth);
            Assert::IsFalse(ff_dx12_depth_valid(&depth));

            ff_dx12_wait_for_idle();
        }

        TEST_METHOD(depth_zero_size_is_clamped_to_one)
        {
            Assert::IsTrue(ff_dx12_init(nullptr));

            ff_dx12_depth depth{};
            Assert::IsTrue(ff_dx12_depth_init(&depth, 0, 0, 1));
            Assert::AreEqual((size_t)1, ff_dx12_depth_width(&depth));
            Assert::AreEqual((size_t)1, ff_dx12_depth_height(&depth));

            ff_dx12_depth_destroy(&depth);
            ff_dx12_wait_for_idle();
        }

        TEST_METHOD(depth_set_size_recreates_and_keeps_view_slot)
        {
            Assert::IsTrue(ff_dx12_init(nullptr));

            ff_dx12_depth depth{};
            Assert::IsTrue(ff_dx12_depth_init(&depth, 64, 64, 1));

            const D3D12_CPU_DESCRIPTOR_HANDLE before = ff_dx12_depth_view(&depth);

            Assert::IsTrue(ff_dx12_depth_set_size(&depth, 128, 256));
            Assert::AreEqual((size_t)128, ff_dx12_depth_width(&depth));
            Assert::AreEqual((size_t)256, ff_dx12_depth_height(&depth));

            // The DSV slot is reused, so the handle must not move.
            Assert::AreEqual(before.ptr, ff_dx12_depth_view(&depth).ptr);

            // Same size is a no-op and must stay valid.
            Assert::IsTrue(ff_dx12_depth_set_size(&depth, 128, 256));
            Assert::IsTrue(ff_dx12_depth_valid(&depth));

            ff_dx12_depth_destroy(&depth);
            ff_dx12_wait_for_idle();
        }

        TEST_METHOD(depth_clear_records_without_crashing)
        {
            Assert::IsTrue(ff_dx12_init(nullptr));

            ff_dx12_depth depth{};
            Assert::IsTrue(ff_dx12_depth_init(&depth, 64, 64, 1));

            ff_dx12_commands commands{};
            Assert::IsTrue(ff_dx12_queue_new_commands(ff_dx12_direct_queue(), &commands));

            ff_dx12_depth_clear(&depth, &commands, 1.0f, 0);
            ff_dx12_depth_clear_depth(&depth, &commands, 0.5f);
            ff_dx12_depth_clear_stencil(&depth, &commands, 3);
            ff_dx12_depth_discard(&depth, &commands);

            ff_dx12_queue_execute(ff_dx12_direct_queue(), &commands);
            ff_dx12_wait_for_idle();

            ff_dx12_depth_destroy(&depth);
            ff_dx12_wait_for_idle();
        }

        TEST_METHOD(texture_defaults_and_accessors)
        {
            Assert::IsTrue(ff_dx12_init(nullptr));

            ff_dx12_texture_params params = ff_dx12_texture_params_default(32, 16);
            ff_dx12_texture texture{};
            Assert::IsTrue(ff_dx12_texture_init(&texture, &params));

            Assert::IsTrue(ff_dx12_texture_valid(&texture));
            Assert::AreEqual((size_t)32, ff_dx12_texture_width(&texture));
            Assert::AreEqual((size_t)16, ff_dx12_texture_height(&texture));
            Assert::AreEqual((size_t)1, ff_dx12_texture_mip_count(&texture));
            Assert::AreEqual((size_t)1, ff_dx12_texture_array_size(&texture));
            Assert::AreEqual((size_t)1, ff_dx12_texture_sample_count(&texture));
            Assert::IsTrue(DXGI_FORMAT_R8G8B8A8_UNORM == ff_dx12_texture_format(&texture));

            ff_dx12_texture_destroy(&texture);
            ff_dx12_wait_for_idle();
        }

        TEST_METHOD(texture_view_is_created_lazily_and_cached)
        {
            Assert::IsTrue(ff_dx12_init(nullptr));

            ff_dx12_texture_params params = ff_dx12_texture_params_default(32, 32);
            ff_dx12_texture texture{};
            Assert::IsTrue(ff_dx12_texture_init(&texture, &params));

            // No SRV until it's asked for.
            Assert::IsFalse(ff_dx12_descriptor_range_valid(&texture.view));

            const D3D12_CPU_DESCRIPTOR_HANDLE view = ff_dx12_texture_view_handle(&texture);
            Assert::IsTrue(view.ptr != 0);
            Assert::IsTrue(ff_dx12_descriptor_range_valid(&texture.view));

            // A second call reuses the same descriptor instead of leaking a new one.
            Assert::AreEqual(view.ptr, ff_dx12_texture_view_handle(&texture).ptr);

            ff_dx12_texture_destroy(&texture);
            ff_dx12_wait_for_idle();
        }

        TEST_METHOD(texture_array_with_mips_reports_sizes)
        {
            Assert::IsTrue(ff_dx12_init(nullptr));

            ff_dx12_texture_params params = ff_dx12_texture_params_default(64, 64);
            params.array_size = 4;
            params.mip_count = 3;

            ff_dx12_texture texture{};
            Assert::IsTrue(ff_dx12_texture_init(&texture, &params));
            Assert::AreEqual((size_t)4, ff_dx12_texture_array_size(&texture));
            Assert::AreEqual((size_t)3, ff_dx12_texture_mip_count(&texture));
            Assert::AreEqual((size_t)12, ff_dx12_resource_sub_resource_size(&texture.resource));

            ff_dx12_texture_destroy(&texture);
            ff_dx12_wait_for_idle();
        }

        TEST_METHOD(texture_update_uploads_rows_through_the_ring_allocator)
        {
            Assert::IsTrue(ff_dx12_init(nullptr));

            ff_dx12_texture_params params = ff_dx12_texture_params_default(8, 4);
            ff_dx12_texture texture{};
            Assert::IsTrue(ff_dx12_texture_init(&texture, &params));

            // 8x4 RGBA, deliberately not pitch-aligned so the row-by-row staging path runs.
            uint32_t pixels[8 * 4];
            for (size_t i = 0; i < _countof(pixels); i++)
            {
                pixels[i] = (uint32_t)i;
            }

            ff_dx12_commands commands{};
            Assert::IsTrue(ff_dx12_queue_new_commands(ff_dx12_direct_queue(), &commands));

            Assert::IsTrue(ff_dx12_texture_update(&texture, &commands, 0, 0, 0, 0, pixels, 8, 4, 8 * sizeof(uint32_t)));

            ff_dx12_queue_execute(ff_dx12_direct_queue(), &commands);
            ff_dx12_wait_for_idle();

            ff_dx12_texture_destroy(&texture);
            ff_dx12_wait_for_idle();
        }

        TEST_METHOD(texture_upload_roundtrips_uncompressed_format_families)
        {
            Assert::IsTrue(ff_dx12_init(nullptr));
            const DXGI_FORMAT formats[] =
            {
                DXGI_FORMAT_R16G16B16A16_FLOAT, DXGI_FORMAT_R16G16B16A16_UNORM,
                DXGI_FORMAT_R32G32B32A32_FLOAT, DXGI_FORMAT_R32G32_FLOAT,
                DXGI_FORMAT_R16G16_FLOAT, DXGI_FORMAT_R16_FLOAT, DXGI_FORMAT_R16_UNORM,
                DXGI_FORMAT_R11G11B10_FLOAT, DXGI_FORMAT_R10G10B10A2_UNORM,
                DXGI_FORMAT_R8G8_UNORM, DXGI_FORMAT_R8G8B8A8_SNORM,
                DXGI_FORMAT_R16G16_UINT, DXGI_FORMAT_R32_SINT, DXGI_FORMAT_R8G8B8A8_UNORM,
            };

            for (DXGI_FORMAT format : formats)
            {
                assert_texture_upload_roundtrip(format, 7, 3, 0);
            }
            assert_texture_upload_roundtrip(DXGI_FORMAT_R16G16B16A16_FLOAT, 16, 8, 2);
        }

        TEST_METHOD(texture_upload_roundtrips_bc_block_rows_and_small_mips)
        {
            Assert::IsTrue(ff_dx12_init(nullptr));
            const DXGI_FORMAT formats[] =
            {
                DXGI_FORMAT_BC1_UNORM, DXGI_FORMAT_BC2_UNORM, DXGI_FORMAT_BC3_UNORM,
                DXGI_FORMAT_BC4_UNORM, DXGI_FORMAT_BC5_UNORM, DXGI_FORMAT_BC6H_UF16,
                DXGI_FORMAT_BC7_UNORM,
            };

            for (DXGI_FORMAT format : formats)
            {
                assert_texture_upload_roundtrip(format, 8, 8, 0);
                assert_texture_upload_roundtrip(format, 8, 8, 2);
                assert_texture_upload_roundtrip(format, 8, 8, 3);
            }
        }

        TEST_METHOD(texture_upload_rejects_invalid_rows_and_bc_regions)
        {
            Assert::IsTrue(ff_dx12_init(nullptr));
            ff_dx12_commands commands{};
            Assert::IsTrue(ff_dx12_queue_new_commands(ff_dx12_direct_queue(), &commands));
            uint8_t source[256]{};

            ff_dx12_texture_params params = ff_dx12_texture_params_default(8, 8);
            params.format = DXGI_FORMAT_R16G16B16A16_FLOAT;
            ff_dx12_texture hdr{};
            Assert::IsTrue(ff_dx12_texture_init(&hdr, &params));
            params.format = DXGI_FORMAT_BC3_UNORM;
            ff_dx12_texture bc{};
            Assert::IsTrue(ff_dx12_texture_init(&bc, &params));

            {
                scoped_texture_assert_counter counter;
                Assert::IsFalse(ff_dx12_texture_update(&hdr, &commands, 0, 0, 0, 0, source, 4, 2, 31));
                Assert::IsFalse(ff_dx12_texture_update(&hdr, &commands, 0, 0, 0, 0, source, 4, 2, SIZE_MAX));
                Assert::IsFalse(ff_dx12_texture_update(&bc, &commands, 0, 0, 0, 0, source, 8, 8, 31));
                Assert::IsFalse(ff_dx12_texture_update(&bc, &commands, 0, 0, 1, 0, source, 4, 4, 16));
                Assert::IsFalse(ff_dx12_texture_update(&bc, &commands, 0, 0, 0, 0, source, 2, 4, 16));
#ifdef _DEBUG
                Assert::AreEqual((size_t)5, scoped_texture_assert_counter::count);
#else
                Assert::AreEqual((size_t)0, scoped_texture_assert_counter::count);
#endif
            }

            ff_dx12_queue_execute(ff_dx12_direct_queue(), &commands);
            ff_dx12_wait_for_idle();
            Assert::IsTrue(ff_dx12_device_valid());
            ff_dx12_texture_destroy(&bc);
            ff_dx12_texture_destroy(&hdr);
            ff_dx12_wait_for_idle();
        }

        TEST_METHOD(hdr_targets_accept_optimized_clear_and_roundtrip_clear_values)
        {
            Assert::IsTrue(ff_dx12_init(nullptr));
            const struct
            {
                DXGI_FORMAT format;
                uint64_t pixel;
                size_t pixel_bytes;
            } cases[] =
            {
                { DXGI_FORMAT_R16G16B16A16_FLOAT, 0x3C003C003C003C00, 8 },
                { DXGI_FORMAT_R16G16_FLOAT, 0x3C003C00, 4 },
                { DXGI_FORMAT_R32_FLOAT, 0x3F800000, 4 },
                { DXGI_FORMAT_R11G11B10_FLOAT, 0x781E03C0, 4 },
                { DXGI_FORMAT_R10G10B10A2_UNORM, 0xFFFFFFFF, 4 },
            };

            for (const auto& entry : cases)
            {
                const float clear_color[] = { 1, 1, 1, 1 };
                ff_dx12_texture_params params = ff_dx12_texture_params_default(7, 3);
                params.format = entry.format;
                params.optimized_clear_color = clear_color;
                ff_dx12_texture texture{};
                Assert::IsTrue(ff_dx12_texture_init(&texture, &params));
                Assert::IsTrue((texture.resource.desc.Flags & D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET) != 0);
                const D3D12_CLEAR_VALUE optimized = ff_dx12_texture_optimized_clear_value(&texture);
                Assert::IsTrue(optimized.Format == entry.format);
                Assert::AreEqual(0, memcmp(optimized.Color, clear_color, sizeof(clear_color)));

                ff_dx12_target_texture target{};
                Assert::IsTrue(ff_dx12_target_texture_init(&target, &texture, 0, 1, 0));
                ff_dx12_commands commands{};
                Assert::IsTrue(ff_dx12_queue_new_commands(ff_dx12_direct_queue(), &commands));
                ff_dx12_target_texture_clear(&target, &commands, clear_color);

                D3D12_PLACED_SUBRESOURCE_FOOTPRINT footprint{};
                UINT row_count = 0;
                UINT64 row_bytes = 0;
                UINT64 total_bytes = 0;
                ff_dx12_device()->GetCopyableFootprints(&texture.resource.desc, 0, 1, 0,
                    &footprint, &row_count, &row_bytes, &total_bytes);
                Assert::AreEqual((UINT)3, row_count);
                Assert::AreEqual((UINT64)(7 * entry.pixel_bytes), row_bytes);
                ff_dx12_mem_range readback = ff_dx12_mem_allocator_ring_alloc_texture(
                    ff_dx12_readback_allocator(), total_bytes, ff_dx12_commands_next_fence_value(&commands));
                Assert::IsTrue(ff_dx12_mem_range_valid(&readback));
                D3D12_RECT rect{};
                rect.right = 7;
                rect.bottom = 3;
                ff_dx12_commands_readback_texture(&commands, &readback, &footprint.Footprint,
                    &texture.resource, 0, &rect);
                ff_dx12_queue_execute(ff_dx12_direct_queue(), &commands);
                ff_dx12_wait_for_idle();

                const uint8_t* actual = (const uint8_t*)ff_dx12_mem_range_cpu_data(&readback);
                Assert::IsNotNull(actual);
                for (size_t y = 0; y < row_count; y++)
                {
                    for (size_t x = 0; x < 7; x++)
                    {
                        Assert::AreEqual(0, memcmp(&entry.pixel,
                            actual + y * footprint.Footprint.RowPitch + x * entry.pixel_bytes, entry.pixel_bytes));
                    }
                }

                Assert::IsTrue(ff_dx12_device_valid());
                ff_dx12_target_texture_destroy(&target);
                ff_dx12_texture_destroy(&texture);
                ff_dx12_wait_for_idle();
            }
        }

        TEST_METHOD(target_texture_range_matches_the_slice_it_views)
        {
            Assert::IsTrue(ff_dx12_init(nullptr));

            ff_dx12_texture_params params = ff_dx12_texture_params_default(64, 64);
            params.array_size = 4;
            params.mip_count = 2;

            ff_dx12_texture texture{};
            Assert::IsTrue(ff_dx12_texture_init(&texture, &params));

            ff_dx12_target_texture target{};
            Assert::IsTrue(ff_dx12_target_texture_init(&target, &texture, 1, 2, 1));
            Assert::IsTrue(ff_dx12_target_texture_valid(&target));

            const ff_dx12_target_range range = ff_dx12_target_texture_range(&target);
            Assert::AreEqual((size_t)1, range.array_start);
            Assert::AreEqual((size_t)2, range.array_size);
            Assert::AreEqual((size_t)1, range.mip_start);
            Assert::AreEqual((size_t)1, range.mip_size);

            ff_dx12_target_texture_destroy(&target);

            // array_count of 0 means "the rest of the array".
            ff_dx12_target_texture rest{};
            Assert::IsTrue(ff_dx12_target_texture_init(&rest, &texture, 1, 0, 0));
            Assert::AreEqual((size_t)3, ff_dx12_target_texture_range(&rest).array_size);
            ff_dx12_target_texture_destroy(&rest);

            ff_dx12_texture_destroy(&texture);
            ff_dx12_wait_for_idle();
        }

        TEST_METHOD(target_texture_dimensions_match_selected_mip)
        {
            Assert::IsTrue(ff_dx12_init(nullptr));

            ff_dx12_texture_params params = ff_dx12_texture_params_default(65, 17);
            params.mip_count = 7;
            params.array_size = 2;

            ff_dx12_texture texture{};
            Assert::IsTrue(ff_dx12_texture_init(&texture, &params));

            ff_dx12_target_texture base{};
            Assert::IsTrue(ff_dx12_target_texture_init(&base, &texture, 0, 1, 0));
            Assert::AreEqual((size_t)65, ff_dx12_target_texture_width(&base));
            Assert::AreEqual((size_t)17, ff_dx12_target_texture_height(&base));

            ff_dx12_target_texture middle{};
            Assert::IsTrue(ff_dx12_target_texture_init(&middle, &texture, 1, 1, 2));
            Assert::AreEqual((size_t)16, ff_dx12_target_texture_width(&middle));
            Assert::AreEqual((size_t)4, ff_dx12_target_texture_height(&middle));

            ff_dx12_target_texture short_mip{};
            Assert::IsTrue(ff_dx12_target_texture_init(&short_mip, &texture, 1, 1, 4));
            Assert::AreEqual((size_t)4, ff_dx12_target_texture_width(&short_mip));
            Assert::AreEqual((size_t)1, ff_dx12_target_texture_height(&short_mip));

            ff_dx12_target_texture smallest{};
            Assert::IsTrue(ff_dx12_target_texture_init(&smallest, &texture, 1, 1, 6));
            Assert::AreEqual((size_t)1, ff_dx12_target_texture_width(&smallest));
            Assert::AreEqual((size_t)1, ff_dx12_target_texture_height(&smallest));

            ff_dx12_target_texture_destroy(&smallest);
            ff_dx12_target_texture_destroy(&short_mip);
            ff_dx12_target_texture_destroy(&middle);
            ff_dx12_target_texture_destroy(&base);
            ff_dx12_texture_destroy(&texture);
            ff_dx12_wait_for_idle();
        }

        TEST_METHOD(target_texture_selected_mip_clear_covers_rendered_extent)
        {
            Assert::IsTrue(ff_dx12_init(nullptr));

            ff_dx12_texture_params params = ff_dx12_texture_params_default(65, 17);
            params.mip_count = 3;
            params.array_size = 2;
            ff_dx12_texture texture{};
            Assert::IsTrue(ff_dx12_texture_init(&texture, &params));

            ff_dx12_target_texture target{};
            Assert::IsTrue(ff_dx12_target_texture_init(&target, &texture, 1, 1, 2));

            const UINT subresource = (UINT)(params.mip_count + target.mip_level);
            D3D12_PLACED_SUBRESOURCE_FOOTPRINT footprint{};
            UINT row_count = 0;
            UINT64 row_bytes = 0;
            UINT64 total_bytes = 0;
            ff_dx12_device()->GetCopyableFootprints(&texture.resource.desc, subresource, 1, 0,
                &footprint, &row_count, &row_bytes, &total_bytes);
            Assert::AreEqual((UINT)ff_dx12_target_texture_width(&target), footprint.Footprint.Width);
            Assert::AreEqual((UINT)ff_dx12_target_texture_height(&target), footprint.Footprint.Height);
            Assert::AreEqual((UINT)4, row_count);
            Assert::AreEqual((UINT64)64, row_bytes);

            ff_dx12_commands commands{};
            Assert::IsTrue(ff_dx12_queue_new_commands(ff_dx12_direct_queue(), &commands));
            const float clear_color[4] = { 1.0f, 0.0f, 0.0f, 1.0f };
            ff_dx12_target_texture_clear(&target, &commands, clear_color);

            ff_dx12_mem_range readback = ff_dx12_mem_allocator_ring_alloc_texture(
                ff_dx12_readback_allocator(), total_bytes, ff_dx12_commands_next_fence_value(&commands));
            Assert::IsTrue(ff_dx12_mem_range_valid(&readback));
            D3D12_RECT rect{};
            rect.right = (LONG)ff_dx12_target_texture_width(&target);
            rect.bottom = (LONG)ff_dx12_target_texture_height(&target);
            ff_dx12_commands_readback_texture(&commands, &readback, &footprint.Footprint,
                &texture.resource, subresource, &rect);
            ff_dx12_queue_execute(ff_dx12_direct_queue(), &commands);
            ff_dx12_wait_for_idle();

            const uint8_t* pixels = (const uint8_t*)ff_dx12_mem_range_cpu_data(&readback);
            Assert::IsNotNull(pixels);
            const uint8_t expected[4] = { 255, 0, 0, 255 };
            for (size_t y = 0; y < ff_dx12_target_texture_height(&target); y++)
            {
                for (size_t x = 0; x < ff_dx12_target_texture_width(&target); x++)
                {
                    Assert::AreEqual(0, memcmp(expected,
                        pixels + y * footprint.Footprint.RowPitch + x * sizeof(expected), sizeof(expected)));
                }
            }

            ff_dx12_target_texture_destroy(&target);
            ff_dx12_texture_destroy(&texture);
            ff_dx12_wait_for_idle();
        }

        TEST_METHOD(target_texture_slice_transitions_only_its_own_subresources)
        {
            Assert::IsTrue(ff_dx12_init(nullptr));

            ff_dx12_texture_params params = ff_dx12_texture_params_default(64, 64);
            params.array_size = 4;

            ff_dx12_texture texture{};
            Assert::IsTrue(ff_dx12_texture_init(&texture, &params));

            ff_dx12_target_texture target{};
            Assert::IsTrue(ff_dx12_target_texture_init(&target, &texture, 1, 1, 0));

            ff_dx12_commands commands{};
            Assert::IsTrue(ff_dx12_queue_new_commands(ff_dx12_direct_queue(), &commands));

            ff_dx12_resource* resources[1] = { ff_dx12_target_texture_resource(&target) };
            D3D12_CPU_DESCRIPTOR_HANDLE views[1] = { ff_dx12_target_texture_view(&target) };
            ff_dx12_target_range ranges[1] = { ff_dx12_target_texture_range(&target) };

            ff_dx12_commands_targets(&commands, resources, views, ranges, 1, nullptr, nullptr);

            const float color[4] = { 0.0f, 0.0f, 0.0f, 1.0f };
            ff_dx12_target_texture_clear(&target, &commands, color);
            Assert::IsTrue(ff_dx12_target_texture_end_render(&target, &commands));

            ff_dx12_queue_execute(ff_dx12_direct_queue(), &commands);
            ff_dx12_wait_for_idle();

            // Only array slice 1 was made a render target, and end_render returned it to COMMON.
            ff_dx12_resource_state* state = ff_dx12_resource_global_state(&texture.resource);
            for (size_t i = 0; i < 4; i++)
            {
                Assert::IsTrue(D3D12_RESOURCE_STATE_COMMON == ff_dx12_resource_state_get(state, i, nullptr).state);
            }

            ff_dx12_target_texture_destroy(&target);
            ff_dx12_texture_destroy(&texture);
            ff_dx12_wait_for_idle();
        }

        TEST_METHOD(target_texture_begin_render_clears_or_discards)
        {
            Assert::IsTrue(ff_dx12_init(nullptr));

            ff_dx12_texture_params params = ff_dx12_texture_params_default(32, 32);
            ff_dx12_texture texture{};
            Assert::IsTrue(ff_dx12_texture_init(&texture, &params));

            ff_dx12_target_texture target{};
            Assert::IsTrue(ff_dx12_target_texture_init(&target, &texture, 0, 0, 0));
            Assert::AreEqual((size_t)32, ff_dx12_target_texture_width(&target));
            Assert::IsTrue(DXGI_FORMAT_R8G8B8A8_UNORM == ff_dx12_target_texture_format(&target));

            ff_dx12_commands commands{};
            Assert::IsTrue(ff_dx12_queue_new_commands(ff_dx12_direct_queue(), &commands));

            const float color[4] = { 1.0f, 0.0f, 0.0f, 1.0f };
            Assert::IsTrue(ff_dx12_target_texture_begin_render(&target, &commands, color));
            Assert::IsTrue(ff_dx12_target_texture_end_render(&target, &commands));

            // No clear color discards instead.
            Assert::IsTrue(ff_dx12_target_texture_begin_render(&target, &commands, nullptr));
            Assert::IsTrue(ff_dx12_target_texture_end_render(&target, &commands));

            ff_dx12_queue_execute(ff_dx12_direct_queue(), &commands);
            ff_dx12_wait_for_idle();

            ff_dx12_target_texture_destroy(&target);
            ff_dx12_texture_destroy(&texture);
            ff_dx12_wait_for_idle();
        }

        TEST_METHOD(buffer_cpu_grows_and_keeps_data)
        {
            Assert::IsTrue(ff_dx12_init(nullptr));

            ff_dx12_buffer buffer{};
            Assert::IsTrue(ff_dx12_buffer_init_cpu(&buffer, nullptr, ff_dx12_buffer_type_vertex));
            Assert::IsTrue(ff_dx12_buffer_valid(&buffer));
            Assert::IsTrue(ff_dx12_buffer_writable(&buffer));

            uint8_t small_data[16];
            for (size_t i = 0; i < _countof(small_data); i++)
            {
                small_data[i] = (uint8_t)i;
            }

            Assert::IsTrue(ff_dx12_buffer_update(&buffer, nullptr, small_data, sizeof(small_data)));
            Assert::AreEqual((size_t)16, ff_dx12_buffer_size(&buffer));
            Assert::AreEqual(0, memcmp(ff_dx12_buffer_cpu_data(&buffer), small_data, sizeof(small_data)));

            // Growing past the current capacity must not lose the new contents.
            uint8_t big_data[1024];
            for (size_t i = 0; i < _countof(big_data); i++)
            {
                big_data[i] = (uint8_t)(i * 7);
            }

            Assert::IsTrue(ff_dx12_buffer_update(&buffer, nullptr, big_data, sizeof(big_data)));
            Assert::AreEqual((size_t)1024, ff_dx12_buffer_size(&buffer));
            Assert::AreEqual(0, memcmp(ff_dx12_buffer_cpu_data(&buffer), big_data, sizeof(big_data)));

            ff_dx12_buffer_destroy(&buffer);
            ff_dx12_wait_for_idle();
        }

        TEST_METHOD(shared_cpu_buffers_grow_without_destroying_sibling_storage)
        {
            ff_arena_declare_stack(storage_arena, 1024);
            ff_dx12_buffer buffers[2]{};
            uint8_t bytes[8192];
            for (size_t i = 0; i < sizeof(bytes); i++)
            {
                bytes[i] = (uint8_t)(i * 7);
            }

            for (auto& buffer : buffers)
            {
                Assert::IsTrue(ff_dx12_buffer_init_cpu(&buffer, &storage_arena, ff_dx12_buffer_type_vertex));
                Assert::IsTrue(buffer.storage_arena == &storage_arena);
                Assert::IsNull(buffer.arena.heap);
            }
            Assert::IsTrue(ff_dx12_buffer_update(&buffers[0], nullptr, bytes, 16));
            Assert::IsTrue(ff_dx12_buffer_update(&buffers[1], nullptr, bytes, sizeof(bytes)));
            Assert::IsTrue(ff_dx12_buffer_update(&buffers[0], nullptr, bytes, sizeof(bytes)));
            Assert::AreEqual(0, memcmp(buffers[0].cpu_data, bytes, sizeof(bytes)));

            const ff_arena_marker marker = ff_arena_mark(&storage_arena);
            ff_dx12_buffer_destroy(&buffers[0]);
            ff_dx12_buffer_destroy(&buffers[0]);
            Assert::IsTrue(marker == ff_arena_mark(&storage_arena));
            Assert::AreEqual(sizeof(bytes), ff_dx12_buffer_size(&buffers[1]));
            Assert::AreEqual(0, memcmp(buffers[1].cpu_data, bytes, sizeof(bytes)));
            ff_dx12_buffer_destroy(&buffers[1]);
            ff_arena_destroy(&storage_arena);
        }

        TEST_METHOD(buffer_update_skips_identical_data_but_bumps_on_change)
        {
            Assert::IsTrue(ff_dx12_init(nullptr));

            ff_dx12_buffer buffer{};
            Assert::IsTrue(ff_dx12_buffer_init_cpu(&buffer, nullptr, ff_dx12_buffer_type_vertex));

            uint8_t data[32] = { 1, 2, 3 };
            Assert::IsTrue(ff_dx12_buffer_update(&buffer, nullptr, data, sizeof(data)));

            const size_t version = ff_dx12_buffer_version(&buffer);

            // Identical data is a no-op, so the version must not move.
            Assert::IsTrue(ff_dx12_buffer_update(&buffer, nullptr, data, sizeof(data)));
            Assert::AreEqual(version, ff_dx12_buffer_version(&buffer));

            data[0] = 99;
            Assert::IsTrue(ff_dx12_buffer_update(&buffer, nullptr, data, sizeof(data)));
            Assert::AreEqual(version + 1, ff_dx12_buffer_version(&buffer));

            ff_dx12_buffer_destroy(&buffer);
            ff_dx12_wait_for_idle();
        }

        TEST_METHOD(failed_static_buffer_and_palette_uploads_preserve_borrowed_storage)
        {
            Assert::IsTrue(ff_dx12_init(nullptr));
            ff_arena_declare_stack(arena, 512);
            const ff_string_view sibling = ff_string_copy(FF_SVL("keep sibling"), &arena);
            const ff_arena_marker marker = ff_arena_mark(&arena);
            const auto active_buffer = arena.buffer;
            ff_dx12_commands commands{};
            Assert::IsTrue(ff_dx12_queue_new_commands(ff_dx12_direct_queue(), &commands));
            uint32_t colors[FF_PALETTE_SIZE * 2];
            for (size_t i = 0; i < std::size(colors); i++)
            {
                colors[i] = (uint32_t)i | 0xff000000;
            }

            ff_dx12_buffer buffer{};
            ff_dx12_palette_data palette{};
            for (size_t repeat = 0; repeat < 16; repeat++)
            {
                ff_arena* storage = repeat % 2 ? &arena : nullptr;
                bool buffer_result;
                bool palette_result;
                {
                    scoped_texture_assert_counter counter;
                    ff_dx12_mem_allocator* upload = ff_dx12_upload_allocator();
                    const bool ring = upload->ring;
                    upload->ring = false;
                    buffer_result = ff_dx12_buffer_init_gpu_static(&buffer, storage,
                        ff_dx12_buffer_type_vertex, &commands, colors, sizeof(colors));
                    palette_result = ff_dx12_palette_data_init(&palette, storage, &commands, colors, 2);
                    upload->ring = ring;
#ifdef _DEBUG
                    Assert::AreEqual((size_t)4, scoped_texture_assert_counter::count);
#else
                    Assert::AreEqual((size_t)0, scoped_texture_assert_counter::count);
#endif
                }
                Assert::IsFalse(buffer_result);
                Assert::IsFalse(palette_result);
                Assert::IsNull(buffer.cpu_data);
                Assert::IsNull(buffer.storage_arena);
                Assert::IsNull(buffer.arena.heap);
                Assert::IsFalse(buffer.has_resource);
                Assert::IsNull(palette.colors);
                Assert::IsNull(palette.row_hashes);
                Assert::IsNull(palette.storage_arena);
                Assert::IsNull(palette.arena.heap);
                Assert::IsFalse(ff_dx12_texture_valid(&palette.texture));
                ff_dx12_buffer_destroy(&buffer);
                ff_dx12_palette_data_destroy(&palette);
                Assert::IsTrue(marker == ff_arena_mark(&arena));
                Assert::IsTrue(active_buffer == arena.buffer);
                Assert::IsTrue(ff_string_equal(sibling, FF_SVL("keep sibling")));
            }

            Assert::IsTrue(ff_dx12_buffer_init_gpu_static(&buffer, &arena,
                ff_dx12_buffer_type_vertex, &commands, colors, sizeof(colors)));
            Assert::IsTrue(ff_dx12_palette_data_init(&palette, &arena, &commands, colors, 2));
            Assert::AreEqual(sizeof(colors), buffer.cpu_size);
            Assert::AreEqual((size_t)2, palette.row_count);
            Assert::AreEqual(0, memcmp(buffer.cpu_data, colors, sizeof(colors)));
            Assert::AreEqual(0, memcmp(palette.colors, colors, sizeof(colors)));
            Assert::IsTrue(palette.row_hashes[0] != 0 && palette.row_hashes[1] != 0);
            Assert::IsTrue(palette.row_hashes[0] != palette.row_hashes[1]);
            ff_dx12_queue_execute(ff_dx12_direct_queue(), &commands);
            ff_dx12_wait_for_idle();
            const ff_arena_marker committed = ff_arena_mark(&arena);
            ff_dx12_palette_data_destroy(&palette);
            ff_dx12_buffer_destroy(&buffer);
            Assert::IsTrue(committed == ff_arena_mark(&arena));
            Assert::IsTrue(ff_string_equal(sibling, FF_SVL("keep sibling")));
            ff_arena_destroy(&arena);
        }

        TEST_METHOD(buffer_gpu_static_uploads_and_gives_a_vertex_view)
        {
            Assert::IsTrue(ff_dx12_init(nullptr));

            float vertices[12];
            for (size_t i = 0; i < _countof(vertices); i++)
            {
                vertices[i] = (float)i;
            }

            ff_dx12_commands commands{};
            Assert::IsTrue(ff_dx12_queue_new_commands(ff_dx12_direct_queue(), &commands));

            ff_dx12_buffer buffer{};
            Assert::IsTrue(ff_dx12_buffer_init_gpu_static(&buffer, nullptr, ff_dx12_buffer_type_vertex,
                &commands, vertices, sizeof(vertices)));

            Assert::IsTrue(ff_dx12_buffer_valid(&buffer));
            Assert::IsFalse(ff_dx12_buffer_writable(&buffer));
            Assert::AreEqual(sizeof(vertices), ff_dx12_buffer_size(&buffer));
            Assert::IsNotNull(ff_dx12_buffer_resource(&buffer));

            const D3D12_VERTEX_BUFFER_VIEW view = ff_dx12_buffer_vertex_view(&buffer, sizeof(float) * 3, 0, 0);
            Assert::IsTrue(view.BufferLocation != 0);
            Assert::AreEqual((UINT)sizeof(vertices), view.SizeInBytes);
            Assert::AreEqual((UINT)(sizeof(float) * 3), view.StrideInBytes);

            ff_dx12_queue_execute(ff_dx12_direct_queue(), &commands);
            ff_dx12_wait_for_idle();

            ff_dx12_buffer_destroy(&buffer);
            ff_dx12_wait_for_idle();
        }

        TEST_METHOD(buffer_gpu_grows_across_maps_and_keeps_a_valid_address)
        {
            Assert::IsTrue(ff_dx12_init(nullptr));

            ff_dx12_buffer buffer{};
            Assert::IsTrue(ff_dx12_buffer_init_gpu(&buffer, ff_dx12_buffer_type_index, 0));
            Assert::IsNull(buffer.arena.heap);
            Assert::IsNull(buffer.storage_arena);

            // No resource until the first write.
            Assert::IsFalse(ff_dx12_buffer_valid(&buffer));

            ff_dx12_commands commands{};
            Assert::IsTrue(ff_dx12_queue_new_commands(ff_dx12_direct_queue(), &commands));

            uint16_t indexes[64];
            for (size_t i = 0; i < _countof(indexes); i++)
            {
                indexes[i] = (uint16_t)i;
            }

            Assert::IsTrue(ff_dx12_buffer_update(&buffer, &commands, indexes, sizeof(indexes)));
            Assert::IsTrue(ff_dx12_buffer_valid(&buffer));

            const D3D12_INDEX_BUFFER_VIEW view = ff_dx12_buffer_index_view(&buffer, DXGI_FORMAT_R16_UINT, 0, 0);
            Assert::IsTrue(view.BufferLocation != 0);
            Assert::AreEqual((UINT)sizeof(indexes), view.SizeInBytes);

            // A bigger write forces a new, larger resource.
            uint16_t more_indexes[4096];
            for (size_t i = 0; i < _countof(more_indexes); i++)
            {
                more_indexes[i] = (uint16_t)i;
            }

            Assert::IsTrue(ff_dx12_buffer_update(&buffer, &commands, more_indexes, sizeof(more_indexes)));
            Assert::IsTrue(ff_dx12_buffer_size(&buffer) >= sizeof(more_indexes));
            Assert::IsTrue(ff_dx12_buffer_gpu_address(&buffer) != 0);

            ff_dx12_queue_execute(ff_dx12_direct_queue(), &commands);
            ff_dx12_wait_for_idle();

            ff_dx12_buffer_destroy(&buffer);
            ff_dx12_wait_for_idle();
        }

        TEST_METHOD(buffer_map_unmap_writes_contents)
        {
            Assert::IsTrue(ff_dx12_init(nullptr));

            ff_dx12_buffer buffer{};
            Assert::IsTrue(ff_dx12_buffer_init_gpu(&buffer, ff_dx12_buffer_type_vertex, 256));

            ff_dx12_commands commands{};
            Assert::IsTrue(ff_dx12_queue_new_commands(ff_dx12_direct_queue(), &commands));

            void* data = ff_dx12_buffer_map(&buffer, &commands, 128);
            Assert::IsNotNull(data);
            memset(data, 0xCD, 128);
            ff_dx12_buffer_unmap(&buffer, &commands);

            // Unmap must release the mapped range so the next map can succeed.
            void* again = ff_dx12_buffer_map(&buffer, &commands, 64);
            Assert::IsNotNull(again);
            ff_dx12_buffer_unmap(&buffer, &commands);

            ff_dx12_queue_execute(ff_dx12_direct_queue(), &commands);
            ff_dx12_wait_for_idle();

            ff_dx12_buffer_destroy(&buffer);
            ff_dx12_wait_for_idle();
        }

        TEST_METHOD(buffer_views_reject_mismatched_types)
        {
            Assert::IsTrue(ff_dx12_init(nullptr));

            ff_dx12_commands commands{};
            Assert::IsTrue(ff_dx12_queue_new_commands(ff_dx12_direct_queue(), &commands));

            uint16_t data[16] = { 0 };

            ff_dx12_buffer index_buffer{};
            Assert::IsTrue(ff_dx12_buffer_init_gpu_static(&index_buffer, nullptr, ff_dx12_buffer_type_index, &commands, data, sizeof(data)));

            // An index buffer has no vertex view, and vice versa.
            Assert::AreEqual((UINT64)0, ff_dx12_buffer_vertex_view(&index_buffer, 4, 0, 0).BufferLocation);
            Assert::IsTrue(ff_dx12_buffer_index_view(&index_buffer, DXGI_FORMAT_R16_UINT, 0, 0).BufferLocation != 0);

            // A partial index view starts past the beginning of the buffer.
            const D3D12_INDEX_BUFFER_VIEW partial = ff_dx12_buffer_index_view(&index_buffer, DXGI_FORMAT_R16_UINT, 4, 4);
            Assert::AreEqual((UINT)8, partial.SizeInBytes);
            Assert::IsTrue(partial.BufferLocation > ff_dx12_buffer_gpu_address(&index_buffer));

            ff_dx12_queue_execute(ff_dx12_direct_queue(), &commands);
            ff_dx12_wait_for_idle();

            ff_dx12_buffer_destroy(&index_buffer);
            ff_dx12_wait_for_idle();
        }

        TEST_METHOD(prepare_render_retires_ring_allocations)
        {
            Assert::IsTrue(ff_dx12_init(nullptr));

            ff_dx12_buffer buffer{};
            Assert::IsTrue(ff_dx12_buffer_init_gpu(&buffer, ff_dx12_buffer_type_vertex, 0));

            uint8_t data[256] = { 0 };

            for (size_t i = 0; i < 64; i++)
            {
                Assert::IsTrue(ff_dx12_prepare_render());

                ff_dx12_commands commands{};
                Assert::IsTrue(ff_dx12_queue_new_commands(ff_dx12_direct_queue(), &commands));

                data[0] = (uint8_t)i;
                Assert::IsTrue(ff_dx12_buffer_update(&buffer, &commands, data, sizeof(data)));

                ff_dx12_queue_execute(ff_dx12_direct_queue(), &commands);
                ff_dx12_wait_for_idle();
            }

            Assert::IsTrue(ff_dx12_prepare_render());

            ff_dx12_buffer_destroy(&buffer);
            ff_dx12_wait_for_idle();
        }
    };
}
