# Shmrpc

**Shmrpc** is a C++17 library for RPC over **shared-memory IPC** on the same machine. It embeds the **shmipc** transport (no separate `libshmipc` by default), uses **FlatBuffers** for payloads, and provides **`ShmRpcService`** / **`ShmRpcProxy`** plus optional **SIDL** (`sidl/sidlc.py`) to generate typed service stubs.

**Chinese:** [README_zh-CN.md](README_zh-CN.md)

---

## Features

| Area | What you get |
|------|----------------|
| **RPC** | Client→server unary RPC and oneway calls; server can **`call_remote`** to a connected client session. |
| **Wire** | Envelope in **`rpc/rpc.fbs`**: `REQUEST` / `RESPONSE`, **`RpcStatus`**, optional **`error_message`**. |
| **Payloads** | FlatBuffers tables; method names are strings, e.g. **`InterfaceName.MethodName`**. |
| **Transport** | Embedded shmipc; send path uses write buffers; receive can use **`on_data_zc`** for zero-copy on single-slice messages. |
| **SIDL** | Optional AIDL-style **`.sidl`** → **`*.gen.hpp`**: **Host** / **Stub** / **Proxy**, **`kChannelName`**. Supports **legacy** (single `in` param) and **aggregate** (multiple params, **`in`** / **`out`** / **`inout`**). |
| **Build** | Static library **`libShmrpc`**, **PIC**; CMake + optional **CTest** (`SHMRPC_BUILD_TESTS`). |

---

## Requirements

- **CMake** ≥ 3.14  
- **C++17** (GCC, Clang, MSVC with suitable flags)  
- **Python 3** when SIDL / codegen is enabled  
- **pthread** on non-Android Unix (linked by the target)  
- **`flatc`** when generating from **`.fbs`** (CMake can use a bundled Linux `flatc` if configured; see **`sidl/README.md`**)

---

## Build, test, and install

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j
```

### CMake options

| Option | Default | Meaning |
|--------|---------|---------|
| `SHMRPC_ENABLE_SIDL` | `ON` | SIDL + FlatBuffers codegen into **`include/`** |
| `SHMRPC_GENERATE_RPC_IDL` | `ON` | Regenerate from **`rpc/*.sidl`** / **`rpc/*.fbs`** on each build |
| `SHMRPC_BUILD_EXAMPLES` | `ON` | Build **`shmrpc_echo_smoke`**, **`shmrpc_callback_smoke`** |
| `SHMRPC_BUILD_TESTS` | `ON` (non-Android) | Build **`shmrpc_rpc_*_integration`** and register **CTest** |

To avoid regenerating on every build, set **`SHMRPC_GENERATE_RPC_IDL`** to **`OFF`** and commit generated headers, or run **`sidlc`** / **`flatc`** manually when schemas change.

### Tests (**CTest**)

**CTest** is CMake’s test runner: it executes programs registered with **`add_test`** and treats exit code **0** as pass.

```bash
cmake --build build -j
ctest --test-dir build
# Filter: ctest --test-dir build -R 'rpc_|sidlc_'
```

| Test | What it does |
|------|----------------|
| **`sidlc_codegen_smoke`** | Python: runs **`sidlc.py`** on checked-in **`.sidl`** files, checks generated **`*.gen.hpp`**. |
| **`rpc_echo_integration`** | C++: real shmipc + **legacy** SIDL (`IEchoService`). |
| **`rpc_aggregate_integration`** | C++: real shmipc + **aggregate** SIDL (`IMultiDemoService` / **`multi_demo`**). |
| **`rpc_callback_integration`** | C++: **`listen_ICallback`** + **`notify_ICallback_OnProgress`** + **`IWorkService`** (see **`examples/callback_smoke_main.cpp`**). |

### Install

```bash
cmake --install build --prefix /your/prefix
```

Installs **`libShmrpc`**, headers under **`include/`** (including **`flatbuffers/`**, **`shmipc/`**, generated **`*_generated.h`**, **`*.gen.hpp`**). Consumers add the install **`include`** and link **`Shmrpc`** (+ **pthread** on Linux).

---

## Quick start (examples)

| Binary | What it demonstrates |
|--------|----------------------|
| **`shmrpc_echo_smoke`** | Legacy SIDL: **`IEchoService`** **`Echo`** / **`Notify`** |
| **`shmrpc_callback_smoke`** | Server → client: **`IWorkService.DoWork`** triggers **`notify_remote`** to **`ICallback.OnProgress`** |

```bash
./build/shmrpc_echo_smoke
# Expected: shmrpc_echo_smoke: OK

./build/shmrpc_callback_smoke
# Expected: shmrpc_callback_smoke: OK
```

- **Echo:** **`examples/echo_smoke_main.cpp`**, **`include/IEchoService.gen.hpp`** (**`IEchoServiceHost`** / **`IEchoServiceProxy`**).  
- **Callbacks:** **`examples/callback_smoke_main.cpp`**, **`rpc/ICallback.sidl`**, **`rpc/IWorkService.sidl`**, **`rpc/callback_demo.fbs`**.

---

## SIDL (Service IDL)

**SIDL** describes service interfaces; payload types come from **`import_fbs "…​.fbs"`**. **`sidlc.py`** emits C++ that registers methods on **`ShmRpcService`** / calls **`ShmRpcProxy`**, and defines **`kChannelName`** (from optional **`channel "…"`**; default **`shmrpc.<package>`**).

### File structure

| Construct | Role |
|-----------|------|
| **`package a.b.c;`** | Logical namespace (and default channel if **`channel`** is omitted). |
| **`import_fbs "path.fbs" as alias;`** | Types are **`alias.TableName`**. Path is relative to the **`.sidl`** file. |
| **`channel "name";`** | Optional. IPC channel string for **`kChannelName`**. |
| **`interface IMyService { … }`** | One interface per **`.sidl`** file. |

### Legacy methods (single `in`, same as early SIDL)

- **Unary:** one **`in`** parameter; return a non-void **`alias.Type`**.  
- **Oneway:** one **`in`** parameter; **`void`** return.  
- Generated C++ uses the request table type as the unary request root and the return type as the response root (see **`rpc/echo.sidl`**).

### Aggregate methods (`in` / `out` / `inout`, multiple params)

In **`.sidl`** you can write directions such as **`in`**, **`out`**, **`inout`** (see **`sidl/README.md`**). The **generated C++ API** does not use AIDL-style separate reference parameters per direction; it uses **one request table** and **one response table** per method:

- **`<InterfaceName>_<MethodName>_Request`**: fields for each **`in`** and **`inout`** (in SIDL order).  
- **`<InterfaceName>_<MethodName>_Response`**: optional first field **`result`** if the method returns non-void; then fields for each **`out`** and **`inout`** (in SIDL order).

You declare these tables in the imported **`.fbs`**. Reference: **`rpc/multi_demo.sidl`** + **`rpc/multi_demo.fbs`**.

**Rules:** all **`alias.Type`** names in one method must share the same import alias; oneway allows only **`in`**; non-oneway **`void`** return requires at least one **`out`** or **`inout`**. Typed **`Proxy`** helpers (scalar/string unpacking) apply only to **legacy** unary methods where **`sidlc`** can map tables; otherwise use **`*Buffer`**.

### Wire method names

Low-level **`call_remote` / `register_method`** use **`"InterfaceName.MethodName"`** (e.g. **`"IEchoService.Echo"`**).

### Server → client (callback-style)

To mirror **AIDL “pass a callback interface”**:

1. Declare a **second** SIDL interface for callbacks (e.g. **`ICallback`** with **`oneway void OnProgress(...)`**) in its own **`.sidl`** file. Use the **same `channel "…"`** string as the main service so both sides share one shmipc connection.
2. **Client:** **`listen_ICallback(rpc, std::function<…>)`** — generated when the callback interface has a **single oneway** method; pass a lambda (no **`register_oneway_method`** / method string). Alternatively **`ICallbackClientStub`** + **`ICallback`**, or raw **`register_*`**.
3. **Server:** **`set_on_session_connected`** stores **`shmipc_session_t*`**, then **`notify_ICallback_OnProgress(svc, session, …)`** — generated when the request is **typed** in `.fbs` — or **`notify_remote(session, …)`** / **`call_remote(session, …)`** by hand.

Use **different `package` names** per **`.sidl`** file so two generated headers do not both define **`kChannelName`** in the same namespace (see **`rpc/ICallback.sidl`** vs **`rpc/IWorkService.sidl`**). Full walkthrough: **`examples/callback_smoke_main.cpp`**.

### Codegen workflow

1. Edit **`rpc/*.fbs`** and **`rpc/*.sidl`**.  
2. Build (or run **`sidlc`** + **`flatc`** manually) so **`include/`** contains **`IMyService.gen.hpp`** and **`…​_generated.h`**.  
3. Implement **`IMyService`**; use **`IMyServiceHost`** (owns transport + stub) or **`IMyServiceStub`** (your **`ShmRpcService`**). Client: **`IMyServiceProxy`**.

**Manual example:**

```bash
python3 sidl/sidlc.py rpc/echo.sidl --cpp-out include
flatc --cpp -o include rpc/echo.fbs
```

External projects: **`shmrpc_generate_sidl()`** in **`sidl/ShmRpcSidl.cmake`** (see **`sidl/README.md`**).

---

## Usage overview

### Typical flows

**1) Client → server (default)**  
Use generated **`IMyServiceHost`** (server) and **`IMyServiceProxy`** (client) with matching **`kChannelName`**. Implement **`IMyService`**; call through typed helpers or **`*Buffer`** on the client.

**2) Server → client (callbacks / reverse RPC)**  
Prefer generated **`listen_ICallback(rpc, …)`** on the client and **`notify_ICallback_OnProgress(svc, session, …)`** on the server when available; otherwise **`register_*`** on **`ShmRpcProxy`** and **`notify_remote` / `call_remote(session, …)`** on the service. **`set_on_session_connected`** still supplies **`shmipc_session_t*`**.  
If callbacks live in a **second** **`.sidl`**, use a **different `package`** per file so two **`*.gen.hpp`** files do not both define **`kChannelName`** in the same namespace; keep the **`channel "…"`** string identical. Walkthrough: **`examples/callback_smoke_main.cpp`**. CTest: **`rpc_callback_integration`**.

**3) Raw API only (no SIDL)**  
Use **`ShmRpcService`** / **`ShmRpcProxy`** **`register_*`** and **`call_remote`** / **`notify_remote`** with your own method strings and FlatBuffers roots.

### Examples vs CTest

| Example source | Build target | CTest (`SHMRPC_BUILD_TESTS=ON`) |
|----------------|--------------|----------------------------------|
| **`examples/echo_smoke_main.cpp`** | **`shmrpc_echo_smoke`** | **`rpc_echo_integration`** |
| **`examples/callback_smoke_main.cpp`** | **`shmrpc_callback_smoke`** | **`rpc_callback_integration`** |
| (**`rpc/multi_demo.*`**, no standalone binary) | — | **`rpc_aggregate_integration`** |

### Low-level API: `ShmRpcService` and `ShmRpcProxy`

- **`start()`** / **`stop()`** — attach to a **channel name**.  
- **`register_method<Req, Resp>(name, handler)`** — unary; handler gets verified **`Req*`**, returns **`Offset<Resp>`** (register on the side that **receives** incoming RPCs).  
- **`register_oneway_method<Req>(name, handler)`** — no response.  
- **`call_remote`** — blocking wait with default timeout (~**3 s**, see **`src/ShmRpcUnaryCall.hpp`**).  
- **`notify_remote`** — send only.  
- **`ShmRpcService::call_remote(session, …)`** / **`notify_remote(session, …)`** — target a **specific connected session** (server → client).  
- **`last_rpc_status()`** / **`last_rpc_error_message()`** — last completion on **this** object (see below).

```cpp
ShmRpcProxy rpc("my.channel", false);
if (!rpc.start()) { /* … */ }
flatbuffers::FlatBufferBuilder fbb;
auto req = myns::CreateMyReq(fbb, fbb.CreateString("hello"));
fbb.Finish(req);
std::unique_ptr<uint8_t[]> resp; size_t n = 0;
if (!rpc.call_remote("MyService.MyMethod", fbb.GetBufferPointer(), fbb.GetSize(), resp, n)) {
    /* e.g. rpc.last_rpc_status() == CALL_TIMEOUT, UNKNOWN_METHOD, … */
}
```

**Server:** **`set_on_session_connected`** to obtain **`shmipc_session_t*`**, then **`call_remote(session, …)`** / **`notify_remote(session, …)`** toward that client.

### High-level API (SIDL)

See [SIDL](#sidl-service-idl). **Stub / Host / Proxy**: **`sidl/README.md`**. Envelope schema: **`rpc/README.md`**.

### Wire format and errors

- Regenerate **`include/rpc_generated.h`** from **`rpc/rpc.fbs`** with a compatible **`flatc`**; use **`tools/sync_fb_generated_version.py`** if needed.  
- **`RpcStatus`**: **`OK`**, **`UNKNOWN_METHOD`**, **`INVALID_REQUEST`**, **`HANDLER_ERROR`**, **`TRANSPORT_SEND_FAILED`**. **`CALL_TIMEOUT`** is **client-side only** in **`last_rpc_status`** (not sent on the wire).  
- Optional **`error_message`** on failure.

---

## Transport notes

- Transport is **compiled into `Shmrpc`** (`TRANSPORT_EMBEDDED_IN_SHMRPC`), not a separate **`libshmipc`**.  
- Receive: zero-copy **`shmipc_buf_t`** where possible; release after your handler returns. Oversized messages may be assembled into a contiguous buffer.  
- Send: **`session_send_flatbuffer`** / **`client_send_flatbuffer`**.  
- Default client config: **`SHMIPC_CONFIG_LOW_FREQ`** in **`ShmRpcProxy::start()`**; tune via **`shmipc_client_set_config`** / server APIs (**`transport/include/shmipc/shmipc.h`**).

---

## Threading and status

- Callbacks run on **shmipc** threads; guard shared state.  
- **`last_rpc_status()`** is **per object** and can be **overwritten** by concurrent **`call_remote`** from multiple threads.  
- **`set_debug(true)`** logs some failures to **stderr**.

---

## Repository layout

| Path | Role |
|------|------|
| **`include/`** | Public API, bundled FlatBuffers, generated **`*.gen.hpp`**, **`*_generated.h`** |
| **`src/`** | **`ShmRpcService`**, **`ShmRpcProxy`**, IPC send, internal headers |
| **`rpc/`** | **`rpc.fbs`**, **`*.sidl`**, per-service **`.fbs`** (e.g. **`echo.fbs`**, **`multi_demo.fbs`**) |
| **`sidl/`** | **`sidlc.py`**, **`ShmRpcSidl.cmake`**, **`README*.md`** |
| **`transport/`** | shmipc sources and docs |
| **`examples/`** | **`echo_smoke_main.cpp`**, **`callback_smoke_main.cpp`** |
| **`tests/`** | **`rpc_*_integration.cpp`**, **`test_sidlc_codegen.py`** (CTest) |
| **`tools/`** | e.g. FlatBuffers version sync |

---

## Related documentation

- **`transport/README.md`** — shmipc  
- **`sidl/README.md`** / **`sidl/README_zh-CN.md`** — SIDL details  
- **`rpc/README.md`** — RPC schema notes  

---

## License

See your project’s license file if present; this README does not assert a license by itself.
