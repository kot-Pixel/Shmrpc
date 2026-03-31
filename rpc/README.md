Place `.sidl` service definitions and `.fbs` FlatBuffers schemas here.

Each `.sidl` may declare `channel "…";` before `interface` so generated code exposes `kChannelName` and the client proxy can use the same name without hardcoding strings. If omitted, the default channel is `shmrpc.<package>`.

The root `CMakeLists.txt` generates C++ headers into `include/` on each build
(`SHMRPC_GENERATE_RPC_IDL` defaults to `ON`).

To regenerate SIDL headers manually (same as CMake `shmrpc_gen_*` targets), from the repo root:

```bash
python3 tools/regen_sidl_headers.py
```

Or a single service:

```bash
python3 sidl/sidlc.py rpc/echo.sidl --cpp-out include
```

**Install** (after configuring and building `Shmrpc`):

```bash
cmake --build build
cmake --install build --prefix /path/to/prefix
```

Libraries go under `<prefix>/lib`, public headers under `<prefix>/include/` (same flat layout as the repo `include/` tree, including generated `*.gen.hpp` / `*_generated.h`).
Link the final binary with **`libShmrpc` only** (plus `pthread` on Linux).  
The shared-memory transport implementation lives under **`transport/`** (C API `shmipc`); it is compiled into `libShmrpc` and there is no separate `libshmipc` in this project.

**Multi-client:** `ShmRpcService` keeps a set of connected `shmipc_session_t*`; inbound RPC replies still use the session from the receive path. For server-initiated RPC, use `call_remote(session, …)` / `notify_remote(session, …)` with a session you obtained from `set_on_session_connected` (or any code path that still holds that pointer). `session_count()` is the number of live sessions.
