# Copilot instructions for ff_game_library

## General rules

These apply to every project in this repo.

### Comments

- Do not add comments. Write code that explains itself through naming and structure instead.
- The rare exception is a genuinely non-obvious constraint that would otherwise be lost, such as why a specific Win32 flag is required or why an ordering is load-bearing. If you can't point to a concrete surprise the comment is preventing, leave it out.
- Never write comments that restate what the code does, narrate the steps of a function, label sections (e.g. `// Initialization`), or explain a well-known API.
- Do not comment a normalization, workaround, or special case that is fully visible in the code right below it. If a reader can see `if (x == SENTINEL) { x = NULL; }`, a comment saying the sentinel is being normalized adds nothing.
- Do not explain a change in terms of what the code used to do. Comments describe the code as it is now, not its history.
- Don't add file-level or function-level doc-comment banners. Header declarations should stand on their own via clear names and parameter types.

## Project-specific rules

### ff.base.c

`ff.base.c` is a pure C (not C++) reimplementation of the base layer. It's compiled as C, so C++ constructs are unavailable rather than merely discouraged. When working on any file under `source/ff.base.c/`:

- This project doesn't reference other "ff" projects; don't copy patterns from `ff.base` or `ff.base2`. Look at the neighboring files in `ff.base.c` itself for the house style.
- All types are plain old data. Lifetime is managed with explicit `ff_*_init*` / `ff_*_destroy` functions that take a pointer to caller-owned storage (usually a stack local), following `ff_arena`, `ff_dict`, and `ff_string_builder`.
- Prefer a public struct over an opaque `void*` handle. Public fields keep the type debuggable and let callers stack-allocate; treat the fields as read-only from outside the implementation. Don't hide a type behind `void*` just to enforce encapsulation.
- Init functions that can fail return `bool` and must leave the object in a safe, inert state on failure so that calling `destroy` on it is harmless. `destroy` must be idempotent.
- Prefer C types from stdint.h (`uint32_t`, `int64_t`, etc.) and `bool`. Only use Win32 types where an API requires them (`DWORD`, `HANDLE`).
- Use C-style casts.
- Use `static` for internal-linkage globals and functions in .c files. Name file-scope constants with an `s_` prefix (e.g. `s_min_write_capacity`).
- Prefix implementation details that must live in a header with `internal_ff_` (see `arena.h` and `array.h`).
- Allocate from an `ff_arena` rather than calling `malloc` / `HeapAlloc` directly. For a short-lived temporary allocation, initialize an `ff_arena` over a stack buffer with `ff_arena_init_external` so typical cases never touch the heap and only large ones spill.
- `ff_arena_realloc` may relocate a block, so always re-fetch the pointer from its return value.
- Use the `FF_ASSERT_*`, `FF_CHECK_*`, `FF_VERIFY*`, and `FF_DEBUG_FAIL*` macros from `assert.h` for validation and early-out, rather than hand-written `if (...) return;` checks.
- Initialize structs with designated field initializers (`.field = value`) at declaration or in compound-literal returns; do not default-declare a struct and assign its members one by one solely to initialize it. Apply this to project structs and Win32/D3D structs, including required size fields on API structures. Keep positional aggregate initializers out; `{ 0 }` is valid for zero-initialization. Ordinary member assignments remain appropriate when mutating an already-initialized struct.
- Use `ff_string_view` / `ff_wstring_view` for string parameters, never null-terminated `const char*` / `const wchar_t*`. Use `FF_SVL` / `FF_WSVL` for literals and `ff_sz_view` / `ff_wz_view` for runtime C-strings. When an underlying API needs a null-terminated string, make a temporary null-terminated copy internally.
- Use `wchar_t` (not `char16_t`) for wide strings, since every wide Win32/CRT API takes `wchar_t*`.
- Add a `static_assert` on `sizeof` for structs whose layout matters, following `value.c` and `string_builder.c`.
- Add new .c/.h files to both `ff.base.c.vcxproj` and `ff.base.c.vcxproj.filters`, and add public headers to `include/ff.base.c.h`.
- In `include/ff.base.c.h`, `pch.h` comes first, followed by one block per folder separated by a single blank line. Folders and the file names within each folder are in ordinal (ASCII) order, so `string.h` precedes `string_builder.h` and `dx12_resource.h` precedes `dx12_resource_state.h`. Every public header is listed; private headers (`pch.h` aside, anything named `*_internal.h`) never are. Each public header must include what it needs, so this order never has to satisfy dependencies.

#### Allocation failures and simplicity

- Assume valid CPU memory allocations succeed. Do not add allocation-result null checks, assertions, fallback paths, or failure propagation for growable arenas, `malloc`, `HeapAlloc`, or arena backing allocations. CPU out-of-memory recovery is outside this project's supported behavior; do not track findings triggered solely by failed CPU allocations in `BUGS.md`.
- Keep failures that are reasonably possible: GPU resource/heap creation, descriptor-ring exhaustion, and OS operations. Keep input validation, arithmetic/serialization limits, and fixed-capacity or virtual-reservation bounds. A reservation's `reserve_end` is fixed even though committed memory can grow.
- Arena allocation APIs can still reject invalid or overflowing sizes. Removing CPU OOM handling must not allow those rejections to reach `memcpy` or other pointer consumers. Validate size arithmetic before allocation/copy, as `ff_arena_realloc` does on its relocation path.
- Prefer straightforward code and existing helpers over speculative recovery machinery or generalized frameworks. Trace callers before deleting a check; distinguish initialization from mutation and readability improvements from measured performance gains.

#### Headers and includes

- `pch.h` is force-included everywhere and already provides `<stdint.h>`, `<stdbool.h>`, `<stdalign.h>`, `<stdio.h>`, `<stdlib.h>`, `<math.h>`, `<intrin.h>`, plus `<Windows.h>`, `<d3d12.h>`, and `<dxgi1_6.h>`. Don't re-include those in individual files.
- Headers start with `#pragma once` and no include guard.
- Prefer a forward `typedef struct ff_foo ff_foo;` over including another header, the way `arena.h` and `string.h` do for each other's types. Include only when a field's full layout is genuinely needed.
- `COBJMACROS` is defined, so COM interfaces are called through their C macros: `ID3D12Resource_Release(x)`, not `x->Release()` or `x->lpVtbl->Release(x)`.
- Cross-file `internal_ff_dx12_*` declarations belong in the private `dx12/dx12_internal.h`, with reset-related declarations grouped at the bottom. Include it explicitly in implementations that need it, never from public headers or `include/ff.base.c.h`. Tests exercising internals include it directly inside `extern "C"`. Public macro dependencies such as the `internal_ff_array_*` declarations remain in their public header.
- Factory-current checks, factory-stale simulation, residency-data clearing, deferred-work queries, sample-count fixing, and keep-alive queuing/flushing use the `internal_ff_dx12_*` APIs. Adapter-name formatting is private to `dx12_globals.c`; tests inspect the adapter description directly. `ff_dx12_prepare_render` remains the public preparation API.

#### Data structure conventions

- A pointer plus a count travels as `ff_span` (bytes), `ff_array_span`, or `ff_array_slice` from `span.h`. Don't invent a new pair of parameters when one of those fits.
- For a growable array, use the `ff_array_*` macros in `array.h` (`ff_array_init`, `ff_array_push`, `ff_array_count`). The array is arena-allocated and carries its own count and capacity in a header behind the pointer, so a plain `T*` is the array. Because `ff_array_push` can reallocate, never hold a second pointer into an array across a push.
- Return small POD structs by value rather than taking an out-param. C can't return arrays, so a fixed-size array typedef is not an acceptable substitute for a struct; array parameters also silently decay to pointers and lose their size. Use a struct with named fields whenever values are passed or returned, and reserve raw arrays for members *inside* a struct that are indexed rather than named (e.g. a 4x4 matrix as `float m[16]`).
- Give geometry and similar value types an explicit type suffix (`ff_point_float`, `ff_rect_int`) rather than overloading one name, since C has no overloading or templates.

#### Enums, tagged types, and polymorphism

- There is no vtable-based polymorphism. Where the old C++ code used a virtual base, embed a struct tagged with an enum and `switch` on the tag; `dx12_device_child.h` is the reference for this. Keep an `_count` member last in such enums.
- If an enum's order is load-bearing (for example, priority that must match teardown order), that is exactly the kind of non-obvious constraint a comment is allowed to record.

#### Arenas

- `ff_arena_declare_stack(name, size)` declares both the stack buffer and the arena in one step; prefer it to hand-rolling a buffer plus `ff_arena_init_external`.
- Use `ff_arena_alloc_type` / `ff_arena_realloc_type` instead of calling `ff_arena_alloc` with a manual `sizeof` and `alignof`.
- There is no per-allocation free. An arena is freed all at once, so the owner of the arena decides the lifetime of everything in it. Functions that return arena-allocated data must document which arena parameter it came from through the parameter name and ordering, not a comment.
- `ff_arena_init_external` with a zero growth-size argument selects default growth; it does not make the arena fixed-capacity.
- Reuse per-entry scratch with `ff_arena_mark` / `ff_arena_rewind` when nothing from the previous entry remains live. Keep stable storage before the marker, finish recursive calls before rewinding their paths, and allocate returned data in the caller's arena. `enumerate_dir` in `data/file.c` follows this pattern.

#### Data construction

- `ff_idict_init` measures the serialized block, allocates once, then writes to a fixed-capacity buffer. Preserve both passes, alignment/addition and serialized-field limits, the pre-write capacity guard, zeroed alignment gaps, and measured/emitted size equality. The private builder does not need a growable-buffer mode.
- Immutable blocks can start at only 8-byte alignment while their payloads require up to 64 bytes. Raw copying is safe when source and destination preserve the same alignment phase; embedding and standalone saving rebuild non-64-byte-aligned sources. Temporary mutable rebuilds borrow payload bytes, while public `ff_dict_init_from_idict` still deep-copies them. A null-data immutable child must emit a real empty header, not a zero-byte slice.
- String-builder insertion snapshots overlapping input before growth or shifting. Keep its stack-backed scratch arena separate from the builder's arena so snapshots do not prevent in-place growth or consume persistent storage; non-overlapping input needs no copy.
- Base64 decoding validates each quartet as it decodes; do not add a duplicate validation pass. Preserve alphabet, length, padding-placement, and output-bound checks. Invalid input returns an empty span and restores the output arena's pre-call marker.

#### Win32 and naming

- File and folder names are lower-case with underscores, grouped by area (`base/`, `data/`, `dx12/`, `windows/`). The `dx12/` files all carry a `dx12_` filename prefix and an `ff_dx12_` symbol prefix.
- Place a type by who can use it, not by what it is: generally useful types go in `base/` (e.g. `ff_point_float`, `ff_rect_float`), while types only the DX12 renderer will ever consume go in `dx12/` (e.g. `ff_color`, `ff_matrix`), even when they look like general-purpose math.
- Prefer the wide (`W`) Win32 entry points directly; there is no `TCHAR` usage.
- Win32 handles that must be released have an explicit `destroy` that tolerates a zeroed struct, so partially-constructed objects can always be torn down on the failure path.
- Main-window state version 2 stores the normal rectangle in screen coordinates; version 1 used workspace coordinates and is converted on load using the recorded monitor's work-area offset. Preserve monitor/DPI checks and restore the normal rectangle before re-maximizing after fullscreen.
- Window class registration can legitimately lose a race. Accept `ERROR_CLASS_ALREADY_EXISTS` only after checking the existing class's module, procedure, style, and extra-byte layout; do not treat arbitrary same-name classes as compatible.

Tests for this project live in `test/ff.test.unit.c/` and are C++ (MSVC CppUnitTest) wrapping the C headers via `extern "C"`. Base tests go in `base/` inside `namespace ff::test::base`; DX12 tests go in `dx12/` inside `namespace ff::test::dx12`. Use `TEST_CLASS` / `TEST_METHOD` and add new files to both `ff.test.unit.c.vcxproj` and its `.filters`.

Because the tests compile as C++, any public header has to be valid in both languages. `string.h` shows the pattern: `FF_SVL` has separate `__cplusplus` and C definitions because compound literals and designated initializers aren't spelled the same way in both. Keep new public headers free of C-only syntax in declarations, and if a macro must expand to an initializer, give it both forms.

`test/ff.test.unit.c/main.cpp` installs a module-wide `ff_assert_listener` that fails any test which trips an assert. That makes the `FF_ASSERT_*_RET*` guards unreachable from a test by default. To cover a guard, swap in a counting listener for the duration of one test (see `scoped_assert_counter` in `math_types_tests.cpp`) and restore the previous listener afterward. C++ is allowed in the tests, so an RAII type is the right tool there even though the library itself is C.

`FF_ASSERT_MSG` compiles to `((void)0)` outside `_DEBUG`, so no listener fires in Release and the assert count is always zero there. The surrounding `if (!(exp)) { ...; return val; }` of `FF_ASSERT_*_RET*` is *not* compiled out, so the early-out return still happens in both configurations. A test may always assert the returned value, but must guard any assert-count expectation on `_DEBUG` (see `scoped_assert_counter::expected_count`). Run the suite in Release as well as Debug, or this class of failure goes unnoticed.

When restoring a file after fault injection, do not use `Copy-Item` from a backup: it preserves the backup's older timestamp, so MSBuild considers the object up to date and silently links the *faulty* build. Set `LastWriteTime` to now after restoring, or the next test run reports failures that no longer exist in the source.

When the tests are C++ they can use a C++-only library as an independent oracle for hand-written C math — `math_types_tests.cpp` checks `ff_matrix` against DirectXMath. Keep the dependency in the test project only.

There is no `.sln`; build individual `.vcxproj` files with MSBuild. Warnings are errors, so a clean build produces no output. A unit test reported as "Skipped" with no result usually means the test host crashed rather than that the test was filtered out.

Do not run unit-test processes concurrently: some tests share application settings/log files. Use one combined filter for related classes and run Debug and Release sequentially.

#### dx12 thread ownership

The dx12 layer has **no synchronization on any device object** — no critical section, no `Interlocked`, no thread checks — because a single thread owns all of it. Preserve that; do not add a lock to make a call "thread safe."

The owner is the thread that called `ff_dx12_init`; initialization, rendering, and destruction must run on that same thread. Any new entry point that touches device state, waits on the GPU, or runs as part of the frame lifecycle should start with `FF_DX12_ASSERT_OWNER()`, which compiles out in release like any other assert.

Work arriving from another thread (window messages, most obviously) must not call into dx12 directly. It queues instead, via `ff_dx12_defer_resize_target` or `ff_dx12_defer_reset_device`, and the owning thread applies it with `ff_dx12_prepare_render` before acquiring command lists — never while recording. Preparation returns `false` if deferred work fails; otherwise it flushes keep-alive releases, retires/prunes shared memory allocators, and updates the video-memory budget. No matching end notification is needed. `internal_ff_dx12_flush_deferred` is the private lower-level queue flush. The single critical section in `dx12_globals.c` guards only that queue and is never held across a D3D call. Anything that holds a pointer into the queue must cancel its entry when it is destroyed, the way `ff_dx12_target_window_destroy` calls `ff_dx12_cancel_deferred_target`.

#### dx12 allocation and retirement

- Pacing modes belong to individual `ff_dx12_pacing` objects, not process-global state. Initialization takes an explicit mode; `ff_dx12_pacing_set_mode` takes the object pointer and resets mode-dependent measurements. Read the public `mode` field directly; no getter is needed. Window targets start aggressive and preserve their selected mode across resize/device reset. Change a live target's mode on the owner thread between frames; synthetic pacing tests need no DX12 initialization or global cleanup.
- Ring ranges retire by fence, not by explicit free; freeing a range balances its outstanding-allocation count. Preserve exhaustion behavior rather than blocking on reserved, unsignaled fence values. Grow CPU bookkeeping independently of GPU heaps and retain reusable metadata when recycling buffers.
- Keep-alive nodes must deep-copy fence values into their own arena because the source arena may immediately be destroyed. Clearing/recycling a fence set preserves its overflow pointer/capacity; refill recycled nodes in place rather than overwriting their reusable storage. Completed dependencies release immediately without allocating keep-alive storage.
- `ff_dx12_fence_values_complete` clears the set's count on success. For a non-mutating query, use the const-taking `ff_dx12_fence_value_array_complete` instead of copying the entire set. Preserve FIFO keep-alive processing and release resources before returning their memory ranges.
- Long-lived samplers use pinned shader-visible descriptor slots, not ring slots. Create samplers directly using those slots' CPU handles; no CPU staging allocation/copy is needed. Pinned slots survive device reset, but their descriptors must be recreated.
- Caller-created queues and memory allocators participate in device reset through device-child registration; preserve that registration and teardown ordering.
- Free-list insertion/removal uses overlapping `memmove`, preserving sorted/coalesced ranges. Re-fetch array pointers after resizing before moving entries.

#### Profile-only code and GPU markers

`PROFILE_APP` is defined for every configuration except Release (`build/cpp.targets`), so `#if PROFILE_APP` is the guard for debugging aids that should cost nothing in a shipping build. Use it for anything that only exists to be read by a tool.

PIX's `pix3.h` cannot be used here: it begins with `#error "Only C++ files can include pix3.h. C is not supported."` GPU markers instead use PIX's legacy format — `ID3D12GraphicsCommandList_BeginEvent(list, 0, wide_string, byte_count)`, where metadata `0` means "null-terminated wide string." PIX and RenderDoc both read it, and it needs nothing beyond `d3d12.h`. The WinPixEventRuntime package is referenced only so its DLL is deployed next to the exe for PIX timing captures — nothing links against it, so don't add a `#pragma comment(lib, ...)` or try to call its exports.

Be careful what you claim a marker test proves: **D3D12 does not validate marker blobs.** A wrong blob size is accepted silently and surfaces only as garbage in a capture, so no runtime test can catch a malformed blob. Test the name tables and the call plumbing, and say plainly in the test that blob contents are out of scope.

#### NuGet packages and the Agility SDK

Package versions live in `build/base.props` and are duplicated in each `packages.*.config`; change both together. For the Agility SDK that means three files — `D3D12AgilitySDK` and `D3D12AgilityVersion` in `base.props`, plus the `packages.*.config` for both `ff.base.c` and `ff.application`, which share the property. `D3D12AgilitySDK` becomes the `D3D12_AGILITY_SDK_VERSION_EXPORT` define and must match `D3D12_SDK_VERSION` in the package's `d3d12.h`, or the runtime rejects the redist and quietly uses the OS D3D12. A project that references a package needs the two `Import` lines after `Microsoft.Cpp.targets` plus the `EnsureNuGetPackageBuildImports` target, so a missing restore fails with a readable message.

There is no solution file, so restoring a `packages.config` project takes `/t:Restore /p:RestorePackagesConfig=true`; plain `/t:Restore` reports "nothing to do." The repo-root `nuget.config` sets `repositoryPath` to `packages` so restore lands where `PackagesRoot` expects it. Note that `nuget.org` is disabled in the machine-level NuGet config and packages come from a Microsoft proxy feed, so direct `api.nuget.org` requests fail while restore works fine.

**Referencing the Agility SDK package is not enough to use it.** The D3D12 runtime only loads the redistributable `D3D12Core.dll` if it finds `D3D12SDKVersion` and `D3D12SDKPath` exported from the *executable* (see `dx12_agility.c`); otherwise it silently falls back to `C:\windows\SYSTEM32`. Since `ff.base.c` is a static library, the linker drops any object file nothing references, so those exports need a real call from live code — `ff_dx12_init` logs the version for exactly that reason. Don't delete that log line.

When verifying this kind of thing, **check the loaded module path, not that the DLL was copied**. `$proc.Modules | Where ModuleName -match 'D3D12Core'` tells you the truth, including the real file version; the presence of the file next to the exe tells you nothing.

### ff.base2

The `ff.base2` project has strict constraints. When suggesting or generating code for any file under `source/ff.base2/`:

- The `ff.base2` project doesn't reference other "ff" projects in this solution; don't look at other projects for examples of what to do in `ff.base2`.
- Never use anything from the C++ `std` namespace. Do not suggest `std::string`, `std::vector`, `std::atomic`, `std::unique_ptr`, `<algorithm>`, `<memory>`, `<type_traits>`, etc. Do not include standard library headers that exist solely to provide `std::` types.
- The only C++ language features allowed are namespaces and enum classes (plus the narrow, POD-only function templates noted below for `ff::array`). Everything else should be plain C-style code or Win32 API usage.
- All data types must be plain old data (POD). Structs may contain member functions, but:
  - No constructors (including default, copy, or move constructors).
  - No destructors.
  - No operator overloads that imply non-POD semantics (assignment operators, etc.).
  - Use `init()` and `destroy()` member (or free) functions for lifetime management instead of constructors/destructors.
- Prefer Win32 intrinsics (`InterlockedIncrement`, etc.) over C++ standard equivalents.
- Prefer C types from stdint.h (`uint32_t`, `int64_t`, etc.) and `bool` over Win32 or C++ types. Only use Win32 types when necessary for API compatibility (e.g., `DWORD`, `HANDLE`).
- Use fixed-size C arrays or raw pointers rather than `std::array` / `std::vector`. For dynamic arrays, use the `ff::array` helpers in `array.h` (which are thin, POD-only wrappers over a type-erased core) rather than any C++ container types. Variables that use `ff::array` should have a `_a` suffix to the variable name. Otherwise they just look like pointers.
- Use `_snprintf_s` and similar CRT functions rather than `std::format` or C++ streams.
- Use C-style casts rather than C++ casts (`static_cast`, `reinterpret_cast`, etc.).
- `constexpr` is good for compile-time constants, but avoid `const` variables that require dynamic initialization.
- Avoid any C++ language features that imply non-POD semantics, such as templates, exceptions, RTTI, etc. Stick to plain C-style code with namespaces and enum classes for organization. Exception: the `ff::array` helpers in `array.h` use minimal function templates as thin, POD-only wrappers over a type-erased core (no metaprogramming, no non-POD semantics); hold any new template use to that same bar.
- Always use `this->` in member functions to access member variables, even when not strictly necessary, to maintain clarity and consistency with C-style code.
- Prefer `static` for internal-linkage globals (variables and functions in .cpp files) over anonymous namespaces to maintain a more C-like style and avoid extra indentation.
- Always use `ff::string_view` (or `ff::wstring_view`) for string parameters instead of null-terminated `const char*` / `const wchar_t*`. Never add API overloads that take raw null-terminated string pointers. Callers convert at the call site: use the `FF_SVL` / `FF_WSVL` macros for string literals (compile-time length, no runtime scan) and `ff::sz_view(...)` for runtime null-terminated C-strings. If an underlying API (e.g., a CRT function) genuinely requires a null-terminated string, make a temporary null-terminated copy internally rather than exposing a pointer-based parameter.
- Use `wchar_t` (not `char16_t`) for wide characters and strings. This layer is Windows-only and every wide Win32/CRT API takes `wchar_t*`, so `wchar_t` avoids casts at API boundaries. Use `L"..."` literals (via `FF_WSVL`) and `ff::wstring_view`.
- Do not use positional aggregate initializers that list values in braces or parentheses (e.g. `ff::span{ foo, bar }` or `ff::string_view(a, b)`). Instead, declare the variable and assign each named field explicitly (e.g. `ff::span name; name.data = foo; name.size = bar;`) so the field names are visible. Empty value-initialization like `Type{}` is fine.

When in doubt for `ff.base2`, write the code as if only C with namespaces and enum classes were available.
