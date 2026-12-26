#include "pch.h"
#include "base/arena.h"
#include "base/assert.h"
#include "base/assert_check.h"
#include "base/string.h"

ff_string_view ff_string_view_empty(void)
{
    return (ff_string_view)
    {
        .data = "",
        .count = 0,
    };
}

ff_wstring_view ff_wstring_view_empty(void)
{
    return (ff_wstring_view)
    {
        .data = L"",
        .count = 0,
    };
}

ff_span ff_string_view_span(ff_string_view str)
{
    return (ff_span) { .data = str.data, .size = str.count };
}

ff_span ff_wstring_view_span(ff_wstring_view str)
{
    return (ff_span) { .data = str.data, .size = str.count * sizeof(wchar_t) };
}

ff_string_view ff_string_copy(ff_string_view str, ff_arena* arena)
{
    if (str.count)
    {
        char* copy = ff_arena_alloc_type(arena, char, str.count);
        memcpy(copy, str.data, str.count);
        str.data = copy;
    }

    return str;
}

ff_wstring_view ff_wstring_copy(ff_wstring_view str, ff_arena* arena)
{
    if (str.count)
    {
        wchar_t* copy = ff_arena_alloc_type(arena, wchar_t, str.count);
        memcpy(copy, str.data, str.count * sizeof(wchar_t));
        str.data = copy;
    }

    return str;
}

ff_string_view ff_sz_view(const char* sz)
{
    return (ff_string_view)
    {
        .data = sz,
        .count = sz ? strlen(sz) : 0
    };
}

ff_wstring_view ff_wz_view(const wchar_t* sz)
{
    return (ff_wstring_view)
    {
        .data = sz,
        .count = sz ? wcslen(sz) : 0
    };
}

bool ff_string_equal(ff_string_view l, ff_string_view r)
{
    FF_CHECK_RET_VAL(l.count == r.count, false);
    FF_CHECK_RET_VAL(l.count, true);
    FF_ASSERT_RET_VAL(l.data && r.data, false);
    return memcmp(l.data, r.data, l.count) == 0;
}

bool ff_wstring_equal(ff_wstring_view l, ff_wstring_view r)
{
    FF_CHECK_RET_VAL(l.count == r.count, false);
    FF_CHECK_RET_VAL(l.count, true);
    FF_ASSERT_RET_VAL(l.data && r.data, false);
    return memcmp(l.data, r.data, l.count * sizeof(wchar_t)) == 0;
}

bool ff_utf8_valid(ff_string_view utf8)
{
    FF_CHECK_RET_VAL(utf8.count, true);
    FF_CHECK_RET_VAL(utf8.data && utf8.count <= INT_MAX, false);
    return MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, utf8.data, (int)utf8.count, NULL, 0) != 0;
}

ff_wstring_view ff_utf8_to_wide(ff_string_view utf8, ff_arena* arena, bool null_terminating)
{
    FF_CHECK_RET_VAL(utf8.count, ff_wstring_view_empty());
    FF_ASSERT_RET_VAL(arena, ff_wstring_view_empty());
    if (!utf8.data || utf8.count > INT_MAX)
    {
        return ff_wstring_view_empty();
    }

    const int source_len = (int)utf8.count;
    const int wide_len = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, utf8.data, source_len, NULL, 0);
    const size_t extra = null_terminating ? 1 : 0;
    if (!wide_len)
    {
        return ff_wstring_view_empty();
    }

    const ff_arena_marker marker = ff_arena_mark(arena);
    wchar_t* dest = ff_arena_alloc_type(arena, wchar_t, (size_t)wide_len + extra);
    if (MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, utf8.data, source_len, dest, wide_len) != wide_len)
    {
        ff_arena_rewind(arena, marker);
        return ff_wstring_view_empty();
    }

    if (null_terminating)
    {
        dest[wide_len] = 0;
    }

    return (ff_wstring_view){ .data = dest, .count = (size_t)wide_len };
}

ff_string_view ff_wide_to_utf8(ff_wstring_view wide, ff_arena* arena, bool null_terminating)
{
    FF_CHECK_RET_VAL(wide.count, ff_string_view_empty());
    FF_ASSERT_RET_VAL(arena, ff_string_view_empty());
    if (!wide.data || wide.count > INT_MAX)
    {
        return ff_string_view_empty();
    }

    const int source_len = (int)wide.count;
    const int utf8_len = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, wide.data, source_len, NULL, 0, NULL, NULL);
    if (!utf8_len)
    {
        return ff_string_view_empty();
    }

    const ff_arena_marker marker = ff_arena_mark(arena);
    char* dest = ff_arena_alloc_type(arena, char, (size_t)utf8_len + (null_terminating ? 1 : 0));
    if (WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, wide.data, source_len, dest, utf8_len, NULL, NULL) != utf8_len)
    {
        ff_arena_rewind(arena, marker);
        return ff_string_view_empty();
    }

    if (null_terminating)
    {
        dest[utf8_len] = 0;
    }

    return (ff_string_view){ .data = dest, .count = (size_t)utf8_len };
}
