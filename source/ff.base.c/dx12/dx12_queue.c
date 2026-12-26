#include "pch.h"
#include "base/assert.h"
#include "base/assert_check.h"
#include "base/string.h"
#include "dx12/dx12_commands.h"
#include "dx12/dx12_descriptor_allocator.h"
#include "dx12/dx12_globals.h"
#include "dx12/dx12_internal.h"
#include "dx12/dx12_queue.h"
#include "dx12/dx12_residency.h"


static uint64_t s_residency_gather_generation;
static uint64_t s_queue_generation;
static size_t s_command_cache_reset_failure_stage;

void internal_ff_dx12_residency_set_clear(ff_dx12_residency_set* set)
{
    FF_CHECK_RET(set);

    if (set->slots)
    {
        memset(set->slots, 0, sizeof(ff_dx12_residency_data*) * set->capacity);
    }

    set->count = 0;
}

static size_t residency_set_slot(ff_dx12_residency_data** slots, size_t capacity, ff_dx12_residency_data* data)
{
    size_t index = (((size_t)(uintptr_t)data) >> 4) & (capacity - 1);

    while (slots[index] && slots[index] != data)
    {
        index = (index + 1) & (capacity - 1);
    }

    return index;
}

// Keeps the table at most half full so the linear probe above stays short and always terminates.
static void residency_set_grow(ff_arena* arena, ff_dx12_residency_set* set)
{
    const size_t old_capacity = set->capacity;
    const size_t new_capacity = old_capacity ? old_capacity * 2 : FF_DX12_RESIDENCY_SET_MIN;

    ff_dx12_residency_data** new_slots = ff_arena_alloc_type(arena, ff_dx12_residency_data*, new_capacity);
    memset(new_slots, 0, sizeof(ff_dx12_residency_data*) * new_capacity);

    for (size_t i = 0; i < old_capacity; i++)
    {
        if (set->slots[i])
        {
            new_slots[residency_set_slot(new_slots, new_capacity, set->slots[i])] = set->slots[i];
        }
    }

    set->slots = new_slots;
    set->capacity = new_capacity;
}

bool internal_ff_dx12_residency_set_add(ff_arena* arena, ff_dx12_residency_set* set, ff_dx12_residency_data* data)
{
    FF_CHECK_RET_VAL(arena && set && data, false);

    if ((set->count + 1) * 2 > set->capacity)
    {
        residency_set_grow(arena, set);
    }

    const size_t index = residency_set_slot(set->slots, set->capacity, data);

    if (!set->slots[index])
    {
        set->slots[index] = data;
        set->count++;
    }

    return true;
}

void internal_ff_dx12_residency_set_remove(ff_dx12_residency_set* set, ff_dx12_residency_data* data)
{
    FF_CHECK_RET(set && data && set->slots && set->count);

    const size_t index = residency_set_slot(set->slots, set->capacity, data);
    FF_CHECK_RET(set->slots[index] == data);

    set->slots[index] = NULL;
    set->count--;

    // Clearing a slot breaks the linear probe chain behind it, so reinsert the rest of the run.
    for (size_t i = (index + 1) & (set->capacity - 1); set->slots[i]; i = (i + 1) & (set->capacity - 1))
    {
        ff_dx12_residency_data* moved = set->slots[i];
        set->slots[i] = NULL;
        set->slots[residency_set_slot(set->slots, set->capacity, moved)] = moved;
    }
}

void internal_ff_dx12_queue_forget_residency_data(ff_dx12_queue* queue, ff_dx12_residency_data* data)
{
    FF_CHECK_RET(queue && data);

    for (ff_dx12_command_cache* cache = queue->caches_in_use; cache; cache = cache->next)
    {
        internal_ff_dx12_residency_set_remove(&cache->residency_set, data);
    }

    for (ff_dx12_command_cache* cache = queue->caches; cache; cache = cache->next)
    {
        internal_ff_dx12_residency_set_remove(&cache->residency_set, data);
    }
}

void internal_ff_dx12_queue_forget_resource(ff_dx12_queue* queue, ff_dx12_resource* resource)
{
    FF_CHECK_RET(queue && resource);

    for (ff_dx12_command_cache* cache = queue->caches_in_use; cache; cache = cache->next)
    {
        ff_dx12_resource_tracker_forget(&cache->resource_tracker, resource);
    }
}

void internal_ff_dx12_queue_forget_fence(ff_dx12_queue* queue, ff_dx12_fence* fence)
{
    FF_CHECK_RET(queue && fence);

    ff_dx12_command_cache* lists[] = { queue->caches_in_use, queue->caches };
    for (size_t i = 0; i < _countof(lists); i++)
    {
        for (ff_dx12_command_cache* cache = lists[i]; cache; cache = cache->next)
        {
            internal_ff_dx12_fence_values_remove(&cache->wait_before_execute, fence);
        }
    }

    ff_dx12_queue_allocator_list* allocator_lists[] = { &queue->allocators, &queue->allocators_before };
    for (size_t i = 0; i < _countof(allocator_lists); i++)
    {
        for (ff_dx12_queue_allocator_node* node = allocator_lists[i]->head; node; node = node->next)
        {
            if (node->fence_value.fence == fence)
            {
                node->fence_value = (ff_dx12_fence_value){ 0 };
            }
        }
    }

    for (ff_dx12_queue_allocator_node* node = queue->allocator_nodes_free; node; node = node->next)
    {
        if (node->fence_value.fence == fence)
        {
            node->fence_value = (ff_dx12_fence_value){ 0 };
        }
    }
}

static void residency_set_clear_gather_generations(const ff_dx12_residency_set* set)
{
    for (size_t i = 0; i < set->capacity; i++)
    {
        if (set->slots[i])
        {
            set->slots[i]->gather_generation = 0;
        }
    }
}

static size_t residency_set_gather(ff_dx12_residency_set* set, ff_dx12_residency_data** out,
    size_t out_max, size_t out_count, uint64_t generation)
{
    for (size_t i = 0; i < set->capacity; i++)
    {
        ff_dx12_residency_data* data = set->slots[i];
        if (data)
        {
            if (out_count < out_max && data->gather_generation != generation)
            {
                data->gather_generation = generation;
                out[out_count++] = data;
            }

            set->slots[i] = NULL;
        }
    }

    set->count = 0;
    return out_count;
}

static void allocator_list_push(ff_dx12_queue* queue, ff_dx12_queue_allocator_list* list,
    ID3D12CommandAllocator* allocator, ff_dx12_fence_value fence_value)
{
    ff_dx12_queue_allocator_node* node = queue->allocator_nodes_free;
    if (node)
    {
        queue->allocator_nodes_free = node->next;
    }
    else
    {
        node = ff_arena_alloc_type(&queue->arena, ff_dx12_queue_allocator_node, 1);
    }

    node->next = NULL;
    node->allocator = allocator;
    node->fence_value = fence_value;

    if (list->tail)
    {
        list->tail->next = node;
    }
    else
    {
        list->head = node;
    }

    list->tail = node;
}

// Pops the oldest allocator only when the GPU has finished with it. The list is in FIFO order,
// so if the front isn't complete then nothing behind it is either.
static bool allocator_list_front_complete(ff_dx12_queue_allocator_list* list)
{
    return list->head && ff_dx12_fence_value_complete(list->head->fence_value);
}

static ID3D12CommandAllocator* allocator_list_pop_complete(ff_dx12_queue* queue, ff_dx12_queue_allocator_list* list)
{
    ff_dx12_queue_allocator_node* node = list->head;
    FF_CHECK_RET_VAL(node && ff_dx12_fence_value_complete(node->fence_value), NULL);

    list->head = node->next;
    if (!list->head)
    {
        list->tail = NULL;
    }

    ID3D12CommandAllocator* allocator = node->allocator;
    node->allocator = NULL;
    node->fence_value = (ff_dx12_fence_value){ 0 };
    node->next = queue->allocator_nodes_free;
    queue->allocator_nodes_free = node;

    return allocator;
}

static void allocator_list_release_all(ff_dx12_queue* queue, ff_dx12_queue_allocator_list* list)
{
    for (ff_dx12_queue_allocator_node* node = list->head; node; )
    {
        ff_dx12_queue_allocator_node* next = node->next;

        if (node->allocator)
        {
            ID3D12CommandAllocator_Release(node->allocator);
            node->allocator = NULL;
        }

        node->fence_value = (ff_dx12_fence_value){ 0 };
        node->next = queue->allocator_nodes_free;
        queue->allocator_nodes_free = node;
        node = next;
    }

    list->head = NULL;
    list->tail = NULL;
}

static void ensure_allocator_nodes(ff_dx12_queue* queue, size_t count)
{
    size_t free_count = 0;
    for (ff_dx12_queue_allocator_node* node = queue->allocator_nodes_free; node; node = node->next)
    {
        free_count++;
    }

    while (free_count < count)
    {
        ff_dx12_queue_allocator_node* node = ff_arena_alloc_type(&queue->arena, ff_dx12_queue_allocator_node, 1);
        node->next = queue->allocator_nodes_free;
        node->allocator = NULL;
        node->fence_value = (ff_dx12_fence_value){ 0 };
        queue->allocator_nodes_free = node;
        free_count++;
    }
}

static ID3D12CommandAllocator* new_allocator(ff_dx12_queue* queue, ff_dx12_queue_allocator_list* list, ff_wstring_view suffix)
{
    ID3D12CommandAllocator* allocator = allocator_list_pop_complete(queue, list);

    if (allocator)
    {
        FF_VERIFY_HR(ID3D12CommandAllocator_Reset(allocator));
        return allocator;
    }

    FF_ASSERT_HR_RET_VAL(ID3D12Device6_CreateCommandAllocator(ff_dx12_device(), queue->type,
        &IID_ID3D12CommandAllocator, (void**)&allocator), NULL);

    wchar_t name[128];
    _snwprintf_s(name, _countof(name), _TRUNCATE, L"%s %s %d", queue->name, suffix.data, queue->allocator_counter++);
    ID3D12CommandAllocator_SetName(allocator, name);

    return allocator;
}

static void command_cache_destroy(ff_dx12_command_cache* cache)
{
    FF_CHECK_RET(cache);

    if (cache->list)
    {
        ID3D12GraphicsCommandList1_Release(cache->list);
        cache->list = NULL;
    }

    if (cache->list_before)
    {
        ID3D12GraphicsCommandList_Release(cache->list_before);
        cache->list_before = NULL;
    }

    if (cache->allocator)
    {
        ID3D12CommandAllocator_Release(cache->allocator);
        cache->allocator = NULL;
    }

    if (cache->allocator_before)
    {
        ID3D12CommandAllocator_Release(cache->allocator_before);
        cache->allocator_before = NULL;
    }

    ff_dx12_resource_tracker_destroy(&cache->resource_tracker);
    internal_ff_dx12_command_fence_free(cache->fence);
    cache->fence = NULL;
    internal_ff_dx12_residency_set_clear(&cache->residency_set);
}

static bool queue_create_device_objects(ff_dx12_queue* queue)
{
    ff_arena_declare_stack(name_arena, 256);
    ff_string_view queue_name = ff_wide_to_utf8(ff_wz_view(queue->name), &name_arena, true);
    char idle_name_buffer[256];
    const bool fence_ok = _snprintf_s(idle_name_buffer, _countof(idle_name_buffer), _TRUNCATE, "%.*s idle fence", FF_SV_FORMAT(queue_name)) >= 0 &&
        ff_dx12_fence_init(&queue->idle_fence, ff_sz_view(idle_name_buffer), 0);
    ff_arena_destroy(&name_arena);

    if (!fence_ok)
    {
        return false;
    }

    const D3D12_COMMAND_QUEUE_DESC desc = { .Type = queue->type };
    if (FAILED(ID3D12Device6_CreateCommandQueue(ff_dx12_device(), &desc,
        &IID_ID3D12CommandQueue, (void**)&queue->command_queue)))
    {
        ff_dx12_fence_destroy(&queue->idle_fence);
        FF_DEBUG_FAIL_MSG_RET_VAL("failed to create command queue", false);
    }

    ID3D12CommandQueue_SetName(queue->command_queue, queue->name);
    ff_dx12_fence_set_owner_queue(&queue->idle_fence, queue->command_queue);
    return true;
}

static bool command_cache_reset_failure_injected(size_t stage)
{
    if (s_command_cache_reset_failure_stage == stage)
    {
        s_command_cache_reset_failure_stage = 0;
        return true;
    }

    return false;
}

void internal_ff_dx12_simulate_command_cache_reset_failure(size_t stage)
{
    FF_DX12_ASSERT_OWNER();
    FF_ASSERT_RET(stage >= 1 && stage <= 4);
    s_command_cache_reset_failure_stage = stage;
}

static bool command_cache_try_reset_lists(ff_dx12_queue* queue, ff_dx12_command_cache* cache)
{
    FF_CHECK_RET_VAL(cache && cache->needs_reset, false);
    FF_CHECK_RET_VAL((cache->allocator || allocator_list_front_complete(&queue->allocators)) &&
        (cache->allocator_before || allocator_list_front_complete(&queue->allocators_before)), false);

    if (!cache->allocator)
    {
        cache->allocator = allocator_list_pop_complete(queue, &queue->allocators);
    }
    if (!cache->allocator_before)
    {
        cache->allocator_before = allocator_list_pop_complete(queue, &queue->allocators_before);
    }
    FF_ASSERT_RET_VAL(cache->allocator && cache->allocator_before, false);

    if (command_cache_reset_failure_injected(1))
    {
        return false;
    }
    FF_ASSERT_HR_RET_VAL(ID3D12CommandAllocator_Reset(cache->allocator), false);

    if (command_cache_reset_failure_injected(2))
    {
        return false;
    }
    FF_ASSERT_HR_RET_VAL(ID3D12CommandAllocator_Reset(cache->allocator_before), false);

    if (command_cache_reset_failure_injected(3))
    {
        return false;
    }
    FF_ASSERT_HR_RET_VAL(ID3D12GraphicsCommandList1_Reset(cache->list, cache->allocator, NULL), false);

    if (command_cache_reset_failure_injected(4))
    {
        FF_ASSERT_HR_RET_VAL(ID3D12GraphicsCommandList1_Close(cache->list), false);
        return false;
    }

    HRESULT reset_before_hr = ID3D12GraphicsCommandList_Reset(cache->list_before,
        cache->allocator_before, NULL);
    if (FAILED(reset_before_hr))
    {
        FF_ASSERT_HR_RET_VAL(ID3D12GraphicsCommandList1_Close(cache->list), false);
        FF_ASSERT_HR_RET_VAL(reset_before_hr, false);
    }

    cache->needs_reset = false;
    return true;
}

// Takes a recycled cache whose lists are already reset, or builds a new one.
static ff_dx12_command_cache* command_cache_acquire(ff_dx12_queue* queue)
{
    for (ff_dx12_command_cache** it = &queue->caches; *it; it = &(*it)->next)
    {
        ff_dx12_command_cache* cache = *it;
        if (cache->needs_reset && !command_cache_try_reset_lists(queue, cache))
        {
            continue;
        }

        *it = cache->next;
        cache->next = NULL;
        return cache;
    }

    ff_dx12_command_cache* cache = ff_arena_alloc_type(&queue->arena, ff_dx12_command_cache, 1);
    *cache = (ff_dx12_command_cache){ 0 };
    ff_dx12_resource_tracker_init(&cache->resource_tracker);
    ff_dx12_fence_values_init(&cache->wait_before_execute, &cache->resource_tracker.arena);

    ff_arena_declare_stack(name_arena, 256);
    ff_string_view queue_name = ff_wide_to_utf8(ff_wz_view(queue->name), &name_arena, true);
    char fence_name[256];
    bool fence_ok = false;
    if (_snprintf_s(fence_name, _countof(fence_name), _TRUNCATE, "%.*s fence", FF_SV_FORMAT(queue_name)) >= 0)
    {
        cache->fence = internal_ff_dx12_command_fence_alloc();
        fence_ok = ff_dx12_fence_init(cache->fence, ff_sz_view(fence_name), 0);
    }
    ff_arena_destroy(&name_arena);

    if (!fence_ok)
    {
        command_cache_destroy(cache);
        return NULL;
    }

    ff_dx12_fence_set_owner_queue(cache->fence, queue->command_queue);

    cache->allocator = new_allocator(queue, &queue->allocators, FF_WSVL(L"allocator"));
    cache->allocator_before = new_allocator(queue, &queue->allocators_before, FF_WSVL(L"allocator before"));

    if (!cache->allocator || !cache->allocator_before ||
        FAILED(ID3D12Device6_CreateCommandList(ff_dx12_device(), 0, queue->type, cache->allocator, NULL,
            &IID_ID3D12GraphicsCommandList1, (void**)&cache->list)) ||
        FAILED(ID3D12Device6_CreateCommandList(ff_dx12_device(), 0, queue->type, cache->allocator_before, NULL,
            &IID_ID3D12GraphicsCommandList, (void**)&cache->list_before)))
    {
        command_cache_destroy(cache);
        FF_DEBUG_FAIL_RET_VAL(NULL);
    }

    wchar_t name[128];
    const int counter = queue->list_counter++;
    _snwprintf_s(name, _countof(name), _TRUNCATE, L"%s commands %d", queue->name, counter);
    ID3D12GraphicsCommandList1_SetName(cache->list, name);
    _snwprintf_s(name, _countof(name), _TRUNCATE, L"%s commands before %d", queue->name, counter);
    ID3D12GraphicsCommandList_SetName(cache->list_before, name);

    return cache;
}

bool ff_dx12_queue_init(ff_dx12_queue* queue, ff_string_view name, D3D12_COMMAND_LIST_TYPE type)
{
    FF_ASSERT_RET_VAL(queue, false);

    *queue = (ff_dx12_queue){ 0 };
    ff_arena_init_heap_global(&queue->arena, 4096);
    queue->type = type;
    queue->generation = ++s_queue_generation;
    if (!queue->generation)
    {
        queue->generation = ++s_queue_generation;
    }

    ff_arena_declare_stack(name_arena, 256);
    ff_wstring_view wide_name = ff_utf8_to_wide(name, &name_arena, true);
    internal_ff_dx12_copy_name(queue->name, _countof(queue->name), wide_name.data);
    ff_arena_destroy(&name_arena);

    if (!queue_create_device_objects(queue))
    {
        ff_dx12_queue_destroy(queue);
        return false;
    }

    internal_ff_dx12_add_device_child(&queue->device_child, queue, ff_dx12_device_child_type_queue);
    return true;
}

static void queue_release_device_objects(ff_dx12_queue* queue, bool preserve_arena)
{
    if (queue->command_queue && ff_dx12_device_valid())
    {
        ff_dx12_queue_wait_for_idle(queue);
    }

    while (queue->caches)
    {
        ff_dx12_command_cache* cache = queue->caches;
        queue->caches = cache->next;
        cache->next = NULL;
        internal_ff_dx12_forget_fence(cache->fence);
        command_cache_destroy(cache);
    }

    // Caches only leave this list on a successful execute, so anything still on it belongs to
    // commands that were abandoned without being executed. Their lists, allocators, fences, and
    // trackers all hold references on the device, which would otherwise keep it alive forever.
    while (queue->caches_in_use)
    {
        ff_dx12_command_cache* cache = queue->caches_in_use;
        queue->caches_in_use = cache->next;
        cache->next = NULL;
        internal_ff_dx12_forget_fence(cache->fence);
        command_cache_destroy(cache);
    }

    allocator_list_release_all(queue, &queue->allocators);
    allocator_list_release_all(queue, &queue->allocators_before);
    queue->allocator_nodes_free = NULL;

    ff_dx12_fence_destroy(&queue->idle_fence);

    if (queue->command_queue)
    {
        ID3D12CommandQueue_Release(queue->command_queue);
        queue->command_queue = NULL;
    }

    queue->list_counter = 0;
    queue->allocator_counter = 0;

    if (preserve_arena)
    {
        ff_arena_reset(&queue->arena);
    }
    else
    {
        ff_arena_destroy(&queue->arena);
    }
}

static void queue_advance_generation(ff_dx12_queue* queue)
{
    queue->generation = ++s_queue_generation;
    if (!queue->generation)
    {
        queue->generation = ++s_queue_generation;
    }
}

void ff_dx12_queue_destroy(ff_dx12_queue* queue)
{
    FF_CHECK_RET(queue);
    queue_advance_generation(queue);
    queue_release_device_objects(queue, false);
    internal_ff_dx12_remove_device_child(&queue->device_child);
}

void internal_ff_dx12_queue_before_reset(ff_dx12_queue* queue)
{
    FF_DX12_ASSERT_OWNER();
    FF_CHECK_RET(queue);
    queue_advance_generation(queue);
    queue_release_device_objects(queue, true);
}

bool internal_ff_dx12_queue_reset(ff_dx12_queue* queue)
{
    FF_DX12_ASSERT_OWNER();
    FF_ASSERT_RET_VAL(queue && queue->device_child.registered, false);
    return ff_dx12_queue_valid(queue) || queue_create_device_objects(queue);
}

bool ff_dx12_queue_valid(const ff_dx12_queue* queue)
{
    return queue && queue->command_queue;
}

ID3D12CommandQueue* ff_dx12_queue_command_queue(ff_dx12_queue* queue)
{
    return queue ? queue->command_queue : NULL;
}

D3D12_COMMAND_LIST_TYPE ff_dx12_queue_type(const ff_dx12_queue* queue)
{
    return queue ? queue->type : D3D12_COMMAND_LIST_TYPE_DIRECT;
}

void ff_dx12_queue_wait_for_idle(ff_dx12_queue* queue)
{
    FF_CHECK_RET(ff_dx12_queue_valid(queue));

    ff_dx12_fence_value value = ff_dx12_fence_signal(&queue->idle_fence, queue->command_queue);
    ff_dx12_fence_value_wait(value, NULL);
}

bool ff_dx12_queue_new_commands(ff_dx12_queue* queue, ff_dx12_commands* commands)
{
    FF_ASSERT_RET_VAL(ff_dx12_queue_valid(queue) && commands, false);

    ff_dx12_command_cache* cache = command_cache_acquire(queue);
    FF_ASSERT_RET_VAL(cache, false);

    // Shader-visible descriptors only resolve against the currently bound heaps, and Reset drops
    // the binding, so it has to be re-established for every commands object. Copy lists can't
    // bind descriptor heaps at all.
    if (queue->type != D3D12_COMMAND_LIST_TYPE_COPY)
    {
        ff_dx12_gpu_descriptor_allocator* view_allocator = ff_dx12_gpu_view_descriptors();
        ff_dx12_gpu_descriptor_allocator* sampler_allocator = ff_dx12_gpu_sampler_descriptors();

        if (view_allocator && sampler_allocator)
        {
            ID3D12DescriptorHeap* heaps[2] =
            {
                ff_dx12_gpu_descriptor_allocator_heap(view_allocator),
                ff_dx12_gpu_descriptor_allocator_heap(sampler_allocator),
            };

            if (heaps[0] && heaps[1])
            {
                ID3D12GraphicsCommandList1_SetDescriptorHeaps(cache->list, 2, heaps);
            }
        }
    }

    *commands = (ff_dx12_commands){ 0 };
    commands->queue = queue;
    commands->cache = cache;
    commands->type = queue->type;
    commands->generation = queue->generation;

    cache->next = queue->caches_in_use;
    queue->caches_in_use = cache;

    return true;
}

ff_dx12_fence_value ff_dx12_queue_execute(ff_dx12_queue* queue, ff_dx12_commands* commands)
{
    FF_ASSERT_RET_VAL(queue && commands && ff_dx12_commands_valid(commands) && commands->queue == queue,
        ((ff_dx12_fence_value) { 0 }));

    ff_dx12_fence_value fence_value = ff_dx12_commands_next_fence_value(commands);
    ff_dx12_queue_execute_many(queue, &commands, 1);

    return fence_value;
}

void ff_dx12_queue_execute_many(ff_dx12_queue* queue, ff_dx12_commands** commands, size_t count)
{
    FF_CHECK_RET(ff_dx12_queue_valid(queue) && commands);
    FF_CHECK_RET(count);

    uint8_t temp_buffer[4096];
    ff_arena temp;
    ff_arena_init_external(&temp, temp_buffer, sizeof(temp_buffer), 4096);

    ff_dx12_commands** valid = ff_arena_alloc_type(&temp, ff_dx12_commands*, count);
    size_t valid_count = 0;

    for (size_t i = 0; i < count; i++)
    {
        if (commands[i] && ff_dx12_commands_valid(commands[i]) && commands[i]->queue == queue)
        {
            valid[valid_count++] = commands[i];
        }
    }

    if (!valid_count)
    {
        ff_arena_destroy(&temp);
        return;
    }

    uint64_t gather_generation = s_residency_gather_generation + 1;
    if (!gather_generation)
    {
        for (size_t i = 0; i < valid_count; i++)
        {
            residency_set_clear_gather_generations(&valid[i]->cache->residency_set);
        }

        gather_generation = 1;
    }
    s_residency_gather_generation = gather_generation;

    ff_dx12_fence_values wait_before_execute;
    ff_dx12_fence_values_init(&wait_before_execute, &temp);

    for (size_t i = 0; i < valid_count; i++)
    {
        ff_dx12_commands* prev = i ? valid[i - 1] : NULL;
        ff_dx12_commands* next = (i + 1 < valid_count) ? valid[i + 1] : NULL;
        internal_ff_dx12_commands_close_lists(valid[i], prev, next, &wait_before_execute);
    }

    size_t residency_max = 0;
    for (size_t i = 0; i < valid_count; i++)
    {
        residency_max += valid[i]->cache->residency_set.count;
    }

    ID3D12CommandList** dx12_lists = ff_arena_alloc_type(&temp, ID3D12CommandList*, valid_count * 2);
    ff_dx12_command_cache** caches = ff_arena_alloc_type(&temp, ff_dx12_command_cache*, valid_count);
    ff_dx12_residency_data** residency_set = residency_max ? ff_arena_alloc_type(&temp, ff_dx12_residency_data*, residency_max) : NULL;

    size_t dx12_list_count = 0;
    size_t residency_count = 0;
    size_t cache_count = 0;
    ff_dx12_fence_value next_fence_value = { 0 };

    // Each cache owns a distinct fence, so these are signaled directly rather than gathered into
    // an ff_dx12_fence_values: that set dedupes by fence and has a fixed capacity, and its
    // overflow path blocks on the oldest entry, which here has not been signaled yet.
    ff_dx12_fence_value* signal_values = ff_arena_alloc_type(&temp, ff_dx12_fence_value, valid_count);
    size_t signal_count = 0;

    for (size_t i = 0; i < valid_count; i++)
    {
        next_fence_value = ff_dx12_commands_next_fence_value(valid[i]);

        ff_dx12_command_cache* cache = internal_ff_dx12_commands_take_cache(valid[i]);
        FF_ASSERT(cache);
        if (!cache)
        {
            break;
        }

        // Recorded only once the cache is in hand. A value recorded for a list that never made it
        // into dx12_lists would retire a fence for work the GPU never saw.
        signal_values[signal_count++] = next_fence_value;

        for (ff_dx12_command_cache** it = &queue->caches_in_use; *it; it = &(*it)->next)
        {
            if (*it == cache)
            {
                *it = cache->next;
                cache->next = NULL;
                break;
            }
        }

        // list_before carries the barriers that must run ahead of the recorded work.
        dx12_lists[dx12_list_count++] = (ID3D12CommandList*)cache->list_before;
        dx12_lists[dx12_list_count++] = (ID3D12CommandList*)cache->list;

        residency_count = residency_set_gather(&cache->residency_set, residency_set, residency_max,
            residency_count, gather_generation);

        allocator_list_push(queue, &queue->allocators, cache->allocator, next_fence_value);
        allocator_list_push(queue, &queue->allocators_before, cache->allocator_before, next_fence_value);
        cache->allocator = NULL;
        cache->allocator_before = NULL;

        caches[cache_count++] = cache;
    }

    bool all_resident = ff_dx12_make_resident(residency_set, residency_count, next_fence_value, &wait_before_execute);
    ff_dx12_fence_values_wait(&wait_before_execute, queue->command_queue);

    const bool executed = all_resident && dx12_list_count;

    if (executed)
    {
        ID3D12CommandQueue_ExecuteCommandLists(queue->command_queue, (UINT)dx12_list_count, dx12_lists);
    }

    // Signaling through the queue orders the fence behind the work that was just submitted, which
    // is what makes a reached value mean "the GPU is done with these resources". When nothing was
    // submitted the GPU never saw the work at all, so the value is signaled straight from the CPU
    // instead: it is immediately and truthfully complete. Skipping the signal entirely would be
    // wrong in the other direction, stranding the allocators and ring ranges pushed above behind a
    // value that nothing would ever reach.
    for (size_t i = 0; i < signal_count; i++)
    {
        ff_dx12_fence_value_signal(signal_values[i], executed ? queue->command_queue : NULL);
    }
    for (size_t i = 0; i < cache_count; i++)
    {
        caches[i]->next = queue->caches;
        queue->caches = caches[i];
    }

    ff_arena_destroy(&temp);
}
