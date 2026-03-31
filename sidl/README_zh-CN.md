# SIDL 子库（类 AIDL，适配 FlatBuffers）

本目录提供轻量 IDL 编译器（`sidlc.py`），在 **`ShmRpcService`** 与 **`ShmRpcProxy`** 之上生成 C++ 的 Stub / Proxy 代码。

对每个服务，`sidlc.py` 会读取 `import_fbs` 引入的 `.fbs` 表；当字段均为标量或字符串时，会在 **`*Proxy`** 上生成**强类型客户端辅助函数**（例如 `Echo(id, message, &ok, &out)`），而 **`*Buffer`** 系列方法仍保留原始 FlatBuffers 字节接口。

- **English documentation:** [README.md](README.md)

---

## 设计目标

- 类似 AIDL 的服务接口声明。
- 请求/响应类型为 FlatBuffers 类型（写作 `别名.类型`）。
- 生成的服务端 Stub 在构造时自动注册方法分发。
- 生成的客户端 Proxy 封装 **`call_remote`** / **`notify_remote`**。

## 当前支持的 MVP 语法

```sidl
package demo.echo;

import_fbs "echo.fbs" as echo;

channel "shmrpc.example.echo_smoke";

interface IEchoService {
  echo.EchoResp Echo(in echo.EchoReq req);
  oneway void Notify(in echo.NotifyReq req);
}
```

可选的 **`channel "…";`**（写在 **`interface`** 之前任意位置）用于设置 IPC 通道名。若省略，默认值为 **`shmrpc.<package>`**（例如 `shmrpc.demo.echo`）。生成器会在服务命名空间内输出 **`inline constexpr const char* kChannelName = "…";`**，供 **`ShmRpcService`** / **`ShmRpcProxy`** 使用。

## 约束（MVP）

**兼容旧 SIDL 的「单参数」写法（Legacy）：**

- 每个方法**恰好一个**参数，且方向只能是 **`in`**。
- 非 `oneway`：返回值必须为非 `void` 的 **`别名.类型`**。
- `oneway`：必须 **`void`**。

**多参数 / `out` / `inout`（聚合表 Aggregate）：**

- 同一方法里出现的所有 **`别名.类型`** 必须属于**同一** `import_fbs` 命名空间。
- **`oneway`：** 只允许 **`in`** 参数（可多个）；不能有 **`out`** / **`inout`**。
- **非 `oneway`：** 若返回 **`void`**，则至少要有 **`out`** 或 **`inout`**；否则返回 **`别名.类型`**。
- 参数方向：**`in`**、**`out`**、**`inout`**（`inout` 在请求中带当前值，在响应中带更新后的值）。

在导入的 **`.fbs`** 中需定义与 SIDL 一致的聚合表（表名与字段顺序见英文 `README.md` 或下述命名）：

- **请求根类型：** **`<接口名>_<方法名>_Request`** — 按 SIDL 顺序为每个 **`in`**、**`inout`** 各一字段（字段名、类型与 SIDL 一致）。
- **响应根类型（非 oneway）：** **`<接口名>_<方法名>_Response`** — 若返回值非 `void`，**第一个**字段名为 **`result`**，类型为返回值；再按 SIDL 顺序为每个 **`out`**、**`inout`** 各一字段。

生成代码会以这两个表作为 **`register_method`** / **`*Buffer`** 的请求与响应根类型。

## 回调与多接口（服务端 → 客户端）

- 回调在**客户端**侧的 **`ShmRpcProxy`** 上通过 **`register_oneway_method`** / **`register_method`** 注册；服务端在 **`ShmRpcService::set_on_session_connected`** 中保存 **`shmipc_session_t*`**，再调用 **`notify_remote(session, …)`**（或 **`call_remote(session, …)`**）将消息发到该会话。
- 若同一进程内需要**两个** **`.sidl`**（例如工作接口与回调接口），请使用**不同 `package`**，以免两个 **`*.gen.hpp`** 在同一命名空间内重复定义 **`kChannelName`**；两个文件中的 **`channel "…"`** 字符串保持一致即可共用同一 IPC 通道。
- 完整示例：**`examples/callback_smoke_main.cpp`**；总览见仓库根目录 **[README_zh-CN.md](../README_zh-CN.md)**。

## FlatBuffers 构造（`Create*` / `Create*Direct`）

**`sidlc.py`** 在生成请求/响应打包代码时，若表中含 **`string`** 等需间接写入的字段，会选用 flatc 的 **`Create*Direct`** 风格；否则使用 **`Create*`**。手写与生成代码混用时，请以 **`include/*_generated.h`** 中 flatc 输出为准，避免构造器不匹配。

## 仓库内布局

- **`rpc/*.sidl`** 与 **`rpc/*.fbs`** — RPC 接口与 FlatBuffers schema 源文件。
- 每次构建在 **`SHMRPC_GENERATE_RPC_IDL` 为 `ON`** 时，根目录 **`CMakeLists.txt`** 会运行 **`sidlc`** 与 **`flatc`**，并写入 **`include/`**：
  - `IEchoService.gen.hpp`、`echo_generated.h`
  - `IMyService.gen.hpp`、`my_service_generated.h`

手动生成：

```bash
python3 sidl/sidlc.py rpc/echo.sidl --cpp-out include
flatc --cpp -o include rpc/echo.fbs
```

## 可复用的 CMake API（外部 `.sidl` + `.fbs`）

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

默认：`**gen.hpp` 与 `*_generated.h` 都直接写在 **`OUT_DIR`** 下。

可选：传入 **`NESTED_OUTPUT_DIRS`**，改为使用 **`OUT_DIR/sidl/`** 与 **`OUT_DIR/flatbuffers/`**。

### 自带的 flatc 回退

`shmrpc_generate_sidl()` 按以下顺序解析 **`flatc`**：

1. 参数 **`FLATC_EXECUTABLE`**
2. 系统 **`PATH`** 中的 **`flatc`**
3. 仓库内 Linux 二进制：**`tools/flatc/linux/flatc`**（或 **`flatc.exe`**）

## 生成类说明

- **`IEchoService` / `IMyService`** — 纯虚服务接口。
- **`kChannelName`** — 来自 SIDL 的通道字符串常量（见上文 **`channel`**）。
- **`*Stub`** — 在构造函数内向 **`ShmRpcService`** 注册 RPC 处理器（无单独 **`bind()`**）；当你自行管理 **`ShmRpcService`** 时使用。
- **`*ClientStub`** — 与 **`*Stub`** 相同的方法表，但注册在 **`ShmRpcProxy`** 上；在「本进程作为被调用方、从对端收到 RPC」时使用（例如服务端通过 **`notify_remote(session, …)`** 推送到客户端的回调）。实现 **`IMyService`** 后构造 **`IMyServiceClientStub(rpc, impl)`** 即可，无需手写 **`register_*`** 与方法名字符串。
- **`listen_<接口名>`** — 仅当接口**只有一条 `oneway` 方法**时生成；参数为 **`std::function<void(const 请求类型&)>`**，在客户端直接传 lambda 即可，无需 **`ICallback` / `*ClientStub`**（见 **`listen_ICallback`**）。
- **`notify_<接口>_<方法>(ShmRpcService&, shmipc_session_t*, …)`** — 当该 oneway 请求在 **`.fbs` 里可做强类型打包**（标量/字符串字段）时生成；服务端向已连接会话推送时用，无需手写 FlatBuffers 与方法字符串（见 **`notify_ICallback_OnProgress`**）。
- **`*Host`** — 仅 **`MyInterface& impl`**：内部持有 **`ShmRpcService`** + **`*Stub`**，使用 **`kChannelName`**；构造函数调用 **`ShmRpcService::start()`**（失败时抛出 **`std::runtime_error`**）；析构通过 **`ShmRpcService`** 析构 / **`stop()`** 停止。仅在需要原始 **`ShmRpcService`** 时使用 **`transport()`**。
- **`*Proxy`** — 默认构造或 **`explicit *Proxy(bool debug)`** 会在 **`kChannelName`** 上持有 **`ShmRpcProxy`**，在构造函数中 **`start()`**（失败则抛异常），析构时停止。 **`explicit *Proxy(ShmRpcProxy&)`** 不启动传输 —— 你必须自己对共享的客户端调用 **`start()`**。
