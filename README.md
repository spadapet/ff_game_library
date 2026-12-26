# Ferret Face Game Library
This is a utility library for writing C++ Windows 10/11 games. Visual Studio 2026 is required for building these projects.

git clone --recursive https://github.com/spadapet/ff_game_library.git

## Build from Visual Studio
1) Open solution __ff.game.library.slnx__
2) Build solution (just Ctrl+Shift+B)
3) Tests show up in the Test Explorer window (Ctrl-E, T)

## Build from the command line
1) Run: __msbuild.exe /r ff.game.library.slnx__
    * Add parameter for a specific config: __/p:Configuration=Debug|Profile|Release__
    * __/r__ is only needed the first build to restore packages.
2) The __out__ directory now contains everything that was built.

## Generated string IDs

Add a UTF-8 `.json` file to a repository C or C++ project as a `HashStringIds` item:

```xml
<HashStringIds Include="assets\strings.json" />
```

The file must contain a flat object mapping stable keys to string values, for example `{ "menu.play": "Play" }`. The generated `FF_ID_MENU_PLAY` hashes the decoded key `menu.play`, not the value, so localized files can use the same keys with different text. Macro names uppercase ASCII letters and replace every other non-alphanumeric UTF-8 byte with `_`. Empty keys are allowed. Escaped keys are decoded first; a UTF-8 BOM and JSON comments are supported. Duplicate keys, generated-name collisions, hash collisions, non-string values, and malformed input fail the build.

The build automatically builds `ff.hash.build` from the same hash implementation as `ff.base.c` and generates `strings.h` in the project's `$(GeneratedFilesDir)`, which is already on its include path. Include that header to use `UINT64_C`-based `FF_ID_...` macros in either C or C++. Input files within one project must have distinct base names, excluding extensions. Headers regenerate when their input or generator changes, or when the output is missing.

For dictionary keys, use the `_hash` variants such as `ff_dict_set_hash` and `ff_idict_get_hash` to pass generated IDs without hashing at runtime. String-key and hash-key operations interoperate; both use the same 64-bit key hashes. Dictionaries store only hashes, so strings with the same hash are treated as the same key.

## ff.base.c file paths

`ff_utf8_valid` checks length-delimited UTF-8 without allocating. The UTF-8/UTF-16 conversion functions reject malformed input and return a non-null empty view, as they do for empty input.

The `ff_path_*` functions operate on UTF-8 Windows file and directory paths, not resource names. Inputs are length-delimited and must be valid UTF-8 without embedded nulls. Root, parent, filename, stem, and extension functions return borrowed views into the input; the filename and parent ignore trailing separators except at a root. Extensions include the final dot; a leading dot alone does not make an extension. Constructing functions return non-null-terminated views in the supplied arena. Invalid input or an unrepresentable result returns a view with null `data`. Expected no-result cases, such as making paths with different roots relative, do not log.

Normalization is lexical: it converts ordinary separators to `/`, removes redundant separators and `.` components, resolves `..` without going above a rooted path, preserves unresolved `..` on relative paths, and returns `.` for an empty relative result. A leading `./` is retained when needed to distinguish a relative name such as `./D:stream` from a drive-relative path. `C:dir` is drive-relative, `/dir` is rooted on the current drive, and neither is fully absolute; drive-absolute and complete UNC paths are absolute. A UNC root is `//server/share`, without a trailing separator. Joining a child with any root prefix replaces the base, including drive-relative and current-drive-rooted children. Extension replacement accepts an extension with or without a leading dot; an empty extension removes it.

`ff_path_relative` treats its base as a directory, returns `.` for equal paths, and fails for different roots or an unresolved parent in the unmatched part of the base. Equality, relative paths, and strict child checks normalize first; `ignore_case` uses Windows ordinal Unicode case-insensitive comparison. They are lexical operations, not guarantees of filesystem identity or containment: junctions, symbolic links, per-directory case sensitivity, and filesystem name rules are not resolved. `ff_path_absolute` uses `GetFullPathNameW` and the process/drive current directories but does not check existence or resolve links.

Verbatim and device namespace paths beginning with `\\?\` or `\\.\` are preserved by normalization, since Windows does not apply ordinary path normalization to them. Joining converts child separators to backslashes and accepts an initial `./` or a child consisting solely of `.`, but rejects other dot components. Relative paths within those namespaces cannot traverse upward with `..` and fail when that would be required.

## ff.base.c arena ownership
Instance-bucket, DX12-heap, CPU/static-buffer, and palette-data initializers take `storage_arena` directly. A non-null arena is borrowed: it must outlive the object and its returned data, and must not be reset or rewound while that data is live. Destruction does not reclaim borrowed allocations. Passing null selects standalone owned-arena storage backed by the process heap. Resource registries, modules, and caches require non-null borrowed arenas; destroy each before its arena, including modules sharing a registry's arena. Destroying a cache also releases its file mapping, invalidating mapped data. GPU-only buffers need no CPU-storage arena. Fence-value initialization also takes a nullable arena, but null selects inline-only storage rather than creating an owned arena.

Draw devices share their arena with instance buckets and static-geometry CPU copies. Command-cache recording waits share the resource-tracker arena; submission copies the waits to separate scratch storage before trackers reset. The global resource subsystem owns a separate arena shared by its registry and base module; resource-tracker arenas retain independent allocation, reset, and destruction lifetimes.

Failed PNG decoding zeroes the output image and restores the output arena's pre-call marker. Failed resource-cache initialization closes owned streams/mappings, leaves an inert cache, and restores a supplied storage arena's pre-call marker. Failed mutable JSON parsing restores the marker and leaves an empty dictionary still associated with its arena; `error_pos` continues to point into the original input. Invalid Base64 decoding also restores the output marker while retaining single-pass validation. File reads reclaim their output on a hard OS error or a zero-byte result; successful short reads remain valid, and the stream position includes bytes consumed before an error. Module/temp-path helpers use separate scratch for intermediate wide strings and retain only the returned UTF-8 bytes. Static-buffer and palette initialization defer persistent CPU allocations until fallible GPU setup/upload allocation succeeds, leaving supplied storage untouched on failure without rewinding shared command bookkeeping. These synchronous operations require exclusive allocation access to the supplied arena for their duration, including any logging callbacks. Previously allocated data remains valid; successful borrowed-object destruction still does not reclaim committed allocations. Rollback may retain reusable arena capacity and is not a promise to restore heap usage or arena growth bookkeeping exactly.

Internal heap-backed arenas use the process heap; `ff_arena_init_heap_local` remains available for explicit private-heap ownership. A private heap provides allocation isolation and bulk release through `HeapDestroy`, but is not inherently faster. Neither backing choice makes an arena thread-safe. Compression uses 4 KiB stack-backed scratch with process-heap spill for larger buffers.

## ff.base.c cleanup lifetimes
Draw states, object caches, and pinned GPU descriptor ranges require explicit retirement before destruction: submit or discard every recording that references them, then wait for submitted GPU uses to complete. Destruction immediately releases cache-owned COM objects and returns pinned descriptor slots; it does not wait or defer reclamation. Command-list bindings borrow these objects. At application shutdown, call `ff_dx12_wait_for_idle` before destroying mode-owned draw states, not afterward when the window target is destroyed. Do not wait for reserved, unsubmitted fence values.

Command wrappers borrow their queue object, whose storage must remain alive through any wrapper access or destruction. Queue reset/destruction invalidates wrappers by generation before cache memory is released; destroying an invalidated wrapper is harmless while the queue object remains alive. Recording dependency sets live in command caches so teardown can detach them. Queue destruction retires submitted work and detaches reserved, unsubmitted dependencies without waiting on them.

Use fence values returned by the fence/command/queue helpers rather than constructing them manually. Queue command-fence wrappers occupy reusable stable slots until `ff_dx12_destroy`; retained metadata is bounded by the simultaneous-use high-water mark, not the number of queue lifetimes. Helper-produced values carry generations and become invalid/complete after retirement or slot reuse, without signaling or waiting on a replacement fence. A raw queue-owned fence pointer, or a manually constructed generation-zero value, is valid only during its original queue generation. Standalone fence storage must outlive every value referring to it; no fence value may be accessed after its storage is released, including global DX12 shutdown.

If task cleanup-group creation fails, task initialization logs the OS error and leaves the subsystem inactive. Tasks then execute inline using the existing inactive-subsystem behavior. Flush and destruction remain safe, and initialization can be retried.

## Coding style = verbose
* Follow existing code (snake_case, etc)
* Avoid "using namespace" anywhere, use the full::namespace::name or just :: for the global namespace
* Avoid "auto" except for templates where the type is obvious (iterators, shared_ptr, etc)
