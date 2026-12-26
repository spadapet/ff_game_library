#include "pch.h"

extern "C"
{
#include "../../../source/ff.base.c/dx12/dx12_internal.h"
}

namespace ff::test::dx12
{
    TEST_CLASS(dx12_queue_tests)
    {
    public:
        TEST_METHOD_CLEANUP(cleanup)
        {
            ff_dx12_destroy();
        }

        static D3D12_RESOURCE_DESC buffer_desc(UINT64 size = 1024)
        {
            D3D12_RESOURCE_DESC desc{};
            desc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
            desc.Width = size;
            desc.Height = 1;
            desc.DepthOrArraySize = 1;
            desc.MipLevels = 1;
            desc.Format = DXGI_FORMAT_UNKNOWN;
            desc.SampleDesc.Count = 1;
            desc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
            return desc;
        }

        TEST_METHOD(global_queues_are_valid_after_init)
        {
            Assert::IsTrue(ff_dx12_init(nullptr));

            Assert::IsTrue(ff_dx12_queue_valid(ff_dx12_direct_queue()));
            Assert::IsTrue(ff_dx12_queue_valid(ff_dx12_copy_queue()));
            Assert::IsTrue(ff_dx12_queue_valid(ff_dx12_compute_queue()));

            Assert::IsTrue(ff_dx12_direct_queue() == ff_dx12_queue_from_type(D3D12_COMMAND_LIST_TYPE_DIRECT));
            Assert::IsTrue(ff_dx12_copy_queue() == ff_dx12_queue_from_type(D3D12_COMMAND_LIST_TYPE_COPY));
            Assert::IsTrue(ff_dx12_compute_queue() == ff_dx12_queue_from_type(D3D12_COMMAND_LIST_TYPE_COMPUTE));

            Assert::AreEqual((int)D3D12_COMMAND_LIST_TYPE_COPY, (int)ff_dx12_queue_type(ff_dx12_copy_queue()));
        }

        TEST_METHOD(unicode_queue_names_remain_valid)
        {
            Assert::IsTrue(ff_dx12_init(nullptr));
            std::string long_name;
            for (size_t i = 0; i < 63; i++)
            {
                long_name += "\xE2\x82\xAC";
            }
            ff_dx12_queue queue{};
            Assert::IsTrue(ff_dx12_queue_init(&queue, ff_string_view{ long_name.data(), long_name.size() }, D3D12_COMMAND_LIST_TYPE_DIRECT));
            ff_dx12_commands commands{};
            Assert::IsTrue(ff_dx12_queue_new_commands(&queue, &commands));
            ff_dx12_commands_destroy(&commands);
            ff_dx12_queue_destroy(&queue);

            const std::string split_pair = std::string(62, 'a') + "\xF0\x9F\x98\x80";
            Assert::IsTrue(ff_dx12_queue_init(&queue, ff_string_view{ split_pair.data(), split_pair.size() }, D3D12_COMMAND_LIST_TYPE_DIRECT));
            ff_dx12_queue_destroy(&queue);
            Assert::IsTrue(ff_dx12_queue_init(&queue, FF_SVL("bad\xFF"), D3D12_COMMAND_LIST_TYPE_DIRECT));
            Assert::AreEqual((wchar_t)0, queue.name[0]);
            ff_dx12_queue_destroy(&queue);
        }

        TEST_METHOD(wait_for_idle_completes)
        {
            Assert::IsTrue(ff_dx12_init(nullptr));

            ff_dx12_queue_wait_for_idle(ff_dx12_direct_queue());
            ff_dx12_wait_for_idle();
        }

        TEST_METHOD(new_commands_produces_valid_commands)
        {
            Assert::IsTrue(ff_dx12_init(nullptr));

            ff_dx12_commands commands{};
            Assert::IsTrue(ff_dx12_queue_new_commands(ff_dx12_direct_queue(), &commands));
            Assert::IsTrue(ff_dx12_commands_valid(&commands));
            Assert::IsTrue(ff_dx12_commands_queue(&commands) == ff_dx12_direct_queue());
            Assert::IsNotNull(ff_dx12_commands_list(&commands));

            ff_dx12_commands_destroy(&commands);
            Assert::IsFalse(ff_dx12_commands_valid(&commands));
        }

        TEST_METHOD(recording_waits_survive_tracker_resets_in_submission_scratch)
        {
            Assert::IsTrue(ff_dx12_init(nullptr));
            ff_dx12_queue* queue = ff_dx12_direct_queue();
            const size_t count = FF_DX12_FENCE_VALUES_INLINE_MAX * 2 + 1;
            ff_dx12_fence fences[count]{};
            ff_dx12_commands commands[2]{};
            ff_arena_declare_stack(submission_arena, 1024);
            ff_dx12_fence_values submission_waits{};
            ff_dx12_fence_values_init(&submission_waits, &submission_arena);

            for (size_t i = 0; i < count; i++)
            {
                Assert::IsTrue(ff_dx12_fence_init(&fences[i], FF_SVL("recording wait"), 1));
            }

            ff_dx12_command_cache* caches[2]{};
            for (size_t command_index = 0; command_index < _countof(commands); command_index++)
            {
                ff_dx12_commands& command = commands[command_index];
                Assert::IsTrue(ff_dx12_queue_new_commands(queue, &command));
                caches[command_index] = command.cache;
                Assert::IsTrue(command.cache->wait_before_execute.arena == &command.cache->resource_tracker.arena);
                for (size_t i = 0; i < count; i++)
                {
                    ff_dx12_fence_values_add(&command.cache->wait_before_execute, ff_dx12_fence_next_value(&fences[i]));
                }
                Assert::AreEqual(count, command.cache->wait_before_execute.count);
                Assert::IsNotNull(command.cache->wait_before_execute.overflow);
            }

            internal_ff_dx12_commands_close_lists(&commands[0], nullptr, &commands[1], &submission_waits);
            Assert::IsNull(caches[0]->wait_before_execute.overflow);
            Assert::AreEqual((size_t)0, caches[0]->wait_before_execute.overflow_capacity);
            internal_ff_dx12_commands_close_lists(&commands[1], &commands[0], nullptr, &submission_waits);

            for (size_t i = 0; i < _countof(commands); i++)
            {
                ff_dx12_commands& command = commands[i];
                Assert::AreEqual((size_t)0, caches[i]->wait_before_execute.count);
                Assert::IsNull(caches[i]->wait_before_execute.overflow);
                uint8_t* overwrite = ff_arena_alloc_type(&caches[i]->resource_tracker.arena, uint8_t, 16384);
                memset(overwrite, 0xCD, 16384);
                Assert::IsNotNull(internal_ff_dx12_commands_take_cache(&command));
                Assert::IsNull(caches[i]->wait_before_execute.overflow);
                Assert::AreEqual((size_t)0, caches[i]->wait_before_execute.overflow_capacity);
            }

            Assert::AreEqual(count, submission_waits.count);
            const ff_dx12_fence_value* values = ff_dx12_fence_values_data(&submission_waits);
            for (size_t i = 0; i < count; i++)
            {
                Assert::IsTrue(values[i].fence == &fences[i]);
                Assert::AreEqual((uint64_t)2, values[i].value);
                ff_dx12_fence_destroy(&fences[i]);
            }
            ff_arena_destroy(&submission_arena);
        }

        TEST_METHOD(execute_returns_fence_value_that_completes)
        {
            Assert::IsTrue(ff_dx12_init(nullptr));

            ff_dx12_commands commands{};
            Assert::IsTrue(ff_dx12_queue_new_commands(ff_dx12_direct_queue(), &commands));

            ff_dx12_fence_value value = ff_dx12_queue_execute(ff_dx12_direct_queue(), &commands);
            Assert::IsFalse(ff_dx12_commands_valid(&commands));

            ff_dx12_fence_value_wait(value, nullptr);
            Assert::IsTrue(ff_dx12_fence_value_complete(value));
        }

        // Many round trips should recycle a small, bounded set of allocators and command lists
        // rather than creating a new pair every time.
        TEST_METHOD(repeated_execute_recycles_caches_and_allocators)
        {
            Assert::IsTrue(ff_dx12_init(nullptr));
            ff_dx12_queue* queue = ff_dx12_direct_queue();
            const size_t count = FF_DX12_FENCE_VALUES_INLINE_MAX + 1;
            ff_dx12_fence fences[count]{};
            for (auto& fence : fences)
            {
                Assert::IsTrue(ff_dx12_fence_init(&fence, FF_SVL("recycled wait"), 1));
            }

            for (int i = 0; i < 64; i++)
            {
                ff_dx12_commands commands{};
                Assert::IsTrue(ff_dx12_queue_new_commands(queue, &commands));
                ff_dx12_command_cache* cache = commands.cache;
                Assert::IsNull(cache->wait_before_execute.overflow);
                Assert::IsTrue(cache->wait_before_execute.arena == &cache->resource_tracker.arena);
                ff_dx12_fence_value pending[count]{};
                for (size_t j = 0; j < count; j++)
                {
                    pending[j] = ff_dx12_fence_signal_later(&fences[j]);
                    ff_dx12_fence_values_add(&cache->wait_before_execute, pending[j]);
                }
                Assert::AreEqual(count, cache->wait_before_execute.count);
                Assert::IsNotNull(cache->wait_before_execute.overflow);
                ff_dx12_fence_value value = ff_dx12_queue_execute(queue, &commands);
                for (const auto& dependency : pending)
                {
                    ff_dx12_fence_value_signal(dependency, nullptr);
                }
                ff_dx12_fence_value_wait(value, nullptr);
                Assert::IsNull(cache->wait_before_execute.overflow);
                Assert::AreEqual((size_t)0, cache->wait_before_execute.overflow_capacity);
            }

            for (auto& fence : fences)
            {
                ff_dx12_fence_destroy(&fence);
            }
            Assert::IsTrue(queue->list_counter <= 4);
            Assert::IsTrue(queue->allocator_counter <= 8);
        }

        TEST_METHOD(command_cache_reset_failures_retain_allocators_for_retry)
        {
            Assert::IsTrue(ff_dx12_init(nullptr));

            for (size_t stage = 1; stage <= 4; stage++)
            {
                ff_dx12_queue queue{};
                Assert::IsTrue(ff_dx12_queue_init(&queue, FF_SVL("reset retry queue"),
                    D3D12_COMMAND_LIST_TYPE_DIRECT));

                ff_dx12_commands first{};
                Assert::IsTrue(ff_dx12_queue_new_commands(&queue, &first));
                ff_dx12_command_cache* failed_cache = first.cache;
                ff_dx12_commands_destroy(&first);
                ff_dx12_queue_wait_for_idle(&queue);

                internal_ff_dx12_simulate_command_cache_reset_failure(stage);
                ff_dx12_commands replacement{};
                Assert::IsTrue(ff_dx12_queue_new_commands(&queue, &replacement));

                ID3D12CommandAllocator* allocator = failed_cache->allocator;
                ID3D12CommandAllocator* allocator_before = failed_cache->allocator_before;
                Assert::IsNotNull(allocator);
                Assert::IsNotNull(allocator_before);
                Assert::IsTrue(failed_cache->needs_reset);
                allocator->AddRef();
                allocator_before->AddRef();

                ff_dx12_commands retry{};
                Assert::IsTrue(ff_dx12_queue_new_commands(&queue, &retry));
                Assert::IsTrue(retry.cache == failed_cache);
                Assert::IsTrue(retry.cache->allocator == allocator);
                Assert::IsTrue(retry.cache->allocator_before == allocator_before);

                ff_dx12_commands_destroy(&retry);
                ff_dx12_commands_destroy(&replacement);
                ff_dx12_queue_wait_for_idle(&queue);
                ff_dx12_queue_destroy(&queue);

                Assert::AreEqual(0ul, allocator->Release());
                Assert::AreEqual(0ul, allocator_before->Release());
            }
        }

        // Two command lists alive at once must not share a cache.
        TEST_METHOD(concurrent_commands_use_separate_caches)
        {
            Assert::IsTrue(ff_dx12_init(nullptr));
            ff_dx12_queue* queue = ff_dx12_direct_queue();

            ff_dx12_commands a{};
            ff_dx12_commands b{};
            Assert::IsTrue(ff_dx12_queue_new_commands(queue, &a));
            Assert::IsTrue(ff_dx12_queue_new_commands(queue, &b));

            Assert::IsTrue(a.cache != b.cache);
            Assert::IsTrue(ff_dx12_commands_list(&a) != ff_dx12_commands_list(&b));

            ff_dx12_commands* many[] = { &a, &b };
            ff_dx12_queue_execute_many(queue, many, 2);

            Assert::IsFalse(ff_dx12_commands_valid(&a));
            Assert::IsFalse(ff_dx12_commands_valid(&b));

            ff_dx12_queue_wait_for_idle(queue);
        }

        // Commands that are never executed stay on queue->caches_in_use, which only a successful
        // execute splices out. Destroying the queue has to release them anyway, or their lists,
        // allocators, fences and trackers keep the device alive forever. Surviving teardown proves
        // nothing on its own, so this holds a reference to an abandoned command list and checks
        // that the queue really dropped its own.
        TEST_METHOD(abandoned_commands_are_released_by_queue_destroy)
        {
            Assert::IsTrue(ff_dx12_init(nullptr));
            ff_dx12_queue* queue = ff_dx12_direct_queue();

            ID3D12GraphicsCommandList1* watched = nullptr;

            for (int i = 0; i < 8; i++)
            {
                ff_dx12_commands commands{};
                Assert::IsTrue(ff_dx12_queue_new_commands(queue, &commands));

                // Touch the list so the allocator and tracker are really in use, then walk away
                // without executing or destroying.
                ID3D12GraphicsCommandList1* list = ff_dx12_commands_list(&commands);
                Assert::IsNotNull(list);

                if (!watched)
                {
                    watched = list;
                    watched->AddRef();
                }
            }

            Assert::IsNotNull(queue->caches_in_use);

            ff_dx12_destroy();

            // Ours must now be the only reference left. A leaked cache would still be holding one.
            Assert::AreEqual(0ul, watched->Release());
        }

        // A fence value handed out by execute must be truthfully complete once reached: the
        // keep-alive list, allocator recycling and the upload ring all read it as "the GPU is
        // finished with these resources".
        TEST_METHOD(executed_fence_values_are_complete_after_idle)
        {
            Assert::IsTrue(ff_dx12_init(nullptr));
            ff_dx12_queue* queue = ff_dx12_direct_queue();

            ff_dx12_commands a{};
            ff_dx12_commands b{};
            Assert::IsTrue(ff_dx12_queue_new_commands(queue, &a));
            Assert::IsTrue(ff_dx12_queue_new_commands(queue, &b));

            const ff_dx12_fence_value a_value = ff_dx12_commands_next_fence_value(&a);
            const ff_dx12_fence_value b_value = ff_dx12_commands_next_fence_value(&b);

            ff_dx12_commands* many[] = { &a, &b };
            ff_dx12_queue_execute_many(queue, many, 2);

            ff_dx12_queue_wait_for_idle(queue);

            Assert::IsTrue(ff_dx12_fence_value_complete(a_value));
            Assert::IsTrue(ff_dx12_fence_value_complete(b_value));
        }

        TEST_METHOD(execute_many_with_zero_or_null_is_harmless)
        {
            Assert::IsTrue(ff_dx12_init(nullptr));
            ff_dx12_queue* queue = ff_dx12_direct_queue();

            ff_dx12_queue_execute_many(queue, nullptr, 0);

            ff_dx12_commands* none[] = { nullptr, nullptr };
            ff_dx12_queue_execute_many(queue, none, 2);

            ff_dx12_commands invalid{};
            ff_dx12_commands* mixed[] = { &invalid };
            ff_dx12_queue_execute_many(queue, mixed, 1);
        }

        // More commands than any fixed-size scratch array would hold.
        TEST_METHOD(execute_many_handles_large_batches)
        {
            Assert::IsTrue(ff_dx12_init(nullptr));
            ff_dx12_queue* queue = ff_dx12_direct_queue();

            const size_t count = 64;
            ff_dx12_commands commands[count]{};
            ff_dx12_commands* pointers[count]{};

            for (size_t i = 0; i < count; i++)
            {
                Assert::IsTrue(ff_dx12_queue_new_commands(queue, &commands[i]));
                pointers[i] = &commands[i];
            }

            ff_dx12_queue_execute_many(queue, pointers, count);

            for (size_t i = 0; i < count; i++)
            {
                Assert::IsFalse(ff_dx12_commands_valid(&commands[i]));
            }

            ff_dx12_queue_wait_for_idle(queue);
        }

        TEST_METHOD(custom_queue_cycles_reuse_fence_slots_without_stale_value_aliases)
        {
            Assert::IsTrue(ff_dx12_init(nullptr));

            const size_t iterations = 16;
            size_t fence_count = 0;
            ff_dx12_fence_value stale_value{};
            ff_dx12_fence* first_fence = nullptr;

            for (size_t i = 0; i < iterations; i++)
            {
                ff_dx12_queue queue{};
                Assert::IsTrue(ff_dx12_queue_init(&queue, FF_SVL("recycled queue"),
                    D3D12_COMMAND_LIST_TYPE_DIRECT));

                ff_dx12_commands commands{};
                Assert::IsTrue(ff_dx12_queue_new_commands(&queue, &commands));
                ff_dx12_fence_value value = ff_dx12_queue_execute(&queue, &commands);
                ff_dx12_fence_value_wait(value, nullptr);

                if (!i)
                {
                    first_fence = value.fence;
                    stale_value = value;
                    fence_count = internal_ff_dx12_command_fence_count();
                    Assert::AreEqual((size_t)1, fence_count);
                }
                else
                {
                    Assert::IsTrue(value.fence == first_fence);
                    Assert::AreEqual(fence_count, internal_ff_dx12_command_fence_count());
                    Assert::IsFalse(ff_dx12_fence_value_valid(stale_value));
                    Assert::IsTrue(ff_dx12_fence_value_complete(stale_value));
                }

                ff_dx12_queue_destroy(&queue);
            }
        }

        TEST_METHOD(reused_fence_slots_keep_stale_and_current_set_values_distinct)
        {
            Assert::IsTrue(ff_dx12_init(nullptr));
            ff_dx12_queue queue{};
            Assert::IsTrue(ff_dx12_queue_init(&queue, FF_SVL("stale fence set"), D3D12_COMMAND_LIST_TYPE_DIRECT));
            ff_dx12_commands commands{};
            Assert::IsTrue(ff_dx12_queue_new_commands(&queue, &commands));
            ff_dx12_fence_value stale = ff_dx12_commands_next_fence_value(&commands);
            for (size_t i = 0; i < 32; i++)
            {
                stale = ff_dx12_fence_signal_later(stale.fence);
            }
            ff_dx12_queue_destroy(&queue);
            ff_dx12_commands_destroy(&commands);
            ff_dx12_fence_value_signal(stale, nullptr);
            Assert::IsFalse(ff_dx12_fence_value_valid(stale));
            Assert::IsTrue(ff_dx12_fence_value_complete(stale));

            Assert::IsTrue(ff_dx12_queue_init(&queue, FF_SVL("replacement fence set"), D3D12_COMMAND_LIST_TYPE_DIRECT));
            Assert::IsTrue(ff_dx12_queue_new_commands(&queue, &commands));
            ff_dx12_fence_value current = ff_dx12_commands_next_fence_value(&commands);
            Assert::IsTrue(stale.fence == current.fence);
            Assert::AreNotEqual(stale.generation, current.generation);
            Assert::IsTrue(stale.value > current.value);
            ff_dx12_fence_values values{};
            ff_dx12_fence_values_init(&values, nullptr);
            ff_dx12_fence_values_add(&values, stale);
            ff_dx12_fence_values_add(&values, current);
            Assert::IsFalse(ff_dx12_fence_values_complete(&values));
            ff_dx12_fence_value_signal(stale, nullptr);
            Assert::IsFalse(ff_dx12_fence_value_complete(current));
            ff_dx12_fence_value_signal(current, nullptr);
            Assert::IsTrue(ff_dx12_fence_values_complete(&values));
            Assert::AreEqual<size_t>(0, values.count);
            ff_dx12_commands_destroy(&commands);
            ff_dx12_queue_destroy(&queue);
        }

        TEST_METHOD(queue_destroy_unlinks_each_cache_before_spilled_dependency_cleanup)
        {
            Assert::IsTrue(ff_dx12_init(nullptr));
            ff_dx12_queue queue{};
            Assert::IsTrue(ff_dx12_queue_init(&queue, FF_SVL("multiple spilled caches"), D3D12_COMMAND_LIST_TYPE_DIRECT));
            ff_dx12_commands commands[3]{};
            ff_dx12_fence_value values[_countof(commands)]{};
            for (size_t i = 0; i < _countof(commands); i++)
            {
                Assert::IsTrue(ff_dx12_queue_new_commands(&queue, &commands[i]));
                values[i] = ff_dx12_commands_next_fence_value(&commands[i]);
            }

            ff_dx12_fence independent[FF_DX12_FENCE_VALUES_INLINE_MAX + 2]{};
            for (auto& fence : independent)
            {
                Assert::IsTrue(ff_dx12_fence_init(&fence, FF_SVL("unsubmitted external wait"), 1));
                for (auto& command : commands)
                {
                    ff_dx12_fence_values_add(&command.cache->wait_before_execute, ff_dx12_fence_next_value(&fence));
                }
            }
            for (auto& command : commands)
            {
                Assert::IsNotNull(command.cache->wait_before_execute.overflow);
                Assert::AreEqual<size_t>(_countof(independent), command.cache->wait_before_execute.count);
            }

            ff_dx12_queue_destroy(&queue);
            Assert::IsNull(queue.caches_in_use);
            Assert::IsNull(queue.caches);
            for (size_t i = 0; i < _countof(commands); i++)
            {
                Assert::IsFalse(ff_dx12_commands_valid(&commands[i]));
                ff_dx12_commands_destroy(&commands[i]);
                Assert::IsTrue(ff_dx12_fence_value_complete(values[i]));
            }
            for (auto& fence : independent)
            {
                Assert::IsFalse(ff_dx12_fence_value_complete(ff_dx12_fence_next_value(&fence)));
                ff_dx12_fence_destroy(&fence);
            }
        }

        TEST_METHOD(queue_destroy_detaches_spilled_reserved_dependencies)
        {
            Assert::IsTrue(ff_dx12_init(nullptr));

            const size_t queue_count = FF_DX12_FENCE_VALUES_INLINE_MAX + 2;
            D3D12_RESOURCE_DESC desc = buffer_desc();
            ff_dx12_resource resource{};
            Assert::IsTrue(ff_dx12_resource_init_committed(&resource, FF_SVL("spilled dependencies"),
                &desc, nullptr));

            ff_dx12_queue queues[queue_count]{};
            ff_dx12_commands commands[queue_count]{};
            for (size_t i = 0; i < queue_count; i++)
            {
                Assert::IsTrue(ff_dx12_queue_init(&queues[i], FF_SVL("dependency queue"),
                    D3D12_COMMAND_LIST_TYPE_DIRECT));
                Assert::IsTrue(ff_dx12_queue_new_commands(&queues[i], &commands[i]));
                ff_dx12_commands_resource_state(&commands[i], &resource,
                    D3D12_RESOURCE_STATE_COPY_SOURCE, 0, 0, 0, 0);
            }

            Assert::AreEqual(queue_count, resource.global_reads.count);
            Assert::IsNotNull(resource.global_reads.overflow);

            ff_dx12_commands writer{};
            Assert::IsTrue(ff_dx12_queue_new_commands(ff_dx12_direct_queue(), &writer));
            ff_dx12_commands_resource_state(&writer, &resource, D3D12_RESOURCE_STATE_COPY_DEST,
                0, 0, 0, 0);
            Assert::AreEqual(queue_count, writer.cache->wait_before_execute.count);
            Assert::IsNotNull(writer.cache->wait_before_execute.overflow);

            ff_dx12_fence* removed_fence = ff_dx12_commands_next_fence_value(&commands[0]).fence;
            ff_dx12_queue_destroy(&queues[0]);
            ff_dx12_commands_destroy(&commands[0]);
            ff_dx12_commands_destroy(&commands[0]);

            Assert::AreEqual(queue_count - 1, writer.cache->wait_before_execute.count);
            const ff_dx12_fence_value* remaining =
                ff_dx12_fence_values_data(&writer.cache->wait_before_execute);
            for (size_t i = 0; i < writer.cache->wait_before_execute.count; i++)
            {
                Assert::IsFalse(remaining[i].fence == removed_fence);
            }

            for (size_t i = 1; i < queue_count; i++)
            {
                ff_dx12_queue_destroy(&queues[i]);
                ff_dx12_commands_destroy(&commands[i]);
            }
            Assert::AreEqual((size_t)0, writer.cache->wait_before_execute.count);

            ff_dx12_fence_value value = ff_dx12_queue_execute(ff_dx12_direct_queue(), &writer);
            ff_dx12_fence_value_wait(value, nullptr);
            ff_dx12_resource_destroy(&resource);
            ff_dx12_wait_for_idle();
            internal_ff_dx12_flush_keep_alive();
        }

        TEST_METHOD(queue_destroy_detaches_all_retained_fence_consumers)
        {
            Assert::IsTrue(ff_dx12_init(nullptr));

            const size_t size = 256;
            D3D12_RESOURCE_DESC desc = buffer_desc(size);
            ff_dx12_resource resource{};
            ff_dx12_resource held_resource{};
            Assert::IsTrue(ff_dx12_resource_init_committed(&resource, FF_SVL("queue lifetime buffer"),
                &desc, nullptr));
            Assert::IsTrue(ff_dx12_resource_init_committed(&held_resource, FF_SVL("keep alive buffer"),
                &desc, nullptr));

            ff_dx12_mem_allocator upload_allocator{};
            ff_dx12_mem_allocator readback_allocator{};
            ff_dx12_mem_allocator ring_allocator{};
            ff_dx12_mem_allocator_init(&upload_allocator, 4096, 0, ff_dx12_heap_usage_upload, false);
            ff_dx12_mem_allocator_init(&readback_allocator, 4096, 0, ff_dx12_heap_usage_readback, false);
            ff_dx12_mem_allocator_init(&ring_allocator, 4096, 0, ff_dx12_heap_usage_upload, true);

            ff_dx12_mem_range upload = ff_dx12_mem_allocator_alloc_bytes(&upload_allocator, size, 16);
            ff_dx12_mem_range readback = ff_dx12_mem_allocator_alloc_bytes(&readback_allocator, size, 16);
            Assert::IsTrue(ff_dx12_mem_range_valid(&upload));
            Assert::IsTrue(ff_dx12_mem_range_valid(&readback));

            uint8_t* upload_data = (uint8_t*)ff_dx12_mem_range_cpu_data(&upload);
            Assert::IsNotNull(upload_data);
            for (size_t i = 0; i < size; i++)
            {
                upload_data[i] = (uint8_t)(i * 13 + 5);
            }

            ff_dx12_queue queue{};
            Assert::IsTrue(ff_dx12_queue_init(&queue, FF_SVL("short lived queue"),
                D3D12_COMMAND_LIST_TYPE_DIRECT));
            ff_dx12_commands commands{};
            Assert::IsTrue(ff_dx12_queue_new_commands(&queue, &commands));
            const ff_dx12_fence_value queue_value = ff_dx12_commands_next_fence_value(&commands);
            ff_dx12_mem_range ring_range = ff_dx12_mem_allocator_ring_alloc_buffer(&ring_allocator, 128,
                queue_value);
            ff_dx12_descriptor_range descriptor_range = ff_dx12_gpu_descriptor_allocator_alloc(
                ff_dx12_gpu_view_descriptors(), 1, queue_value);
            Assert::IsTrue(ff_dx12_mem_range_valid(&ring_range));
            Assert::IsTrue(ff_dx12_descriptor_range_valid(&descriptor_range));

            ff_dx12_commands_update_buffer(&commands, &resource, 0, &upload);
            held_resource.resource->AddRef();
            ff_dx12_fence_values keep_alive_values{};
            ff_dx12_fence_values_init(&keep_alive_values, nullptr);
            ff_dx12_fence_values_add(&keep_alive_values, queue_value);
            internal_ff_dx12_keep_alive_resource(held_resource.resource, nullptr, &keep_alive_values);

            ff_dx12_fence_value_wait(ff_dx12_queue_execute(&queue, &commands), nullptr);
            ff_dx12_fence* retired_fence = queue_value.fence;
            Assert::IsTrue(resource.global_write.fence == retired_fence);
            Assert::AreEqual((size_t)1, resource.residency_data.keep_resident.count);

            ff_dx12_commands survivor{};
            Assert::IsTrue(ff_dx12_queue_new_commands(ff_dx12_direct_queue(), &survivor));
            ff_dx12_commands_resource_state(&survivor, &resource, D3D12_RESOURCE_STATE_COPY_SOURCE,
                0, 0, 0, 0);
            bool survivor_waits_for_queue = false;
            const ff_dx12_fence_value* survivor_values =
                ff_dx12_fence_values_data(&survivor.cache->wait_before_execute);
            for (size_t i = 0; i < survivor.cache->wait_before_execute.count; i++)
            {
                survivor_waits_for_queue = survivor_waits_for_queue || survivor_values[i].fence == retired_fence;
            }
            Assert::IsTrue(survivor_waits_for_queue);

            ff_dx12_queue_destroy(&queue);

            Assert::IsNull(resource.global_write.fence);
            Assert::AreEqual((size_t)0, resource.residency_data.keep_resident.count);
            Assert::AreEqual((size_t)0, survivor.cache->wait_before_execute.count);
            Assert::IsNull(ring_range.owner->u.ring.ranges_a[
                ring_range.owner->u.ring.ranges_head].fence_value.fence);
            Assert::IsNull(descriptor_range.owner->u.ring.ranges[
                descriptor_range.owner->u.ring.ranges_head].fence_value.fence);
            Assert::AreEqual(2ul, held_resource.resource->AddRef());
            held_resource.resource->Release();

            ff_dx12_commands_readback_buffer(&survivor, &readback, &resource, 0);
            ff_dx12_fence_value readback_value = ff_dx12_queue_execute(ff_dx12_direct_queue(), &survivor);
            ff_dx12_fence_value_wait(readback_value, nullptr);
            const uint8_t* readback_data = (const uint8_t*)ff_dx12_mem_range_cpu_data(&readback);
            Assert::IsNotNull(readback_data);
            for (size_t i = 0; i < size; i++)
            {
                Assert::AreEqual((int)(uint8_t)(i * 13 + 5), (int)readback_data[i]);
            }

            ff_dx12_mem_range_free(&ring_range);
            ff_dx12_descriptor_range_free(&descriptor_range);
            ff_dx12_mem_range_free(&readback);
            ff_dx12_mem_range_free(&upload);
            ff_dx12_resource_destroy(&resource);
            ff_dx12_resource_destroy(&held_resource);
            ff_dx12_wait_for_idle();
            internal_ff_dx12_flush_keep_alive();
            ff_dx12_mem_allocator_destroy(&ring_allocator);
            ff_dx12_mem_allocator_destroy(&readback_allocator);
            ff_dx12_mem_allocator_destroy(&upload_allocator);
        }

        TEST_METHOD(copy_queue_records_and_executes)
        {
            Assert::IsTrue(ff_dx12_init(nullptr));

            D3D12_RESOURCE_DESC desc = buffer_desc();
            ff_dx12_resource source{};
            ff_dx12_resource dest{};
            Assert::IsTrue(ff_dx12_resource_init_committed(&source, FF_SVL("copy source"), &desc, nullptr));
            Assert::IsTrue(ff_dx12_resource_init_committed(&dest, FF_SVL("copy dest"), &desc, nullptr));

            ff_dx12_commands commands{};
            Assert::IsTrue(ff_dx12_queue_new_commands(ff_dx12_copy_queue(), &commands));
            ff_dx12_commands_copy_resource(&commands, &dest, &source);

            ff_dx12_fence_value value = ff_dx12_queue_execute(ff_dx12_copy_queue(), &commands);
            ff_dx12_fence_value_wait(value, nullptr);

            ff_dx12_resource_destroy(&dest);
            ff_dx12_resource_destroy(&source);
            ff_dx12_wait_for_idle();
            internal_ff_dx12_flush_keep_alive();
        }
    };

    TEST_CLASS(dx12_residency_set_tests)
    {
    public:
        TEST_METHOD(add_deduplicates_and_grows_past_initial_capacity)
        {
            ff_arena arena{};
            ff_arena_init_heap_local(&arena, 4096);

            ff_dx12_residency_set set{};

            // Fake, never-dereferenced pointers: the set only ever compares and hashes them.
            const size_t count = 5000;
            for (size_t i = 0; i < count; i++)
            {
                ff_dx12_residency_data* fake = (ff_dx12_residency_data*)((uintptr_t)(i + 1) << 4);
                Assert::IsTrue(internal_ff_dx12_residency_set_add(&arena, &set, fake));
                Assert::IsTrue(internal_ff_dx12_residency_set_add(&arena, &set, fake));
            }

            Assert::AreEqual(count, set.count);
            Assert::IsTrue(set.capacity >= count * 2);

            internal_ff_dx12_residency_set_clear(&set);
            Assert::AreEqual((size_t)0, set.count);

            // Capacity survives a clear so repeated frames stop reallocating.
            Assert::IsTrue(set.capacity >= count * 2);

            ff_arena_destroy(&arena);
        }

        TEST_METHOD(add_rejects_bad_arguments)
        {
            ff_arena arena{};
            ff_arena_init_heap_local(&arena, 4096);

            ff_dx12_residency_set set{};
            ff_dx12_residency_data* fake = (ff_dx12_residency_data*)0x10;

            Assert::IsFalse(internal_ff_dx12_residency_set_add(nullptr, &set, fake));
            Assert::IsFalse(internal_ff_dx12_residency_set_add(&arena, nullptr, fake));
            Assert::IsFalse(internal_ff_dx12_residency_set_add(&arena, &set, nullptr));
            Assert::AreEqual((size_t)0, set.count);

            internal_ff_dx12_residency_set_clear(nullptr);
            ff_arena_destroy(&arena);
        }
    };
}
