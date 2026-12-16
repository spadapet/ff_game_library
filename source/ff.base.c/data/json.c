#include "pch.h"
#include "base/arena.h"
#include "base/array.h"
#include "base/assert.h"
#include "base/assert_check.h"
#include "base/math.h"
#include "data/dict.h"
#include "data/idict.h"
#include "data/json.h"
#include "data/json_tokenizer.h"
#include "data/value.h"

static ff_value ff_json_token_value(const ff_json_token* token, ff_arena* arena);
static ff_string_view ff_json_token_string(const ff_json_token* token, ff_arena* arena);

static ff_value json_number_value(const ff_json_token* token)
{
    int64_t integer = 0;
    if (ff_json_token_get_int(token, &integer))
    {
        return (integer >= INT32_MIN && integer <= INT32_MAX)
            ? ff_value_new_int32((int32_t)integer)
            : ff_value_new_int64(integer);
    }

    double value = 0;
    FF_CHECK_RET_VAL(token->text.count < 512 && ff_json_token_get_double(token, &value), ff_value_new_empty());
    return ff_value_new_float64(value);
}

static ff_string_view ff_json_token_string(const ff_json_token* token, ff_arena* arena)
{
    ff_string_view result = { 0 };

    FF_ASSERT_RET_VAL(token, result);
    FF_CHECK_RET_VAL(token->type == ff_json_token_type_string, result);

    size_t buffer_size = ff_json_token_get_buffer_size(token);
    char* buffer = buffer_size ? ff_arena_alloc_type(arena, char, buffer_size) : NULL;
    return ff_json_token_get_string(token, buffer, buffer_size);
}

static ff_value ff_json_token_value(const ff_json_token* token, ff_arena* arena)
{
    FF_ASSERT_RET_VAL(token, ff_value_new_empty());

    switch (token->type)
    {
        case ff_json_token_type_true:
        case ff_json_token_type_false:
            return ff_value_new_boolean(ff_json_token_get_bool(token));

        case ff_json_token_type_null:
            return ff_value_new_null();

        case ff_json_token_type_number:
            return json_number_value(token);

        case ff_json_token_type_string:
            {
                ff_string_view text = ff_json_token_string(token, arena);
                if (!token->escaped)
                {
                    // A borrowed view points into the text being tokenized, but a value has to
                    // outlive it, so this is the one place that always takes a copy.
                    char* copy = ff_arena_alloc_type(arena, char, text.count ? text.count : 1);
                    memcpy(copy, text.data, text.count);
                    text.data = copy;
                }

                return ff_value_new_string(text);
            }

        default:
            return ff_value_new_empty();
    }
}

typedef struct internal_ff_json_parser
{
    ff_json_tokenizer tokenizer;
    ff_arena* arena;
    const char* error_pos;
} internal_ff_json_parser;

static void parse_error(internal_ff_json_parser* parser, const ff_json_token* token)
{
    if (!parser->error_pos)
    {
        parser->error_pos = token->text.data;
    }
}

static bool parse_value(internal_ff_json_parser* parser, const ff_json_token* token, ff_value* result);

// 'open' has already been consumed. Items land straight in a growable array, whose storage becomes
// the array value's storage, so the values are never copied.
static bool parse_array(internal_ff_json_parser* parser, ff_value* result)
{
    ff_value* items_a = ff_array_init(ff_value, parser->arena);
    ff_json_token token = ff_json_tokenizer_next(&parser->tokenizer);

    while (token.type != ff_json_token_type_close_bracket)
    {
        ff_value item;

        if (!parse_value(parser, &token, &item))
        {
            return false;
        }

        ff_array_push(items_a, item);

        token = ff_json_tokenizer_next(&parser->tokenizer);

        if (token.type == ff_json_token_type_comma)
        {
            token = ff_json_tokenizer_next(&parser->tokenizer);

            // A comma must be followed by another item, so a trailing one is an error.
            if (token.type == ff_json_token_type_close_bracket)
            {
                parse_error(parser, &token);
                return false;
            }
        }
        else if (token.type != ff_json_token_type_close_bracket)
        {
            parse_error(parser, &token);
            return false;
        }
    }

    const ff_value_span span =
    {
        .data = items_a,
        .count = ff_array_count(items_a),
    };

    *result = ff_value_new_array(span);
    return true;
}

// 'open' has already been consumed.
static bool parse_object(internal_ff_json_parser* parser, ff_dict* dict)
{
    ff_dict_init(dict, parser->arena);

    ff_json_token token = ff_json_tokenizer_next(&parser->tokenizer);

    while (token.type != ff_json_token_type_close_curly)
    {
        if (token.type != ff_json_token_type_string)
        {
            parse_error(parser, &token);
            return false;
        }

        // Only the key's hash is kept, so this takes the borrowed view, which allocates nothing
        // unless the key has escapes. ff_json_token_value would copy the text just to throw it away.
        ff_string_view key = ff_json_token_string(&token, parser->arena);

        token = ff_json_tokenizer_next(&parser->tokenizer);

        if (token.type != ff_json_token_type_colon)
        {
            parse_error(parser, &token);
            return false;
        }

        ff_json_token value_token = ff_json_tokenizer_next(&parser->tokenizer);
        ff_value value;

        if (!parse_value(parser, &value_token, &value))
        {
            return false;
        }

        // Duplicate keys are all kept, and a lookup finds the first one that was parsed. This is a
        // deliberate departure from the usual JSON convention of the last value winning (RFC 8259
        // leaves the choice to the implementation). ff_dict_add avoids the scan through every
        // existing entry that ff_dict_set needs in order to delete an earlier duplicate.
        ff_dict_add(dict, key, &value);

        token = ff_json_tokenizer_next(&parser->tokenizer);

        if (token.type == ff_json_token_type_comma)
        {
            token = ff_json_tokenizer_next(&parser->tokenizer);

            if (token.type == ff_json_token_type_close_curly)
            {
                parse_error(parser, &token);
                return false;
            }
        }
        else if (token.type != ff_json_token_type_close_curly)
        {
            parse_error(parser, &token);
            return false;
        }
    }

    return true;
}

static bool parse_value(internal_ff_json_parser* parser, const ff_json_token* token, ff_value* result)
{
    if (token->type == ff_json_token_type_open_curly)
    {
        ff_dict* dict = ff_arena_alloc_type(parser->arena, ff_dict, 1);
        FF_CHECK_RET_VAL(parse_object(parser, dict), false);

        *result = ff_value_new_dict(dict);
        return true;
    }

    if (token->type == ff_json_token_type_open_bracket)
    {
        return parse_array(parser, result);
    }

    *result = ff_json_token_value(token, parser->arena);

    if (result->type == ff_value_type_empty)
    {
        parse_error(parser, token);
        return false;
    }

    return true;
}

bool ff_json_parse(ff_string_view text, ff_dict* dict, ff_arena* arena, const char** error_pos)
{
    const char* ignored = NULL;
    error_pos = error_pos ? error_pos : &ignored;
    *error_pos = NULL;

    FF_ASSERT_RET_VAL(dict && arena, false);

    internal_ff_json_parser parser =
    {
        .arena = arena,
        .error_pos = NULL,
    };
    ff_json_tokenizer_init(&parser.tokenizer, text);

    const ff_arena_marker marker = ff_arena_mark(arena);
    ff_dict_init(dict, arena);

    ff_json_token token = ff_json_tokenizer_next(&parser.tokenizer);

    if (token.type != ff_json_token_type_open_curly)
    {
        *error_pos = token.text.data;
        goto fail;
    }

    if (!parse_object(&parser, dict))
    {
        *error_pos = parser.error_pos;
        goto fail;
    }

    // Anything after the root object means the text is not one document.
    token = ff_json_tokenizer_next(&parser.tokenizer);

    if (token.type != ff_json_token_type_none)
    {
        *error_pos = token.text.data;
        goto fail;
    }

    return true;

fail:
    ff_dict_init(dict, arena);
    ff_arena_rewind(arena, marker);
    return false;
}

bool ff_json_parse_idict(ff_string_view text, ff_idict* dict, ff_arena* arena, const char** error_pos)
{
    FF_ASSERT_RET_VAL(dict && arena, false);
    dict->data = NULL;

    ff_arena scratch;
    ff_arena_init_heap_global(&scratch, 64 * 1024);

    ff_dict source;
    bool parsed = ff_json_parse(text, &source, &scratch, error_pos);
    if (parsed)
    {
        ff_idict_init(dict, arena, &source);
    }

    ff_arena_destroy(&scratch);

    return parsed;
}
