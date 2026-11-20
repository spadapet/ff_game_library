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

## ff.base.c arena ownership
Instance-bucket, DX12-heap, CPU/static-buffer, palette-data, and resource-cache initializers take `storage_arena` directly. A non-null arena is borrowed: it must outlive the object and its returned data, and must not be reset or rewound while that data is live. Destruction does not reclaim borrowed allocations. Passing null selects standalone owned-arena storage backed by the process heap. GPU-only buffers need no CPU-storage arena. Fence-value initialization also takes a nullable arena, but null selects inline-only storage rather than creating an owned arena.

Draw devices share their arena with instance buckets and static-geometry CPU copies. Command-cache recording waits share the resource-tracker arena; submission copies the waits to separate scratch storage before trackers reset. Resource and resource-tracker arenas use the process heap as backing, but retain independent allocation, reset, and destruction lifetimes.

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
