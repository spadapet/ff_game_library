#pragma once

#include "../base/string_view.h"

typedef enum ff_json_token_type
{
    ff_json_token_type_none,
    ff_json_token_type_error,
    ff_json_token_type_true,
    ff_json_token_type_false,
    ff_json_token_type_null,
    ff_json_token_type_string,
    ff_json_token_type_number,
    ff_json_token_type_comma,
    ff_json_token_type_colon,
    ff_json_token_type_open_curly,
    ff_json_token_type_close_curly,
    ff_json_token_type_open_bracket,
    ff_json_token_type_close_bracket,
} ff_json_token_type;

typedef struct ff_json_token
{
    ff_string_view text;
    ff_json_token_type type;
    bool escaped;
} ff_json_token;

typedef struct ff_json_tokenizer
{
    const char* pos;
    const char* end;
} ff_json_tokenizer;

void ff_json_tokenizer_init(ff_json_tokenizer* tokenizer, ff_string_view text);
ff_json_token ff_json_tokenizer_next(ff_json_tokenizer* tokenizer);

bool ff_json_token_get_bool(const ff_json_token* token);
bool ff_json_token_get_int(const ff_json_token* token, int64_t* value);
bool ff_json_token_get_double(const ff_json_token* token, double* value);
size_t ff_json_token_get_buffer_size(const ff_json_token* token);
ff_string_view ff_json_token_get_string(const ff_json_token* token, char* buffer, size_t buffer_size);
