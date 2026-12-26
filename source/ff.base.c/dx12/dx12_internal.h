#pragma once

#define FF_DX12_SAMPLER_COUNT 2
#define FF_DX12_VERTEX_SLOT 0
#define FF_DX12_INSTANCE_SLOT 1
#define FF_DX12_VS_CONSTANTS_0_DWORD_COUNT 18

#include "dx12_device_child.h"
#include "dx12_draw_state.h"
#include "dx12_pacing.h"
#include "dx12_target_size.h"

#define FF_DX12_MAX_RENDER_COUNT 0x80000
#define FF_DX12_MAX_RENDER_DEPTH 1.0f
#define FF_DX12_RENDER_DEPTH_DELTA (FF_DX12_MAX_RENDER_DEPTH / (float)FF_DX12_MAX_RENDER_COUNT)

typedef struct ff_arena ff_arena;
typedef struct ff_dx12_buffer ff_dx12_buffer;
typedef struct ff_dx12_command_cache ff_dx12_command_cache;
typedef struct ff_dx12_commands ff_dx12_commands;
typedef struct ff_dx12_cpu_descriptor_allocator ff_dx12_cpu_descriptor_allocator;
typedef struct ff_dx12_depth ff_dx12_depth;
typedef struct ff_dx12_draw_device ff_dx12_draw_device;
typedef struct ff_dx12_draw_state ff_dx12_draw_state;
typedef struct ff_dx12_fence ff_dx12_fence;
typedef struct ff_dx12_fence_values ff_dx12_fence_values;
typedef struct ff_dx12_gpu_descriptor_allocator ff_dx12_gpu_descriptor_allocator;
typedef struct ff_dx12_heap ff_dx12_heap;
typedef struct ff_dx12_mem_allocator ff_dx12_mem_allocator;
typedef struct ff_dx12_mem_range ff_dx12_mem_range;
typedef struct ff_dx12_object_cache ff_dx12_object_cache;
typedef struct ff_dx12_palette_data ff_dx12_palette_data;
typedef struct ff_dx12_queue ff_dx12_queue;
typedef struct ff_dx12_resource ff_dx12_resource;
typedef struct ff_dx12_residency_data ff_dx12_residency_data;
typedef struct ff_dx12_residency_set ff_dx12_residency_set;
typedef struct ff_dx12_target_texture ff_dx12_target_texture;
typedef struct ff_dx12_target_window ff_dx12_target_window;
typedef struct ff_dx12_texture ff_dx12_texture;
typedef struct ff_dx12_texture_view ff_dx12_texture_view;

static inline void internal_ff_dx12_copy_name(wchar_t* destination, size_t capacity, const wchar_t* name)
{
    wcsncpy_s(destination, capacity, name, _TRUNCATE);
    const size_t count = wcslen(destination);
    if (count && destination[count - 1] >= 0xD800 && destination[count - 1] <= 0xDBFF)
    {
        destination[count - 1] = 0;
    }
}

bool internal_ff_dx12_fence_values_copy(ff_dx12_fence_values* destination, const ff_dx12_fence_values* source, ff_arena* arena);
void internal_ff_dx12_fence_values_remove(ff_dx12_fence_values* values, ff_dx12_fence* fence);
ff_dx12_fence* internal_ff_dx12_command_fence_alloc(void);
void internal_ff_dx12_command_fence_free(ff_dx12_fence* fence);
size_t internal_ff_dx12_command_fence_count(void);
void internal_ff_dx12_forget_fence(ff_dx12_fence* fence);
void internal_ff_dx12_forget_resource(ff_dx12_resource* resource);
size_t internal_ff_dx12_keep_alive_arena_buffer_count(void);
void internal_ff_dx12_simulate_video_memory_budget(uint64_t budget, uint64_t current_usage);
void internal_ff_dx12_simulate_factory_stale(void);
bool internal_ff_dx12_factory_current(void);
bool internal_ff_dx12_has_deferred(void);
bool internal_ff_dx12_flush_deferred(void);
size_t internal_ff_dx12_fix_sample_count(DXGI_FORMAT format, size_t sample_count);
void internal_ff_dx12_forget_residency_data(ff_dx12_residency_data* data);
void internal_ff_dx12_keep_alive_resource(ID3D12Resource* resource, const ff_dx12_mem_range* mem_range, const ff_dx12_fence_values* fence_values);
void internal_ff_dx12_flush_keep_alive(void);

void internal_ff_dx12_commands_close_lists(ff_dx12_commands* commands, ff_dx12_commands* prev_commands,
    ff_dx12_commands* next_commands, ff_dx12_fence_values* wait_before_execute);
ff_dx12_command_cache* internal_ff_dx12_commands_take_cache(ff_dx12_commands* commands);

void internal_ff_dx12_queue_forget_residency_data(ff_dx12_queue* queue, ff_dx12_residency_data* data);
void internal_ff_dx12_queue_forget_resource(ff_dx12_queue* queue, ff_dx12_resource* resource);
void internal_ff_dx12_queue_forget_fence(ff_dx12_queue* queue, ff_dx12_fence* fence);
void internal_ff_dx12_mem_allocator_forget_fence(ff_dx12_mem_allocator* allocator, ff_dx12_fence* fence);
void internal_ff_dx12_descriptor_allocator_forget_fence(ff_dx12_cpu_descriptor_allocator* cpu_allocator,
    ff_dx12_gpu_descriptor_allocator* gpu_allocator, ff_dx12_fence* fence);
void internal_ff_dx12_residency_forget_fence(ff_dx12_fence* fence);
void internal_ff_dx12_residency_set_clear(ff_dx12_residency_set* set);
bool internal_ff_dx12_residency_set_add(ff_arena* arena, ff_dx12_residency_set* set, ff_dx12_residency_data* data);
void internal_ff_dx12_residency_set_remove(ff_dx12_residency_set* set, ff_dx12_residency_data* data);

void internal_ff_dx12_add_device_child(ff_dx12_device_child* child, void* owner, ff_dx12_device_child_type type);
void internal_ff_dx12_remove_device_child(ff_dx12_device_child* child);
ff_dx12_device_child* internal_ff_dx12_device_child_first(ff_dx12_device_child_type type);
ff_dx12_device_child* internal_ff_dx12_device_child_next(ff_dx12_device_child* child);
size_t internal_ff_dx12_device_child_count(ff_dx12_device_child_type type);

size_t internal_ff_dx12_draw_state_pipeline_count(const ff_dx12_draw_state* state);
ff_dx12_shader internal_ff_dx12_draw_state_bucket_ps(const ff_dx12_draw_state* state,
    ff_dx12_draw_bucket bucket, ff_dx12_draw_state_flags flags);

void internal_ff_dx12_pacing_init(ff_dx12_pacing* pacing, double refresh_seconds, ff_dx12_pacing_mode mode);
void internal_ff_dx12_pacing_interrupt(ff_dx12_pacing* pacing);
bool internal_ff_dx12_pacing_add_frame(ff_dx12_pacing* pacing, double frame_seconds);
bool internal_ff_dx12_pacing_add_frame_busy(ff_dx12_pacing* pacing, double frame_seconds, double busy_seconds);
uint32_t internal_ff_dx12_pacing_latency(const ff_dx12_pacing* pacing);
bool internal_ff_dx12_pacing_vsync(const ff_dx12_pacing* pacing);
double internal_ff_dx12_pacing_refresh_seconds(HWND hwnd);

bool internal_ff_dx12_init_dxgi(bool for_reset);
void internal_ff_dx12_destroy_dxgi(void);
bool internal_ff_dx12_init_d3d(bool for_reset);
void internal_ff_dx12_destroy_d3d(bool for_reset);
void internal_ff_dx12_clear_fatal_error(void);
void internal_ff_dx12_reset_shutdown(void);

// Internal reset functions

void internal_ff_dx12_device_child_reset_begin(void);
void internal_ff_dx12_device_child_reset_end(void);
bool internal_ff_dx12_device_child_resetting(void);
void internal_ff_dx12_device_child_walk_begin(ff_dx12_device_child_type type);
void internal_ff_dx12_device_child_walk_end(void);
ff_dx12_device_child* internal_ff_dx12_device_child_walk_next(void);

void internal_ff_dx12_mem_allocator_before_reset(ff_dx12_mem_allocator* allocator);
bool internal_ff_dx12_mem_allocator_reset(ff_dx12_mem_allocator* allocator);

void internal_ff_dx12_cpu_descriptor_allocator_before_reset(ff_dx12_cpu_descriptor_allocator* allocator);
bool internal_ff_dx12_cpu_descriptor_allocator_reset(ff_dx12_cpu_descriptor_allocator* allocator);

void internal_ff_dx12_gpu_descriptor_allocator_before_reset(ff_dx12_gpu_descriptor_allocator* allocator);
bool internal_ff_dx12_gpu_descriptor_allocator_reset(ff_dx12_gpu_descriptor_allocator* allocator);

void internal_ff_dx12_resource_before_reset(ff_dx12_resource* resource);
bool internal_ff_dx12_resource_reset(ff_dx12_resource* resource);

void internal_ff_dx12_buffer_before_reset(ff_dx12_buffer* buffer);
bool internal_ff_dx12_buffer_reset(ff_dx12_buffer* buffer, ff_dx12_commands* commands);

bool internal_ff_dx12_texture_reset(ff_dx12_texture* texture);
bool internal_ff_dx12_texture_view_reset(ff_dx12_texture_view* view);
size_t internal_ff_dx12_texture_view_reset_count(const ff_dx12_texture_view* view);

bool internal_ff_dx12_depth_reset(ff_dx12_depth* depth);

bool internal_ff_dx12_target_texture_reset(ff_dx12_target_texture* target);
void internal_ff_dx12_target_window_before_reset(ff_dx12_target_window* target);
bool internal_ff_dx12_target_window_reset(ff_dx12_target_window* target);
bool internal_ff_dx12_rotation_from_display_orientation(DWORD orientation, ff_dx12_rotation* rotation);
DXGI_MODE_ROTATION internal_ff_dx12_rotation_to_dxgi(ff_dx12_rotation rotation);

void internal_ff_dx12_object_cache_before_reset(ff_dx12_object_cache* cache);

void internal_ff_dx12_draw_device_before_reset(ff_dx12_draw_device* device);
bool internal_ff_dx12_draw_device_reset(ff_dx12_draw_device* device);

void internal_ff_dx12_draw_state_before_reset(ff_dx12_draw_state* state);
bool internal_ff_dx12_draw_state_reset(ff_dx12_draw_state* state);

bool internal_ff_dx12_palette_data_reset(ff_dx12_palette_data* data, ff_dx12_commands* commands);

void internal_ff_dx12_heap_before_reset(ff_dx12_heap* heap);
bool internal_ff_dx12_heap_reset(ff_dx12_heap* heap);

void internal_ff_dx12_queue_before_reset(ff_dx12_queue* queue);
bool internal_ff_dx12_queue_reset(ff_dx12_queue* queue);
void internal_ff_dx12_simulate_command_cache_reset_failure(size_t stage);
