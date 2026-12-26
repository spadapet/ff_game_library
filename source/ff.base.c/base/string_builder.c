#include "pch.h"
#include "base/arena.h"
#include "base/assert.h"
#include "base/assert_check.h"
#include "base/math.h"
#include "base/string.h"
#include "base/string_builder.h"

static_assert(sizeof(ff_string_builder) == 32, "ff_string_builder layout changed unexpectedly");

static const size_t s_default_initial_capacity = 1024;
static const size_t s_min_capacity = 16;

static void ensure_capacity(ff_string_builder* builder, size_t needed)
{
    FF_CHECK_RET(needed > builder->capacity);

    size_t doubled = builder->capacity * 2;
    size_t new_capacity = ff_math_round_up_pow2(ff_math_max_size(doubled, needed));

    // arena::realloc may relocate the block, so re-fetch 'data'.
    builder->data = (char*)ff_arena_realloc(builder->arena, builder->data, builder->capacity, new_capacity, 1);
    builder->capacity = new_capacity;
}

static void init_common(ff_string_builder* builder, ff_arena* arena, size_t initial_capacity, ff_string_view initial)
{
    builder->arena = arena;
    builder->data = NULL;
    builder->count = 0;
    builder->capacity = 0;

    // Size for the requested capacity (and any seed content) in a single allocation; no terminator slot.
    size_t wanted = ff_math_max_size(initial_capacity, initial.count);
    size_t needed = ff_math_max_size(wanted, s_min_capacity);
    ensure_capacity(builder, needed);
    if (initial.count)
    {
        memcpy(builder->data, initial.data, initial.count);
        builder->count = initial.count;
    }
}

void ff_string_builder_init(ff_string_builder* sb, ff_arena* arena)
{
    size_t arena_capacity = (arena->end - arena->next);
    size_t initial_capacity = arena_capacity
        ? ff_math_min_size(arena_capacity, s_default_initial_capacity)
        : s_default_initial_capacity;

    ff_string_builder_init_capacity(sb, arena, initial_capacity);
}

void ff_string_builder_init_capacity(ff_string_builder* sb, ff_arena* arena, size_t initial_capacity)
{
    ff_string_view empty = ff_string_view_empty();
    init_common(sb, arena, initial_capacity, empty);
}

void ff_string_builder_init_string(ff_string_builder* sb, ff_arena* arena, ff_string_view initial)
{
    init_common(sb, arena, s_default_initial_capacity, initial);
}

void ff_string_builder_reset(ff_string_builder* sb)
{
    sb->count = 0;
}

void ff_string_builder_reserve(ff_string_builder* sb, size_t capacity)
{
    ensure_capacity(sb, capacity);
}

void ff_string_builder_append_char(ff_string_builder* sb, char value)
{
    ensure_capacity(sb, sb->count + 1);
    sb->data[sb->count++] = value;
}

void ff_string_builder_append(ff_string_builder* sb, ff_string_view value)
{
    if (value.count)
    {
        ensure_capacity(sb, sb->count + value.count);
        memcpy(sb->data + sb->count, value.data, value.count);
        sb->count += value.count;
    }
}

void ff_string_builder_append_format_v(ff_string_builder* sb, ff_string_view format, va_list args)
{
    // The CRT formatters need a null-terminated format, but our format is a (maybe non-terminated)
    // string_view. Copy it into a throwaway arena backed by a stack buffer (spills to the heap only
    // if the format exceeds it). A separate arena keeps the copy independent of the output buffer.
    ff_arena_declare_stack(temp_arena, 1024);
    char* format_copy = ff_arena_alloc_type(&temp_arena, char, format.count + 1);
    memcpy(format_copy, format.data, format.count);
    format_copy[format.count] = '\0';

    // va_copy: the measure pass consumes the va_list, leaving 'args' for the fill pass.
    va_list measure_args;
    va_copy(measure_args, args);
    int needed = _vscprintf(format_copy, measure_args);
    va_end(measure_args);

    // vsnprintf always writes a trailing '\0', so it needs 'needed + 1' bytes even though we don't
    // keep the terminator (count advances by 'needed' only).
    if (needed > 0)
    {
        ensure_capacity(sb, sb->count + (size_t)needed + 1);
        vsnprintf(sb->data + sb->count, (size_t)needed + 1, format_copy, args);
        sb->count += (size_t)needed;
    }

    ff_arena_destroy(&temp_arena);
}

void ff_string_builder_append_format(ff_string_builder* sb, ff_string_view format, ...)
{
    va_list args;
    va_start(args, format);
    ff_string_builder_append_format_v(sb, format, args);
    va_end(args);
}

void ff_string_builder_insert_char(ff_string_builder* sb, size_t pos, char value)
{
    ff_string_view single = (ff_string_view)
    {
        .data = &value,
        .count = 1
    };

    ff_string_builder_insert(sb, pos, single);
}

static void insert_string(ff_string_builder* sb, size_t pos, ff_string_view value)
{
    ensure_capacity(sb, sb->count + value.count);
    memmove(sb->data + pos + value.count, sb->data + pos, sb->count - pos);
    memcpy(sb->data + pos, value.data, value.count);
    sb->count += value.count;
}

void ff_string_builder_insert(ff_string_builder* sb, size_t pos, ff_string_view value)
{
    FF_ASSERT_RET(pos <= sb->count);

    if (value.count)
    {
        uintptr_t source_start = (uintptr_t)value.data;
        uintptr_t buffer_start = (uintptr_t)sb->data;
        bool overlaps = source_start >= buffer_start
            ? source_start - buffer_start < sb->capacity
            : buffer_start - source_start < value.count;

        if (overlaps)
        {
            ff_arena_declare_stack(scratch_arena, 1024);
            insert_string(sb, pos, ff_string_copy(value, &scratch_arena));
            ff_arena_destroy(&scratch_arena);
        }
        else
        {
            insert_string(sb, pos, value);
        }
    }
}

void ff_string_builder_remove(ff_string_builder* sb, size_t pos, size_t count)
{
    FF_ASSERT_RET(pos <= sb->count);

    count = ff_math_min_size(count, sb->count - pos); // clamp so removing past the end trims to the end
    if (count)
    {
        memmove(sb->data + pos, sb->data + pos + count, sb->count - pos - count);
        sb->count -= count;
    }
}

ff_string_view ff_string_builder_view(const ff_string_builder* sb)
{
    return (ff_string_view)
    {
        .data = sb->data,
        .count = sb->count
    };
}

ff_string_view ff_string_builder_copy(const ff_string_builder* sb)
{
    return ff_string_builder_copy_to(sb, sb->arena);
}

ff_string_view ff_string_builder_copy_to(const ff_string_builder* sb, ff_arena* arena)
{
    char* dest = ff_arena_alloc_type(arena, char, sb->count + 1);

    if (sb->count)
    {
        memcpy(dest, sb->data, sb->count);
    }

    dest[sb->count] = '\0';

    return (ff_string_view)
    {
        .data = dest,
        .count = sb->count
    };
}
