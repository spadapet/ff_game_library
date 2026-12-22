#include "pch.h"
#include "test_app.h"

static const ff_string_view s_app_name = FF_SVL_INIT("ff.test.c");
static ff_resource_module s_game_resources;

static void destroy_resources(void)
{
    ff_resource_module_destroy(&s_game_resources);
    ff_resources_global_destroy();
}

static bool init_resources(void)
{
    FF_CHECK_RET_VAL(ff_resources_global_init(), false);
    if (!ff_resource_module_init(&s_game_resources, ff_resources_global()->storage_arena, FF_SVL("game")))
    {
        destroy_resources();
        return false;
    }

    ff_arena_declare_stack(scratch, 1024);
#if PROFILE_APP
    const ff_string_view directory = FF_SVL(FF_GAME_RESOURCE_DIRECTORY);
#else
    const ff_string_view directory = ff_test_asset_path(FF_SVL("assets"), &scratch);
#endif
    const bool initialized = ff_resource_module_add_directory(&s_game_resources, directory) &&
        ff_resources_add_module(ff_resources_global(), &s_game_resources);

    ff_arena_destroy(&scratch);

    if (!initialized)
    {
        destroy_resources();
        return false;
    }

    ff_resources_seal(ff_resources_global());
    return true;
}

static const ff_test_mode* const s_modes[] =
{
    &ff_test_mode_blit,
    &ff_test_mode_shapes,
    &ff_test_mode_sprites,
    &ff_test_mode_palettes,
    &ff_test_mode_sprite_perf,
};

static void console_log_sink(ff_log_type type, ff_string_view text, void* cookie)
{
    fwrite(text.data, 1, text.count, stdout);
    fflush(stdout);
}

static const ff_test_mode* find_mode(ff_string_view name)
{
    for (size_t i = 0; i < _countof(s_modes); i++)
    {
        if (ff_string_equal(s_modes[i]->name, name))
        {
            return s_modes[i];
        }
    }

    return NULL;
}

static void print_usage(void)
{
    ff_log_write(ff_log_type_debug, FF_SVL("Usage: ff.test.c.exe [mode] [seconds]"));
    ff_log_write(ff_log_type_debug, FF_SVL("       ff.test.c.exe sprite_perf [seconds] [sprite_count]"));
    ff_log_write(ff_log_type_debug, FF_SVL("       ff.test.c.exe /? | -? | -h | --help"));
    ff_log_write(ff_log_type_debug, FF_SVL("Modes:"));

    for (size_t i = 0; i < _countof(s_modes); i++)
    {
        ff_log_write(ff_log_type_debug, FF_SVL("  %-12.*s %.*s"),
            (int)s_modes[i]->name.count, s_modes[i]->name.data,
            (int)s_modes[i]->description.count, s_modes[i]->description.data);
    }

    ff_log_write(ff_log_type_debug,
        FF_SVL("Seconds is optional; a positive value exits with a summary instead of running until closed."));
    ff_log_write(ff_log_type_debug,
        FF_SVL("sprite_perf takes a third argument for its starting sprite count."));
}

// Choosing the mode from the command line rather than a stdin menu keeps the benchmark path
// non-interactive, which is what makes it usable for catching frame pacing regressions. A menu
// can come back once there is an input layer to drive it.
static const ff_test_mode* choose_mode(int argc, char** argv)
{
    if (argc <= 1)
    {
        return s_modes[0];
    }

    const ff_string_view name = ff_sz_view(argv[1]);

    const ff_test_mode* mode = find_mode(name);

    if (!mode)
    {
        ff_log_write(ff_log_type_debug, FF_SVL("Unknown mode: %.*s"), (int)name.count, name.data);
        print_usage();
    }

    return mode;
}

int main(int argc, char** argv)
{
    ff_app_init(s_app_name, s_app_name);

    ff_log_sink_data log_sink;
    log_sink.sink = console_log_sink;
    log_sink.cookie = NULL;
    ff_log_set_sink(log_sink);

    // Debug logging is off by default in Release, but the benchmark output is the entire point of
    // this sample, so turn it on regardless of configuration.
    ff_log_set_type_enabled(ff_log_type_debug, true);

    if (argc > 1)
    {
        const ff_string_view name = ff_sz_view(argv[1]);
        if (ff_string_equal(name, FF_SVL("/?")) ||
            ff_string_equal(name, FF_SVL("-?")) ||
            ff_string_equal(name, FF_SVL("-h")) ||
            ff_string_equal(name, FF_SVL("--help")))
        {
            print_usage();
            ff_app_destroy();
            return 0;
        }
    }

    const ff_test_mode* mode = choose_mode(argc, argv);

    if (!mode)
    {
        ff_app_destroy();
        return 1;
    }

    // Optional "seconds to run" argument, so the sample can be used as a non-interactive
    // benchmark that exits on its own with a summary.
    const double run_seconds = (argc > 2) ? atof(argv[2]) : 0.0;

    // sprite_perf takes a third argument for its starting sprite count, so a benchmark can pin the
    // scene size rather than reaching it with the keyboard.
    if (mode == &ff_test_mode_sprite_perf && argc > 3)
    {
        const long count = atol(argv[3]);

        if (count > 0)
        {
            ff_test_sprite_perf_set_start_count((size_t)count);
        }
    }

    if (!init_resources())
    {
        ff_app_destroy();
        return 1;
    }

    const int result = ff_test_app_run(mode, run_seconds);

    destroy_resources();
    ff_app_destroy();

    return result;
}
