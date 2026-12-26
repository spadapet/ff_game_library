#include "pch.h"
#include "base/arena.h"
#include "base/assert.h"
#include "base/assert_check.h"
#include "base/log.h"
#include "base/string.h"
#include "data/path.h"

typedef struct path_root
{
    size_t count;
    bool absolute;
    bool rooted;
    bool verbatim;
} path_root;

static bool is_separator(char ch)
{
    return ch == '/' || ch == '\\';
}

static bool is_drive_letter(char ch)
{
    return (ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z');
}

static ff_string_view slice(ff_string_view path, size_t start, size_t count)
{
    return (ff_string_view){ .data = path.data ? path.data + start : "", .count = count };
}

static bool valid_path(ff_string_view path)
{
    if (!ff_utf8_valid(path) || (path.count && memchr(path.data, 0, path.count)))
    {
        ff_log_write(ff_log_type_normal, FF_SVL("Path: invalid path string"));
        return false;
    }

    return true;
}

static size_t skip_component(ff_string_view path, size_t start)
{
    while (start < path.count && !is_separator(path.data[start]))
    {
        start++;
    }

    return start;
}

static path_root parse_root(ff_string_view path)
{
    path_root root = { 0 };
    if (!path.count || !path.data)
    {
        return root;
    }

    if (path.count >= 4 && path.data[0] == '\\' && path.data[1] == '\\' &&
        (path.data[2] == '?' || path.data[2] == '.') && path.data[3] == '\\')
    {
        root.verbatim = true;
        root.rooted = true;
        size_t pos = 4;
        bool include_trailing_separator = true;
        if (path.count >= 8 && (path.data[4] == 'U' || path.data[4] == 'u') &&
            (path.data[5] == 'N' || path.data[5] == 'n') &&
            (path.data[6] == 'C' || path.data[6] == 'c') && path.data[7] == '\\')
        {
            include_trailing_separator = false;
            pos = skip_component(path, 8);
            if (pos < path.count && path.data[pos] == '\\' && pos > 8)
            {
                const size_t share_start = ++pos;
                pos = skip_component(path, pos);
                root.absolute = pos > share_start;
            }
        }
        else if (path.count >= 6 && is_drive_letter(path.data[4]) && path.data[5] == ':')
        {
            pos = 6;
            root.absolute = pos < path.count && path.data[pos] == '\\';
        }
        else
        {
            pos = skip_component(path, pos);
            root.absolute = pos > 4;
        }

        if (include_trailing_separator && pos < path.count && path.data[pos] == '\\')
        {
            pos++;
        }

        root.count = pos;
        return root;
    }

    if (path.count >= 2 && is_drive_letter(path.data[0]) && path.data[1] == ':')
    {
        root.count = 2;
        if (path.count > 2 && is_separator(path.data[2]))
        {
            root.count = 3;
            root.rooted = true;
            root.absolute = true;
        }

        return root;
    }

    if (is_separator(path.data[0]))
    {
        root.rooted = true;
        root.count = 1;
        if (path.count > 1 && is_separator(path.data[1]))
        {
            size_t pos = 2;
            while (pos < path.count && is_separator(path.data[pos]))
            {
                pos++;
            }

            const size_t server_start = pos;
            pos = skip_component(path, pos);
            if (pos > server_start && pos < path.count)
            {
                while (pos < path.count && is_separator(path.data[pos]))
                {
                    pos++;
                }

                const size_t share_start = pos;
                pos = skip_component(path, pos);
                if (pos > share_start)
                {
                    root.absolute = true;
                }
            }

            root.count = pos;
        }
    }

    return root;
}

ff_string_view ff_path_root(ff_string_view path)
{
    FF_CHECK_RET_VAL(valid_path(path), ((ff_string_view){ 0 }));
    return slice(path, 0, parse_root(path).count);
}

static size_t path_end(ff_string_view path, path_root root)
{
    size_t end = path.count;
    while (end > root.count && is_separator(path.data[end - 1]))
    {
        end--;
    }

    return end;
}

static size_t filename_start(ff_string_view path, path_root root, size_t end)
{
    size_t start = end;
    while (start > root.count && !is_separator(path.data[start - 1]))
    {
        start--;
    }

    return start;
}

static ff_string_view path_filename(ff_string_view path)
{
    const path_root root = parse_root(path);
    const size_t end = path_end(path, root);
    const size_t start = filename_start(path, root, end);
    return slice(path, start, end - start);
}

ff_string_view ff_path_filename(ff_string_view path)
{
    FF_CHECK_RET_VAL(valid_path(path), ((ff_string_view){ 0 }));
    return path_filename(path);
}

ff_string_view ff_path_parent(ff_string_view path)
{
    FF_CHECK_RET_VAL(valid_path(path), ((ff_string_view){ 0 }));
    const path_root root = parse_root(path);
    const size_t end = path_end(path, root);
    size_t parent = filename_start(path, root, end);
    while (parent > root.count && is_separator(path.data[parent - 1]))
    {
        parent--;
    }

    return slice(path, 0, parent);
}

static ff_string_view filename_extension(ff_string_view name)
{
    for (size_t i = name.count; i > 1; i--)
    {
        if (name.data[i - 1] == '.')
        {
            if (name.count == 2 && name.data[0] == '.' && name.data[1] == '.')
            {
                break;
            }

            return slice(name, i - 1, name.count - i + 1);
        }
    }

    return slice(name, name.count, 0);
}

ff_string_view ff_path_extension(ff_string_view path)
{
    FF_CHECK_RET_VAL(valid_path(path), ((ff_string_view){ 0 }));
    return filename_extension(path_filename(path));
}

ff_string_view ff_path_stem(ff_string_view path)
{
    FF_CHECK_RET_VAL(valid_path(path), ((ff_string_view){ 0 }));
    const ff_string_view name = path_filename(path);
    const ff_string_view extension = filename_extension(name);
    return slice(name, 0, name.count - extension.count);
}

bool ff_path_is_absolute(ff_string_view path)
{
    FF_CHECK_RET_VAL(valid_path(path), false);
    return parse_root(path).absolute;
}

static bool is_dot(ff_string_view component)
{
    return component.count == 1 && component.data[0] == '.';
}

static bool is_dot_dot(ff_string_view component)
{
    return component.count == 2 && component.data[0] == '.' && component.data[1] == '.';
}

static ff_string_view normalize_path(ff_string_view path, ff_arena* arena)
{
    const path_root root = parse_root(path);
    if (root.verbatim)
    {
        return ff_string_copy(path, arena);
    }

    char* result = ff_arena_alloc_type(arena, char, path.count + 2);
    size_t count = 0;
    for (size_t i = 0; i < root.count; i++)
    {
        const char ch = is_separator(path.data[i]) ? '/' : path.data[i];
        if (ch != '/' || count < 2 || result[count - 1] != '/')
        {
            result[count++] = ch;
        }
    }

    const size_t root_count = count;
    size_t pos = root.count;
    while (pos < path.count)
    {
        while (pos < path.count && is_separator(path.data[pos]))
        {
            pos++;
        }

        const size_t start = pos;
        pos = skip_component(path, pos);
        const ff_string_view component = slice(path, start, pos - start);
        if (!component.count || is_dot(component))
        {
            continue;
        }

        if (is_dot_dot(component))
        {
            size_t last = count;
            while (last > root_count && result[last - 1] != '/')
            {
                last--;
            }

            const ff_string_view previous = { .data = result + last, .count = count - last };
            if (previous.count && !is_dot_dot(previous))
            {
                count = last > root_count ? last - 1 : last;
                continue;
            }

            if (root.rooted)
            {
                continue;
            }
        }

        if (count && result[count - 1] != '/' && !(count == root_count && !root.rooted))
        {
            result[count++] = '/';
        }

        memcpy(result + count, component.data, component.count);
        count += component.count;
    }

    if (!count)
    {
        result[count++] = '.';
    }
    else if (!root.count && count >= 2 && is_drive_letter(result[0]) && result[1] == ':')
    {
        memmove(result + 2, result, count);
        result[0] = '.';
        result[1] = '/';
        count += 2;
    }

    return (ff_string_view){ .data = result, .count = count };
}

ff_string_view ff_path_normalize(ff_string_view path, ff_arena* arena)
{
    FF_ASSERT_RET_VAL(arena, ((ff_string_view){ 0 }));
    FF_CHECK_RET_VAL(valid_path(path), ((ff_string_view){ 0 }));
    return normalize_path(path, arena);
}

ff_string_view ff_path_join(ff_string_view base, ff_string_view child, ff_arena* arena)
{
    FF_ASSERT_RET_VAL(arena, ((ff_string_view){ 0 }));
    FF_CHECK_RET_VAL(valid_path(base) && valid_path(child), ((ff_string_view){ 0 }));
    const path_root child_root = parse_root(child);
    if (child_root.count)
    {
        return normalize_path(child, arena);
    }

    if (!child.count)
    {
        return normalize_path(base, arena);
    }

    if (!base.count)
    {
        return normalize_path(child, arena);
    }

    const path_root base_root = parse_root(base);
    if (base_root.verbatim)
    {
        if (is_dot(child))
        {
            return normalize_path(base, arena);
        }
        if (child.count >= 2 && child.data[0] == '.' && is_separator(child.data[1]))
        {
            child = slice(child, 2, child.count - 2);
            if (!child.count)
            {
                return normalize_path(base, arena);
            }
        }

        size_t pos = 0;
        while (pos < child.count)
        {
            while (pos < child.count && is_separator(child.data[pos]))
            {
                pos++;
            }
            const size_t start = pos;
            pos = skip_component(child, pos);
            const ff_string_view component = slice(child, start, pos - start);
            if (is_dot(component) || is_dot_dot(component))
            {
                return (ff_string_view){ 0 };
            }
        }
    }

    ff_arena_declare_stack(scratch, 1024);
    char* combined = ff_arena_alloc_type(&scratch, char, base.count + child.count + 1);
    memcpy(combined, base.data, base.count);
    size_t count = base.count;
    if (!is_separator(combined[count - 1]) && !(base_root.count == count && !base_root.rooted))
    {
        combined[count++] = base_root.verbatim ? '\\' : '/';
    }

    for (size_t i = 0; i < child.count; i++)
    {
        combined[count++] = base_root.verbatim && is_separator(child.data[i]) ? '\\' : child.data[i];
    }

    const ff_string_view result = normalize_path((ff_string_view){ .data = combined, .count = count }, arena);
    ff_arena_destroy(&scratch);
    return result;
}

ff_string_view ff_path_replace_extension(ff_string_view path, ff_string_view extension, ff_arena* arena)
{
    FF_ASSERT_RET_VAL(arena, ((ff_string_view){ 0 }));
    FF_CHECK_RET_VAL(valid_path(path) && valid_path(extension), ((ff_string_view){ 0 }));
    const ff_string_view name = path_filename(path);
    FF_CHECK_RET_VAL(name.count && !is_dot(name) && !is_dot_dot(name), ((ff_string_view){ 0 }));

    for (size_t i = 0; i < extension.count; i++)
    {
        if (is_separator(extension.data[i]) || extension.data[i] == ':')
        {
            ff_log_write(ff_log_type_normal, FF_SVL("Path: invalid extension"));
            return (ff_string_view){ 0 };
        }
    }

    const ff_string_view old_extension = filename_extension(name);
    const size_t prefix_count = (size_t)(name.data - path.data) + name.count - old_extension.count;
    const size_t suffix_start = (size_t)(name.data - path.data) + name.count;
    const size_t suffix_count = path.count - suffix_start;
    const size_t dot = extension.count && extension.data[0] != '.' ? 1 : 0;

    char* result = ff_arena_alloc_type(arena, char, prefix_count + dot + extension.count + suffix_count);
    memcpy(result, path.data, prefix_count);
    if (dot)
    {
        result[prefix_count] = '.';
    }
    if (extension.count)
    {
        memcpy(result + prefix_count + dot, extension.data, extension.count);
    }
    if (suffix_count)
    {
        memcpy(result + prefix_count + dot + extension.count, path.data + suffix_start, suffix_count);
    }

    return (ff_string_view){ .data = result, .count = prefix_count + dot + extension.count + suffix_count };
}

static bool equal_text(ff_string_view left, ff_string_view right, bool ignore_case, bool* success)
{
    if (!ignore_case)
    {
        return ff_string_equal(left, right);
    }

    if (!left.count || !right.count)
    {
        return left.count == right.count;
    }

    ff_arena_declare_stack(scratch, 1024);
    const ff_wstring_view left_wide = ff_utf8_to_wide(left, &scratch, false);
    const ff_wstring_view right_wide = ff_utf8_to_wide(right, &scratch, false);
    const int comparison = left_wide.count && right_wide.count
        ? CompareStringOrdinal(left_wide.data, (int)left_wide.count, right_wide.data, (int)right_wide.count, TRUE)
        : 0;
    ff_arena_destroy(&scratch);
    if (!comparison)
    {
        ff_log_write(ff_log_type_normal, FF_SVL("Path: Windows path comparison failed"));
        *success = false;
    }

    return comparison == CSTR_EQUAL;
}

static bool equal_roots(ff_string_view left, path_root left_root, ff_string_view right, path_root right_root, bool ignore_case, bool* success)
{
    if (left_root.absolute != right_root.absolute || left_root.rooted != right_root.rooted || left_root.verbatim != right_root.verbatim)
    {
        return false;
    }

    size_t left_count = left_root.count;
    size_t right_count = right_root.count;
    while (left_count > 1 && is_separator(left.data[left_count - 1]))
    {
        left_count--;
    }
    while (right_count > 1 && is_separator(right.data[right_count - 1]))
    {
        right_count--;
    }

    return equal_text(slice(left, 0, left_count), slice(right, 0, right_count), ignore_case, success);
}

static ff_string_view next_component(ff_string_view path, size_t* pos)
{
    if (!*pos && path.count >= 2 && path.data[0] == '.' && path.data[1] == '/')
    {
        *pos = 2;
    }
    while (*pos < path.count && is_separator(path.data[*pos]))
    {
        (*pos)++;
    }

    const size_t start = *pos;
    *pos = skip_component(path, start);
    return slice(path, start, *pos - start);
}

static bool current_directory(ff_string_view path)
{
    return path.count == 1 && path.data[0] == '.';
}

bool ff_path_equal(ff_string_view left, ff_string_view right, bool ignore_case)
{
    ff_arena_declare_stack(scratch, 1024);
    left = ff_path_normalize(left, &scratch);
    right = ff_path_normalize(right, &scratch);
    bool success = true;
    const bool equal = left.data && right.data && equal_text(left, right, ignore_case, &success);
    ff_arena_destroy(&scratch);
    return equal;
}

bool ff_path_is_child(ff_string_view parent, ff_string_view path, bool ignore_case)
{
    ff_arena_declare_stack(scratch, 1024);
    parent = ff_path_normalize(parent, &scratch);
    path = ff_path_normalize(path, &scratch);
    bool result = false;
    if (parent.data && path.data)
    {
        const path_root parent_root = parse_root(parent);
        const path_root path_root_value = parse_root(path);
        bool success = true;
        if (equal_roots(parent, parent_root, path, path_root_value, ignore_case, &success))
        {
            size_t parent_pos = current_directory(parent) ? parent.count : parent_root.count;
            size_t path_pos = current_directory(path) ? path.count : path_root_value.count;
            bool matches = true;
            while (parent_pos < parent.count)
            {
                const ff_string_view parent_part = next_component(parent, &parent_pos);
                const ff_string_view path_part = next_component(path, &path_pos);
                if (!equal_text(parent_part, path_part, ignore_case, &success))
                {
                    matches = false;
                    break;
                }
            }

            const ff_string_view remaining = next_component(path, &path_pos);
            result = matches && remaining.count && !is_dot_dot(remaining);
        }
    }

    ff_arena_destroy(&scratch);
    return result;
}

ff_string_view ff_path_relative(ff_string_view path, ff_string_view base, bool ignore_case, ff_arena* arena)
{
    FF_ASSERT_RET_VAL(arena, ((ff_string_view){ 0 }));
    ff_arena_declare_stack(scratch, 1024);
    path = ff_path_normalize(path, &scratch);
    base = ff_path_normalize(base, &scratch);
    ff_string_view result = { 0 };
    if (!path.data || !base.data)
    {
        ff_arena_destroy(&scratch);
        return result;
    }

    const path_root path_root_value = parse_root(path);
    const path_root base_root = parse_root(base);
    bool success = true;
    if (!equal_roots(path, path_root_value, base, base_root, ignore_case, &success))
    {
        ff_arena_destroy(&scratch);
        return result;
    }

    size_t path_pos = current_directory(path) ? path.count : path_root_value.count;
    size_t base_pos = current_directory(base) ? base.count : base_root.count;
    while (path_pos < path.count && base_pos < base.count)
    {
        const size_t old_path = path_pos;
        const size_t old_base = base_pos;
        const ff_string_view path_part = next_component(path, &path_pos);
        const ff_string_view base_part = next_component(base, &base_pos);
        if (!equal_text(path_part, base_part, ignore_case, &success))
        {
            if (!success)
            {
                ff_arena_destroy(&scratch);
                return result;
            }
            path_pos = old_path;
            base_pos = old_base;
            break;
        }
    }

    const size_t path_remainder = path_pos;
    size_t parents = 0;
    while (base_pos < base.count)
    {
        const ff_string_view part = next_component(base, &base_pos);
        if (is_dot_dot(part))
        {
            ff_arena_destroy(&scratch);
            return result;
        }
        if (part.count)
        {
            parents++;
        }
    }

    if (base_root.verbatim)
    {
        size_t remaining_pos = path_remainder;
        while (remaining_pos < path.count)
        {
            const ff_string_view part = next_component(path, &remaining_pos);
            if (is_dot(part) || is_dot_dot(part))
            {
                ff_arena_destroy(&scratch);
                return result;
            }
        }

        if (parents)
        {
            ff_arena_destroy(&scratch);
            return result;
        }
    }

    char* output = ff_arena_alloc_type(arena, char, parents * 3 + path.count + 3);
    size_t count = 0;
    for (size_t i = 0; i < parents; i++)
    {
        if (count)
        {
            output[count++] = '/';
        }
        output[count++] = '.';
        output[count++] = '.';
    }

    path_pos = path_remainder;
    while (path_pos < path.count)
    {
        const ff_string_view part = next_component(path, &path_pos);
        if (part.count)
        {
            if (count)
            {
                output[count++] = '/';
            }
            memcpy(output + count, part.data, part.count);
            count += part.count;
        }
    }

    if (!count)
    {
        output[count++] = '.';
    }
    else if (count >= 2 && is_drive_letter(output[0]) && output[1] == ':')
    {
        memmove(output + 2, output, count);
        output[0] = '.';
        output[1] = '/';
        count += 2;
    }

    result = (ff_string_view){ .data = output, .count = count };
    ff_arena_destroy(&scratch);
    return result;
}

ff_string_view ff_path_absolute(ff_string_view path, ff_arena* arena)
{
    FF_ASSERT_RET_VAL(arena, ((ff_string_view){ 0 }));
    FF_CHECK_RET_VAL(valid_path(path), ((ff_string_view){ 0 }));
    if (!path.count)
    {
        ff_log_write(ff_log_type_normal, FF_SVL("Path: invalid path for absolute resolution"));
        return (ff_string_view){ 0 };
    }

    ff_arena_declare_stack(scratch, 1024);
    const ff_wstring_view wide = ff_utf8_to_wide(path, &scratch, true);
    const DWORD capacity = wide.count ? GetFullPathNameW(wide.data, 0, NULL, NULL) : 0;
    if (!capacity)
    {
        ff_log_write(ff_log_type_normal, FF_SVL("Path: cannot resolve absolute path"));
        ff_arena_destroy(&scratch);
        return (ff_string_view){ 0 };
    }

    wchar_t* buffer = ff_arena_alloc_type(&scratch, wchar_t, capacity);
    const DWORD count = GetFullPathNameW(wide.data, capacity, buffer, NULL);
    if (!count || count >= capacity)
    {
        ff_log_write(ff_log_type_normal, FF_SVL("Path: cannot resolve absolute path"));
        ff_arena_destroy(&scratch);
        return (ff_string_view){ 0 };
    }

    const ff_string_view result = ff_wide_to_utf8((ff_wstring_view){ .data = buffer, .count = count }, arena, false);
    ff_arena_destroy(&scratch);
    return result.count ? result : (ff_string_view){ 0 };
}
