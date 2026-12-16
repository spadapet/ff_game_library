#pragma once

typedef struct ff_string_view
{
    const char* data;
    size_t count;
} ff_string_view;

typedef struct ff_wstring_view
{
    const wchar_t* data;
    size_t count;
} ff_wstring_view;
