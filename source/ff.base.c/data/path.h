#pragma once

#include "../base/string_view.h"

typedef struct ff_arena ff_arena;

ff_string_view ff_path_root(ff_string_view path);
ff_string_view ff_path_filename(ff_string_view path);
ff_string_view ff_path_parent(ff_string_view path);
ff_string_view ff_path_stem(ff_string_view path);
ff_string_view ff_path_extension(ff_string_view path);
bool ff_path_is_absolute(ff_string_view path);

ff_string_view ff_path_normalize(ff_string_view path, ff_arena* arena);
ff_string_view ff_path_join(ff_string_view base, ff_string_view child, ff_arena* arena);
ff_string_view ff_path_replace_extension(ff_string_view path, ff_string_view extension, ff_arena* arena);
ff_string_view ff_path_relative(ff_string_view path, ff_string_view base, bool ignore_case, ff_arena* arena);
ff_string_view ff_path_absolute(ff_string_view path, ff_arena* arena);
bool ff_path_equal(ff_string_view left, ff_string_view right, bool ignore_case);
bool ff_path_is_child(ff_string_view parent, ff_string_view path, bool ignore_case);
