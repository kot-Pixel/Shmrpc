# SIDL Sub-Library (AIDL-style, FlatBuffers-friendly)

- **Chinese documentation:** [README_zh-CN.md](README_zh-CN.md)

This sub-library provides a minimal IDL compiler (`sidlc.py`) that generates
C++ Stub/Proxy code on top of `ShmRpcService` and `ShmRpcProxy`.

For each service, `sidlc.py` reads the imported `.fbs` tables and, when all fields are scalars or strings, emits **typed client helpers** on `*Proxy` (e.g. `Echo(id, message, &ok, &out)`), while **`*Buffer`** methods keep the raw FlatBuffers byte API.

## Goals

- AIDL-like service interface declarations.
- Request/response types are FlatBuffers types (`alias.Type`).
- Generated server stub auto-registers method dispatch.
- Generated client proxy wraps `call_remote` / `notify_remote`.

## Supported MVP Syntax

```sidl
package demo.echo;

import_fbs "echo.fbs" as echo;

channel "shmrpc.example.echo_smoke";

interface IEchoService {
  echo.EchoResp Echo(in echo.EchoReq req);
  oneway void Notify(in echo.NotifyReq req);
}
```

Optional `channel "…";` (anywhere before `interface`) sets the IPC channel name. If omitted, the default is `shmrpc.<package>` (e.g. `shmrpc.demo.echo`). The generator emits `inline constexpr const char* kChannelName = "…";` in the service namespace for use with `ShmRpcService` / `ShmRpcProxy`.

## Constraints (MVP)

**Legacy methods** (backwards compatible with older SIDL):

- Exactly **one** parameter, direction **`in`** only.
- Non-oneway: must return a non-void `alias.Type`.
- Oneway: must return `void`.

**Aggregate methods** (multiple parameters and/or `out` / `inout`):

- Every type (`alias.Type`) in a method must use the **same** import alias (same FlatBuffers namespace).
- **Oneway:** only `in` parameters (one or more); no `out` / `inout`.
- **Non-oneway:** return `void` only if there is at least one `out` or `inout`; otherwise return `alias.Type`.
- Parameter directions: `in`, `out`, `inout` (see below).

You must declare matching **aggregate tables** in an imported `.fbs` (same namespace as your types), named:

- **Request root:** `<InterfaceName>_<MethodName>_Request` — one field per `in` and `inout` parameter, **in SIDL declaration order** (field name and table type must match).
- **Response root** (non-oneway): `<InterfaceName>_<MethodName>_Response` — if the method returns non-void, the **first** field must be `result` with that return type; then one field per `out` and `inout` parameter, **in SIDL declaration order**.

The generated C++ API uses these aggregate tables as the request/response roots for `register_method` / `*Buffer`.

## Callbacks and multiple interfaces (server → client)

- Register callback handlers on the **client** `ShmRpcProxy` via `register_oneway_method` / `register_method`. On the server, capture `shmipc_session_t*` in `ShmRpcService::set_on_session_connected`, then `notify_remote(session, …)` or `call_remote(session, …)` toward that session.
- If you need **two** `.sidl` files in one binary (e.g. work service + callback interface), use **different `package`** values so two `*.gen.hpp` files do not both define `kChannelName` in the same namespace; keep the **`channel "…"`** string identical to share one IPC channel.
- Walkthrough: **`examples/callback_smoke_main.cpp`**; overview: **[README.md](../README.md)** at repo root.

## FlatBuffers builders (`Create*` / `Create*Direct`)

When emitting pack/unpack code, `sidlc.py` picks `Create*` vs `Create*Direct`-style helpers depending on whether the aggregate table has indirect fields such as `string`. If you hand-write packing code, match **`include/*_generated.h`** from `flatc`.

Example `.fbs` (namespace `md`, interface `IMultiDemoService`, method `Combine`):

```fbs
table IMultiDemoService_Combine_Request { a:A; b:B; c:C; }
table IMultiDemoService_Combine_Response { result:MultiResp; c:C; d:D; }
```

matching:

```sidl
md.MultiResp Combine(in md.A a, in md.B b, inout md.C c, out md.D d);
```

## Project layout

- `rpc/*.sidl` and `rpc/*.fbs` — RPC interface and FlatBuffers schema sources.
- On each build (when `SHMRPC_GENERATE_RPC_IDL` is `ON`), the root `CMakeLists.txt`
  runs `sidlc` + `flatc` and writes into **`include/`**:
  - `IEchoService.gen.hpp`, `echo_generated.h`
  - `IMyService.gen.hpp`, `my_service_generated.h`

Manual generation:

```bash
python3 sidl/sidlc.py rpc/echo.sidl --cpp-out include
flatc --cpp -o include rpc/echo.fbs
```

## Reusable CMake API (for external `.sidl` + `.fbs`)

```cmake
include("${SHMRPC_ROOT}/sidl/ShmRpcSidl.cmake")

shmrpc_generate_sidl(
    TARGET_NAME my_service_codegen
    SIDL_FILE "${CMAKE_SOURCE_DIR}/idl/my_service.sidl"
    OUTPUT_HPP "IMyService.gen.hpp"
    OUT_DIR "${CMAKE_BINARY_DIR}/generated"
    FBS_FILES "${CMAKE_SOURCE_DIR}/idl/my_service.fbs"
)
```

Default: both `*.gen.hpp` and `*_generated.h` are written directly under `OUT_DIR`.

Optional: pass `NESTED_OUTPUT_DIRS` to use `OUT_DIR/sidl/` and `OUT_DIR/flatbuffers/` instead.

### Bundled flatc fallback

`shmrpc_generate_sidl()` resolves `flatc` in this order:

1. `FLATC_EXECUTABLE` argument
2. system `flatc` from `PATH`
3. bundled Linux binary at `tools/flatc/linux/flatc` (or `flatc.exe`)

## Generated Classes

- `IEchoService` / `IMyService` (pure virtual service interface)
- `kChannelName` — string constant from SIDL (see `channel` above)
- `*Stub` — registers RPC handlers on `ShmRpcService` in its constructor (no separate `bind()`); use when you manage `ShmRpcService` yourself
- `*ClientStub` — same dispatch table as `*Stub`, but registers on `ShmRpcProxy` — use when **this** process **receives** RPCs on the client transport (e.g. server-initiated callbacks). Implement the interface and construct `IMyServiceClientStub(rpc, impl)` instead of hand-writing `register_*` and method name strings.
- `listen_<Interface>` — emitted only when the interface has **a single `oneway` method**; takes `std::function<void(const RequestType&)>`, so you can pass a lambda on the client without `*ClientStub` / full interface impl (see `listen_ICallback`).
- `notify_<Interface>_<Method>(ShmRpcService&, shmipc_session_t*, …)` — emitted when the same oneway request is **typed** (scalar/string fields in `.fbs`); use on the server to push to a client session without hand-building FlatBuffers or method strings (see `notify_ICallback_OnProgress`).
- `*Host` — **`MyInterface& impl` only**: owns `ShmRpcService` + `*Stub`, uses `kChannelName`; constructor calls `ShmRpcService::start()` (throws `std::runtime_error` on failure); destructor stops via `ShmRpcService::~` / `stop()`. Use `transport()` only if you need the raw `ShmRpcService`.
- `*Proxy` — default / `explicit *Proxy(bool debug)` own a `ShmRpcProxy` on `kChannelName`, call `start()` in the constructor (throws on failure), stop in the destructor. `explicit *Proxy(ShmRpcProxy&)` does not start the transport — you must `start()` the shared client yourself.
