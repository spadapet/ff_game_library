#pragma once

#include "../base/span.h"
#include "../base/string_view.h"
#include "../data/value_type.h"

typedef struct ff_arena ff_arena;
typedef struct ff_dict ff_dict;
typedef struct ff_value ff_value;

// ff_idict_load maps the saved bytes in place, so the buffer passed to it must have at least this alignment.
#define FF_IDICT_MAX_ALIGN 64

typedef struct ff_idict
{
    const void* data;
} ff_idict;

typedef struct ff_ivalue
{
    union
    {
        bool b;
        GUID guid;

        int32_t i32;
        uint32_t u32;
        int64_t i64;
        uint64_t u64;
        float f32;
        double f64;

        int32_t point_i32[2];
        float point_f32[2];
        int64_t point_i64[2];
        double point_f64[2];

        int32_t rect_i32[4];
        float rect_f32[4];

        struct ff_array_slice data;
    };

    ff_value_type type;
} ff_ivalue;

typedef struct ff_ivalue_span
{
    const ff_ivalue* data;
    size_t count;
} ff_ivalue_span;

void ff_idict_init(ff_idict* dict, ff_arena* arena, const ff_dict* source);

const ff_ivalue* ff_idict_get(const ff_idict* dict, ff_string_view key);
const ff_ivalue* ff_idict_get_hash(const ff_idict* dict, uint64_t key_hash);
const ff_ivalue* ff_idict_get_next(const ff_idict* dict, ff_string_view key, const ff_ivalue* prev_value);
const ff_ivalue* ff_idict_get_next_hash(const ff_idict* dict, uint64_t key_hash, const ff_ivalue* prev_value);
ff_span ff_idict_save(const ff_idict* dict, ff_arena* arena);
bool ff_idict_load(ff_idict* dict, ff_span saved, bool validate_values, bool validate_hash);

ff_array_span ff_ivalue_as_data(const ff_ivalue* value, const ff_idict* parent_dict);
ff_idict ff_ivalue_as_dict(const ff_ivalue* value, const ff_idict* parent_dict);
ff_string_view ff_ivalue_as_string(const ff_ivalue* value, const ff_idict* parent_dict);
ff_ivalue_span ff_ivalue_as_array(const ff_ivalue* value, const ff_idict* parent_dict);
