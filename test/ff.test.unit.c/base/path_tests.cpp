#include "pch.h"

namespace ff::test::base
{
    TEST_CLASS(path_tests)
    {
    public:
        static void assert_view(ff_string_view actual, ff_string_view expected)
        {
            Assert::IsTrue(actual.data != nullptr);
            Assert::AreEqual(expected.count, actual.count);
            Assert::IsTrue(!actual.count || ::memcmp(actual.data, expected.data, actual.count) == 0);
        }

        TEST_METHOD(components_and_roots)
        {
            ff_string_view drive = FF_SVL("C:\\folder\\file.txt");
            assert_view(ff_path_root(drive), FF_SVL("C:\\"));
            assert_view(ff_path_filename(drive), FF_SVL("file.txt"));
            assert_view(ff_path_parent(drive), FF_SVL("C:\\folder"));
            assert_view(ff_path_stem(drive), FF_SVL("file"));
            assert_view(ff_path_extension(drive), FF_SVL(".txt"));
            Assert::IsTrue(ff_path_is_absolute(drive));

            ff_string_view unc = FF_SVL("//server/share/dir/file");
            assert_view(ff_path_root(unc), FF_SVL("//server/share"));
            assert_view(ff_path_parent(FF_SVL("//server/share/dir")), FF_SVL("//server/share"));
            Assert::IsTrue(ff_path_is_absolute(unc));
            const ff_string_view verbatim_unc = FF_SVL("\\\\?\\UNC\\server\\share\\dir\\file");
            assert_view(ff_path_root(verbatim_unc), FF_SVL("\\\\?\\UNC\\server\\share"));
            assert_view(ff_path_parent(FF_SVL("\\\\?\\UNC\\server\\share\\dir")), FF_SVL("\\\\?\\UNC\\server\\share"));
            Assert::IsTrue(ff_path_is_absolute(verbatim_unc));
            Assert::IsFalse(ff_path_is_absolute(FF_SVL("C:folder/file")));
            Assert::IsFalse(ff_path_is_absolute(FF_SVL("/folder/file")));
            assert_view(ff_path_root(FF_SVL("/folder/file")), FF_SVL("/"));
            assert_view(ff_path_parent(FF_SVL("/folder")), FF_SVL("/"));
        }

        TEST_METHOD(trailing_separators_and_extensions)
        {
            assert_view(ff_path_filename(FF_SVL("dir/subdir///")), FF_SVL("subdir"));
            assert_view(ff_path_parent(FF_SVL("dir/subdir///")), FF_SVL("dir"));
            assert_view(ff_path_parent(FF_SVL("C:/folder/")), FF_SVL("C:/"));
            assert_view(ff_path_parent(FF_SVL("C:/")), FF_SVL("C:/"));
            assert_view(ff_path_filename(FF_SVL("C:/")), FF_SVL(""));
            assert_view(ff_path_parent(FF_SVL("filename")), FF_SVL(""));
            assert_view(ff_path_parent(FF_SVL("C:filename")), FF_SVL("C:"));
            assert_view(ff_path_stem(FF_SVL("dir/.gitignore")), FF_SVL(".gitignore"));
            Assert::AreEqual((size_t)0, ff_path_extension(FF_SVL("dir/.gitignore")).count);
            assert_view(ff_path_extension(FF_SVL("..")), FF_SVL(""));
            assert_view(ff_path_stem(FF_SVL("dir/archive.tar.gz")), FF_SVL("archive.tar"));
            assert_view(ff_path_extension(FF_SVL("dir/archive.tar.gz")), FF_SVL(".gz"));
            assert_view(ff_path_extension(FF_SVL("file.")), FF_SVL("."));
        }

        TEST_METHOD(normalization)
        {
            ff_arena arena{};
            ff_arena_init_heap_global(&arena, 256);

            assert_view(ff_path_normalize(FF_SVL(""), &arena), FF_SVL("."));
            assert_view(ff_path_normalize(FF_SVL("a\\b/./c/../d//"), &arena), FF_SVL("a/b/d"));
            assert_view(ff_path_normalize(FF_SVL("../../a/../b"), &arena), FF_SVL("../../b"));
            assert_view(ff_path_normalize(FF_SVL("C:foo/../bar"), &arena), FF_SVL("C:bar"));
            assert_view(ff_path_normalize(FF_SVL("C:/../foo/../../bar"), &arena), FF_SVL("C:/bar"));
            assert_view(ff_path_normalize(FF_SVL("/../foo/../bar"), &arena), FF_SVL("/bar"));
            assert_view(ff_path_normalize(FF_SVL("\\\\server\\share\\..\\dir\\file"), &arena), FF_SVL("//server/share/dir/file"));

            ff_arena_destroy(&arena);
        }

        TEST_METHOD(relative_stream_names)
        {
            ff_arena arena{};
            ff_arena_init_heap_global(&arena, 256);
            assert_view(ff_path_normalize(FF_SVL("folder/../D:stream"), &arena), FF_SVL("./D:stream"));
            assert_view(ff_path_normalize(FF_SVL("./D:stream"), &arena), FF_SVL("./D:stream"));
            Assert::IsFalse(ff_path_equal(FF_SVL("./D:stream"), FF_SVL("D:stream"), false));
            Assert::IsTrue(ff_path_is_child(FF_SVL("."), FF_SVL("./D:stream"), false));
            assert_view(ff_path_relative(FF_SVL("./D:stream"), FF_SVL("."), false, &arena), FF_SVL("./D:stream"));
            const ff_string_view base = FF_SVL("C:/folder");
            const ff_string_view target = FF_SVL("C:/folder/D:stream");
            const ff_string_view relative = ff_path_relative(target, base, false, &arena);
            assert_view(relative, FF_SVL("./D:stream"));
            Assert::IsTrue(ff_path_equal(ff_path_join(base, relative, &arena), target, false));
            const ff_string_view verbatim_base = FF_SVL("\\\\?\\C:\\folder");
            const ff_string_view verbatim_target = FF_SVL("\\\\?\\C:\\folder\\D:stream");
            const ff_string_view verbatim_relative = ff_path_relative(verbatim_target, verbatim_base, false, &arena);
            assert_view(verbatim_relative, FF_SVL("./D:stream"));
            Assert::IsTrue(ff_path_equal(ff_path_join(verbatim_base, verbatim_relative, &arena), verbatim_target, false));
            ff_arena_destroy(&arena);
        }

        TEST_METHOD(join_and_replace_extension)
        {
            ff_arena arena{};
            ff_arena_init_heap_global(&arena, 256);

            assert_view(ff_path_join(FF_SVL("C:/one/two"), FF_SVL("../three"), &arena), FF_SVL("C:/one/three"));
            assert_view(ff_path_join(FF_SVL("C:/one"), FF_SVL("D:/two"), &arena), FF_SVL("D:/two"));
            assert_view(ff_path_join(FF_SVL("C:/one"), FF_SVL("/two"), &arena), FF_SVL("/two"));
            assert_view(ff_path_join(FF_SVL("C:/one"), FF_SVL("D:two"), &arena), FF_SVL("D:two"));
            assert_view(ff_path_join(FF_SVL("C:/one"), FF_SVL("//server/share/two"), &arena), FF_SVL("//server/share/two"));
            assert_view(ff_path_join(FF_SVL("C:"), FF_SVL("file"), &arena), FF_SVL("C:file"));
            assert_view(ff_path_join(FF_SVL("//server/share"), FF_SVL("file"), &arena), FF_SVL("//server/share/file"));
            assert_view(ff_path_replace_extension(FF_SVL("dir/file.txt"), FF_SVL("log"), &arena), FF_SVL("dir/file.log"));
            assert_view(ff_path_replace_extension(FF_SVL("dir/file.txt"), FF_SVL(".log"), &arena), FF_SVL("dir/file.log"));
            assert_view(ff_path_replace_extension(FF_SVL("dir/file.txt"), FF_SVL(""), &arena), FF_SVL("dir/file"));
            assert_view(ff_path_replace_extension(FF_SVL("dir/.gitignore"), FF_SVL("bak"), &arena), FF_SVL("dir/.gitignore.bak"));

            ff_arena_destroy(&arena);
        }

        TEST_METHOD(equality_and_children)
        {
            Assert::IsTrue(ff_path_equal(FF_SVL("C:\\dir\\.\\file"), FF_SVL("C:/dir/file"), false));
            Assert::IsFalse(ff_path_equal(FF_SVL("C:/Dir/File"), FF_SVL("C:/dir/file"), false));
            Assert::IsTrue(ff_path_equal(FF_SVL("C:/Dir/File"), FF_SVL("c:/dir/file"), true));
            Assert::IsFalse(ff_path_equal(FF_SVL("C:foo"), FF_SVL("C:/foo"), true));
            Assert::IsTrue(ff_path_equal(FF_SVL("C:/\xC3\x84"), FF_SVL("c:/\xC3\xA4"), true));
            Assert::IsFalse(ff_path_equal(FF_SVL("C:/\xC3\x84"), FF_SVL("C:/\xC3\xA4"), false));
            Assert::IsTrue(ff_path_is_child(FF_SVL("C:/dir"), FF_SVL("C:/dir/sub/../file"), false));
            Assert::IsFalse(ff_path_is_child(FF_SVL("C:/dir"), FF_SVL("C:/dir/."), false));
            Assert::IsFalse(ff_path_is_child(FF_SVL("C:/dir"), FF_SVL("C:/directory/file"), false));
            Assert::IsFalse(ff_path_is_child(FF_SVL("C:/dir"), FF_SVL("C:/dir/../other"), false));
            Assert::IsTrue(ff_path_is_child(FF_SVL("C:/\xC3\x84"), FF_SVL("c:/\xC3\xA4/file"), true));
            Assert::IsFalse(ff_path_is_child(FF_SVL("C:/\xC3\x84"), FF_SVL("C:/\xC3\xA4/file"), false));
        }

        TEST_METHOD(relative_paths)
        {
            ff_arena arena{};
            ff_arena_init_heap_global(&arena, 256);

            assert_view(ff_path_relative(FF_SVL("C:/a/b/file"), FF_SVL("C:/a/b"), false, &arena), FF_SVL("file"));
            assert_view(ff_path_relative(FF_SVL("C:/a/c/file"), FF_SVL("C:/a/b"), false, &arena), FF_SVL("../c/file"));
            assert_view(ff_path_relative(FF_SVL("C:/a"), FF_SVL("C:/a/b/c"), false, &arena), FF_SVL("../.."));
            assert_view(ff_path_relative(FF_SVL("C:/a/./b"), FF_SVL("C:/a/b/"), false, &arena), FF_SVL("."));
            assert_view(ff_path_relative(FF_SVL("c:/A/c"), FF_SVL("C:/a/b"), true, &arena), FF_SVL("../c"));
            assert_view(ff_path_relative(FF_SVL("//server/share/a"), FF_SVL("//server/share/b"), false, &arena), FF_SVL("../a"));
            const ff_string_view base = FF_SVL("C:/a/b");
            const ff_string_view target = FF_SVL("C:/a/c/file");
            const ff_string_view relative = ff_path_relative(target, base, false, &arena);
            Assert::IsTrue(ff_path_equal(ff_path_join(base, relative, &arena), target, false));
            Assert::IsTrue(ff_path_relative(FF_SVL("D:/a"), FF_SVL("C:/a"), false, &arena).data == nullptr);
            Assert::IsTrue(ff_path_relative(FF_SVL("//server/other/a"), FF_SVL("//server/share/b"), false, &arena).data == nullptr);
            Assert::IsTrue(ff_path_relative(FF_SVL("C:foo"), FF_SVL("C:/foo"), true, &arena).data == nullptr);

            ff_arena_destroy(&arena);
        }

        TEST_METHOD(unrepresentable_paths_do_not_log)
        {
            ff_arena_declare_stack(arena, 1024);
            int messages = 0;
            const bool normal_enabled = ff_log_get_type_enabled(ff_log_type_normal);
            ff_log_set_type_enabled(ff_log_type_normal, true);
            const ff_log_sink_data previous = ff_log_set_sink(ff_log_sink_data{
                .sink = [](ff_log_type, ff_string_view, void* cookie) { ++*(int*)cookie; },
                .cookie = &messages,
            });

            const ff_string_view verbatim_base = FF_SVL("\\\\?\\C:\\folder");
            const ff_string_view results[] =
            {
                ff_path_relative(FF_SVL("D:/a"), FF_SVL("C:/a"), false, &arena),
                ff_path_relative(FF_SVL("file"), FF_SVL("../base"), false, &arena),
                ff_path_join(verbatim_base, FF_SVL("../file"), &arena),
                ff_path_relative(FF_SVL("\\\\?\\C:\\folder\\..\\file"), verbatim_base, false, &arena),
                ff_path_relative(FF_SVL("\\\\?\\C:\\other"), verbatim_base, false, &arena),
                ff_path_replace_extension(FF_SVL("C:/"), FF_SVL("txt"), &arena),
            };

            ff_log_set_sink(previous);
            ff_log_set_type_enabled(ff_log_type_normal, normal_enabled);
            ff_arena_destroy(&arena);

            for (const ff_string_view result : results)
            {
                Assert::IsNull(result.data);
            }
            Assert::AreEqual(0, messages);
        }

        TEST_METHOD(windows_verbatim_and_unc_paths)
        {
            ff_arena arena{};
            ff_arena_init_heap_global(&arena, 256);
            const ff_string_view drive = FF_SVL("\\\\?\\C:\\folder\\file.txt");
            const ff_string_view unc = FF_SVL("\\\\?\\UNC\\server\\share\\dir\\file");
            assert_view(ff_path_root(drive), FF_SVL("\\\\?\\C:\\"));
            assert_view(ff_path_parent(drive), FF_SVL("\\\\?\\C:\\folder"));
            assert_view(ff_path_filename(unc), FF_SVL("file"));
            Assert::IsTrue(ff_path_is_absolute(drive));
            Assert::IsTrue(ff_path_is_absolute(unc));
            assert_view(ff_path_normalize(FF_SVL("\\\\?\\C:\\folder\\..\\file"), &arena),
                FF_SVL("\\\\?\\C:\\folder\\..\\file"));
            assert_view(ff_path_join(FF_SVL("\\\\?\\C:\\folder"), FF_SVL("sub/file"), &arena),
                FF_SVL("\\\\?\\C:\\folder\\sub\\file"));
            assert_view(ff_path_join(FF_SVL("\\\\?\\C:\\folder"), FF_SVL("."), &arena),
                FF_SVL("\\\\?\\C:\\folder"));
            Assert::IsNull(ff_path_join(FF_SVL("\\\\?\\C:\\folder"), FF_SVL("../file"), &arena).data);
            assert_view(ff_path_relative(FF_SVL("\\\\?\\C:\\folder\\file"), FF_SVL("\\\\?\\C:\\folder"), false, &arena), FF_SVL("file"));
            Assert::IsNull(ff_path_relative(FF_SVL("\\\\?\\C:\\other"), FF_SVL("\\\\?\\C:\\folder"), false, &arena).data);
            Assert::IsTrue(ff_path_equal(FF_SVL("//server/share/"), FF_SVL("//server/share"), true));
            Assert::IsTrue(ff_path_is_child(FF_SVL("//server/share"), FF_SVL("//server/share/file"), true));
            Assert::IsFalse(ff_path_is_child(FF_SVL("."), FF_SVL("../file"), false));
            Assert::IsNull(ff_path_relative(FF_SVL("file"), FF_SVL("../base"), false, &arena).data);
            ff_arena_destroy(&arena);
        }

        TEST_METHOD(absolute_path_uses_windows_resolution)
        {
            ff_arena arena{};
            ff_arena_init_heap_global(&arena, 256);
            wchar_t expected[32768];
            const DWORD count = GetFullPathNameW(L".\\path_test_file.txt", (DWORD)std::size(expected), expected, nullptr);
            Assert::IsTrue(count && count < std::size(expected));
            const ff_string_view expected_utf8 = ff_wide_to_utf8(ff_wz_view(expected), &arena, false);
            const ff_string_view actual = ff_path_absolute(FF_SVL(".\\path_test_file.txt"), &arena);
            Assert::IsNotNull(actual.data);
            Assert::IsTrue(ff_path_is_absolute(actual));
            Assert::IsTrue(ff_path_equal(actual, expected_utf8, true));
            ff_arena_destroy(&arena);
        }

        TEST_METHOD(input_slices_and_arena_ownership)
        {
            uint8_t buffer[4096];
            ff_arena arena{};
            ff_arena_init_external(&arena, buffer, sizeof(buffer), 0);

            char input[] = "!dir/file.txt?";
            ff_string_view slice{ input + 1, sizeof(input) - 3 };
            ff_string_view filename = ff_path_filename(slice);
            ff_string_view extension = ff_path_extension(slice);
            assert_view(filename, FF_SVL("file.txt"));
            assert_view(extension, FF_SVL(".txt"));
            Assert::IsTrue(filename.data == input + 5);
            Assert::IsTrue(extension.data == input + 9);

            ff_string_view normalized = ff_path_normalize(slice, &arena);
            ff_string_view joined = ff_path_join(slice, FF_SVL("child"), &arena);
            ff_string_view replaced = ff_path_replace_extension(slice, FF_SVL("log"), &arena);
            ff_string_view relative = ff_path_relative(slice, FF_SVL("dir"), false, &arena);
            Assert::IsTrue((uintptr_t)normalized.data >= (uintptr_t)buffer && (uintptr_t)normalized.data < (uintptr_t)(buffer + sizeof(buffer)));
            Assert::IsTrue((uintptr_t)joined.data >= (uintptr_t)buffer && (uintptr_t)joined.data < (uintptr_t)(buffer + sizeof(buffer)));
            Assert::IsTrue((uintptr_t)replaced.data >= (uintptr_t)buffer && (uintptr_t)replaced.data < (uintptr_t)(buffer + sizeof(buffer)));
            Assert::IsTrue((uintptr_t)relative.data >= (uintptr_t)buffer && (uintptr_t)relative.data < (uintptr_t)(buffer + sizeof(buffer)));
            input[5] = 'X';
            assert_view(normalized, FF_SVL("dir/file.txt"));
            assert_view(joined, FF_SVL("dir/file.txt/child"));
            assert_view(replaced, FF_SVL("dir/file.log"));
            assert_view(relative, FF_SVL("file.txt"));
            Assert::AreEqual('X', filename.data[0]);

            ff_arena_destroy(&arena);
        }

        TEST_METHOD(invalid_allocating_inputs)
        {
            ff_arena arena{};
            ff_arena_init_heap_global(&arena, 256);
            ff_string_view invalid{ nullptr, 1 };

            Assert::IsTrue(ff_path_normalize(invalid, &arena).data == nullptr);
            Assert::IsTrue(ff_path_join(invalid, FF_SVL("child"), &arena).data == nullptr);
            Assert::IsTrue(ff_path_join(FF_SVL("base"), invalid, &arena).data == nullptr);
            Assert::IsTrue(ff_path_replace_extension(invalid, FF_SVL("txt"), &arena).data == nullptr);
            Assert::IsTrue(ff_path_replace_extension(FF_SVL("file"), invalid, &arena).data == nullptr);
            Assert::IsTrue(ff_path_relative(invalid, FF_SVL("base"), false, &arena).data == nullptr);
            Assert::IsTrue(ff_path_relative(FF_SVL("file"), invalid, false, &arena).data == nullptr);
            const ff_string_view bad_utf8 = FF_SVL("dir/\xFF");
            const char embedded_null[] = { 'a', 0, 'b' };
            const ff_string_view bad_null{ embedded_null, sizeof(embedded_null) };
            Assert::IsNull(ff_path_normalize(bad_utf8, &arena).data);
            Assert::IsNull(ff_path_absolute(bad_utf8, &arena).data);
            Assert::IsNull(ff_path_normalize(bad_null, &arena).data);
            Assert::IsFalse(ff_path_equal(bad_utf8, bad_utf8, true));
            Assert::IsNull(ff_path_replace_extension(FF_SVL("file.txt"), FF_SVL("bad/ext"), &arena).data);
            Assert::IsNull(ff_path_replace_extension(FF_SVL("C:/"), FF_SVL("txt"), &arena).data);

            ff_arena_destroy(&arena);
        }
    };
}
