# Shmrpc

**Shmrpc** 是面向本机 **共享内存 IPC** 的 **C++17** RPC 库。默认将 **shmipc** 传输层 **静态嵌入** 本库（不单独生成 `libshmipc`），载荷使用 **FlatBuffers**，运行时提供 **`ShmRpcService`（服务端）** 与 **`ShmRpcProxy`（客户端）**；可选用 **SIDL**（`sidl/sidlc.py`）生成带类型的 **`*.gen.hpp`**。

**English:** [README.md](README.md)

---

## 功能概览

| 方面 | 说明 |
|------|------|
| **RPC** | 客户端调用服务端；服务端可对已连接会话 **`call_remote`** 调回客户端。 |
| **链路与载荷** | 信封见 **`rpc/rpc.fbs`**（`REQUEST` / `RESPONSE`、**`RpcStatus`**、可选 **`error_message`**）；业务载荷为 FlatBuffers 表；方法名为字符串 **`接口名.方法名`**。 |
| **传输** | shmipc 编译进 **`Shmrpc`**；发送走写缓冲；接收可 **`on_data_zc`** 零拷贝（单 slice 等场景）。 |
| **SIDL** | 可选 **`.sidl`** → **`*.gen.hpp`**，含 **Host / Stub / Proxy**、**`kChannelName`**。支持 **Legacy**（单 **`in`**）与 **Aggregate**（多参数、**`in` / `out` / `inout`**）。 |
| **构建** | 静态库 **`libShmrpc`**，开启 **PIC**；CMake，可选 **CTest**（**`SHMRPC_BUILD_TESTS`**）。 |

---

## 环境要求

- **CMake** ≥ 3.14  
- **C++17** 编译器（GCC、Clang、MSVC 等）  
- 启用 SIDL / 生成时需要 **Python 3**  
- 非 Android 的 Unix 需要 **pthread**（目标已链接）  
- 从 **`.fbs`** 生成 C++ 头需要 **`flatc`**（CMake 可选用自带 Linux **`flatc`**，见 **`sidl/README_zh-CN.md`**）

---

## 编译、测试与安装

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j
```

### CMake 选项

| 选项 | 默认 | 含义 |
|------|------|------|
| `SHMRPC_ENABLE_SIDL` | `ON` | 在 **`include/`** 下做 SIDL / FlatBuffers 生成 |
| `SHMRPC_GENERATE_RPC_IDL` | `ON` | 每次构建根据 **`rpc/*.sidl`**、**`rpc/*.fbs`** 重新生成 |
| `SHMRPC_BUILD_EXAMPLES` | `ON` | 编译示例：**`shmrpc_echo_smoke`**、**`shmrpc_callback_smoke`** |
| `SHMRPC_BUILD_TESTS` | `ON`（非 Android） | 编译集成测试并注册 **CTest** |

若不想每次构建都跑生成，可将 **`SHMRPC_GENERATE_RPC_IDL`** 设为 **`OFF`** 并提交生成好的头文件，或在改 schema 后手动跑 **`sidlc`** / **`flatc`**。

### 测试（CTest）

**CTest** 是 CMake 自带的测试入口：执行 **`add_test`** 里登记的可执行文件或命令，以**退出码 0** 为通过。

```bash
cmake --build build -j
ctest --test-dir build
# 筛选：ctest --test-dir build -R 'rpc_|sidlc_'
```

| 测试名 | 作用 |
|--------|------|
| **`sidlc_codegen_smoke`** | Python：对仓库内 **`.sidl`** 调 **`sidlc.py`**，检查 **`*.gen.hpp`** |
| **`rpc_echo_integration`** | C++：真实 shmipc + **Legacy** SIDL（`IEchoService`） |
| **`rpc_aggregate_integration`** | C++：真实 shmipc + **Aggregate** SIDL（`IMultiDemoService` / **`multi_demo`**） |
| **`rpc_callback_integration`** | C++：**`listen_ICallback`** + **`notify_ICallback_OnProgress`** + **`IWorkService`**（同 **`examples/callback_smoke_main.cpp`**） |

### 安装

```bash
cmake --install build --prefix /你的安装前缀
```

会安装 **`libShmrpc`**、**`include/`** 下头文件（含 **`flatbuffers/`**、**`shmipc/`**、生成物 **`*.gen.hpp`**、**`*_generated.h`**）。使用方加入 **`include`** 并链接 **`Shmrpc`**（Linux 上通常再链 **pthread**）。

---

## 快速体验（示例程序）

| 可执行文件 | 说明 |
|------------|------|
| **`shmrpc_echo_smoke`** | Legacy SIDL：`IEchoService` 的 **`Echo`** / **`Notify`** |
| **`shmrpc_callback_smoke`** | 服务端 → 客户端：**`IWorkService.DoWork`** 内 **`notify_remote`** 触发 **`ICallback.OnProgress`** |

```bash
./build/shmrpc_echo_smoke
# 期望：shmrpc_echo_smoke: OK

./build/shmrpc_callback_smoke
# 期望：shmrpc_callback_smoke: OK
```

- **Echo：** **`examples/echo_smoke_main.cpp`**，配合 **`include/IEchoService.gen.hpp`**（**`IEchoServiceHost`** / **`IEchoServiceProxy`**）。  
- **回调：** **`examples/callback_smoke_main.cpp`**，配合 **`rpc/ICallback.sidl`**、**`rpc/IWorkService.sidl`**、**`rpc/callback_demo.fbs`**。

---

## SIDL 说明

**SIDL** 用于声明服务接口，类型来自 **`import_fbs "…​.fbs"`** 中的 FlatBuffers 表。**`sidlc.py`** 生成基于 **`ShmRpcService` / `ShmRpcProxy`** 的注册与调用代码，以及 **`kChannelName`**（可选 **`channel "…"`**；省略时默认为 **`shmrpc.<package>`**）。

### 文件内语法

| 语法 | 含义 |
|------|------|
| **`package a.b.c;`** | 逻辑包名；未写 **`channel`** 时参与默认通道名。 |
| **`import_fbs "相对路径.fbs" as 别名;`** | 类型写作 **`别名.表名`**，路径相对 **`.sidl`** 所在目录。 |
| **`channel "名称";`** | 可选，shmipc 通道字符串。 |
| **`interface IMyService { … }`** | 每个 **`.sidl`** 文件一个接口。 |

### Legacy（单 `in`，兼容早期写法）

- **一元 RPC：** 一个 **`in`** 参数，返回非 **`void`** 的 **`别名.类型`**。  
- **Oneway：** 一个 **`in`**，返回 **`void`**。  
- 生成 C++ 以该请求表为请求根、返回类型为响应根（见 **`rpc/echo.sidl`**）。

### Aggregate（多参数与 `in` / `out` / `inout`）

在 **`.sidl`** 里可以写 **`in`**、**`out`**、**`inout`**（语义见 **`sidl/README_zh-CN.md`**）。**生成出来的 C++ 并不是** AIDL 那种「每个方向一个 C++ 引用参数」，而是**每个方法一对聚合表**：

- **`<接口名>_<方法名>_Request`**：包含所有 **`in`**、**`inout`**（按 SIDL 顺序）。  
- **`<接口名>_<方法名>_Response`**：若非 **`void`** 返回，通常第一个字段为 **`result`**；再按 SIDL 顺序包含各 **`out`**、**`inout`**（更新后的值）。

表定义写在导入的 **`.fbs`** 中。示例：**`rpc/multi_demo.sidl`** + **`rpc/multi_demo.fbs`**。

**约定：** 同一方法内所有 **`别名.类型`** 须属同一 **`import_fbs`**；**`oneway`** 只能有 **`in`**；非 **`oneway`** 且返回 **`void`** 时须至少有一个 **`out`** 或 **`inout`**。强类型 **`Proxy`** 辅助仅对部分 **Legacy** 表（标量/字符串等）生成；其余用 **`*Buffer`**。

### 方法名字符串

底层 **`call_remote` / `register_method`** 使用 **`"接口名.方法名"`**（如 **`"IEchoService.Echo"`**）。

### 服务端回调客户端（类 AIDL callback）

1. 另建 **回调 SIDL**（如 **`ICallback`**，含 **`oneway void OnProgress`**），单独 **`.sidl`**；**`channel`** 与主服务**相同**。  
2. **客户端**优先用生成的 **`listen_ICallback(rpc, std::function<…>)`**（单 `oneway` 接口时生成，传 lambda 即可）；也可用 **`ICallbackClientStub`** 或底层 **`register_*`**。  
3. **服务端** **`set_on_session_connected`** 保存 **`shmipc_session_t*`**；推送时优先 **`notify_ICallback_OnProgress(svc, session, …)`**（请求在 `.fbs` 中可强类型打包时生成），否则 **`notify_remote` / `call_remote(session, …)`**。

两个 **`.sidl`** 使用**不同 `package`**，避免两个 **`*.gen.hpp`** 重复定义 **`kChannelName`**（见 **`rpc/ICallback.sidl`**、**`rpc/IWorkService.sidl`**）。示例：**`examples/callback_smoke_main.cpp`**。

### 生成与集成流程

1. 编辑 **`rpc/*.fbs`**、**`rpc/*.sidl`**。  
2. 构建（或手动 **`sidlc`** + **`flatc`**），在 **`include/`** 得到 **`IMyService.gen.hpp`** 与 **`…​_generated.h`**。  
3. 实现 **`IMyService`**；服务端用 **`IMyServiceHost`**（自带传输 + Stub）或 **`IMyServiceStub`**（已有 **`ShmRpcService`**）；客户端用 **`IMyServiceProxy`**。

**手动生成示例：**

```bash
python3 sidl/sidlc.py rpc/echo.sidl --cpp-out include
flatc --cpp -o include rpc/echo.fbs
```

外部工程可使用 **`sidl/ShmRpcSidl.cmake`** 中的 **`shmrpc_generate_sidl()`**（见 **`sidl/README_zh-CN.md`**）。

---

## 使用说明

### 典型场景

**1）客户端调用服务端（最常见）**  
使用 SIDL 生成的 **`IMyServiceHost`**（服务端）与 **`IMyServiceProxy`**（客户端），双方 **`kChannelName`** 一致。业务实现 **`IMyService`** 接口；客户端通过 Proxy 的强类型方法或 **`*Buffer`** 发 RPC。

**2）服务端调用客户端（回调 / 反向 RPC）**  
优先使用生成的 **`listen_ICallback(rpc, …)`** 与 **`notify_ICallback_OnProgress(svc, session, …)`**；否则再在 **`ShmRpcProxy`** 上 **`register_*`**，服务端用 **`notify_remote` / `call_remote(session, …)`**。会话仍由 **`set_on_session_connected`** 取得 **`shmipc_session_t*`**。  
若回调与主服务分属两个 **`.sidl`**，请使用**不同 `package`**，避免两个 **`*.gen.hpp`** 重复定义 **`kChannelName`**；**`channel "…"`** 字符串仍须一致。完整步骤见 **`examples/callback_smoke_main.cpp`**，CTest：**`rpc_callback_integration`**。

**3）仅底层 API、不用 SIDL**  
直接使用 **`ShmRpcService`** / **`ShmRpcProxy`** 的 **`register_*`** 与 **`call_remote`** / **`notify_remote`**，方法名与载荷自行约定（FlatBuffers **`VerifyBuffer`** + **`GetRoot`**）。

### 示例与自动化测试对照

| 示例源码 | 构建目标 | CTest（`SHMRPC_BUILD_TESTS=ON`） |
|----------|----------|----------------------------------|
| **`examples/echo_smoke_main.cpp`** | **`shmrpc_echo_smoke`** | **`rpc_echo_integration`** |
| **`examples/callback_smoke_main.cpp`** | **`shmrpc_callback_smoke`** | **`rpc_callback_integration`** |
| （无独立示例，见 **`rpc/multi_demo.*`**） | — | **`rpc_aggregate_integration`** |

### 底层 API：`ShmRpcService` 与 `ShmRpcProxy`

- **`start()` / `stop()`** — 绑定**通道名**。  
- **`register_method<Req, Resp>`** — 一元 RPC（本进程作为「被调方」时注册）。  
- **`register_oneway_method<Req>`** — 单向。  
- **`call_remote`** — 阻塞等待响应，默认超时约 **3 秒**（见 **`src/ShmRpcUnaryCall.hpp`**）。  
- **`notify_remote`** — 只发请求。  
- **`ShmRpcService::call_remote(session, …)`** / **`notify_remote(session, …)`** — 向**指定已连接会话**发起调用（服务端调客户端时用）。  
- **`last_rpc_status()` / `last_rpc_error_message()`** — 见下「线程与状态」。

服务端通过 **`set_on_session_connected`** 取得 **`shmipc_session_t*`** 后，方可 **`call_remote(session, …)`** / **`notify_remote(session, …)`**。

### 高层 API（SIDL）

见上文 [SIDL 说明](#sidl-说明)。**Stub / Host / Proxy** 细节见 **`sidl/README_zh-CN.md`**；协议说明见 **`rpc/README.md`**。

### 协议与错误码

- **`rpc/rpc.fbs`** 生成 **`include/rpc_generated.h`**；**`flatc`** 版本需与自带 FlatBuffers 一致，可用 **`tools/sync_fb_generated_version.py`**。  
- **`RpcStatus`：** **`OK`**、**`UNKNOWN_METHOD`**、**`INVALID_REQUEST`** 等；**`CALL_TIMEOUT`** 仅在客户端 **`last_rpc_status`** 中表示本地超时，**不在链路上传输**。  
- 失败时可带 **`error_message`**。

---

## 传输说明

- 传输层编译进 **Shmrpc**，不单独生成 **`libshmipc`**。  
- **接收：** 零拷贝 **`shmipc_buf_t`**；回调返回后由 Shmrpc 释放，勿长期持有指针。大包可能拼成连续缓冲。  
- **发送：** **`session_send_flatbuffer` / `client_send_flatbuffer`**。  
- **默认：** **`ShmRpcProxy::start()`** 使用 **`SHMIPC_CONFIG_LOW_FREQ`**；可调 **`shmipc_client_set_config`** 等（**`transport/include/shmipc/shmipc.h`**）。

---

## 线程与状态

- 回调在 **shmipc 线程**上执行，共享数据需加锁。  
- **`last_rpc_status()`** 表示**该对象上最近一次**结果；多线程并发 **`call_remote`** 会互相覆盖。  
- **`set_debug(true)`** 向 **stderr** 打部分错误信息。

---

## 目录结构

| 路径 | 作用 |
|------|------|
| **`include/`** | 对外头文件、自带 FlatBuffers、生成物 **`*.gen.hpp`**、**`*_generated.h`** |
| **`src/`** | **`ShmRpcService`**、**`ShmRpcProxy`**、IPC 发送等 |
| **`rpc/`** | **`rpc.fbs`**、各 **`*.sidl`**、**`*.fbs`** |
| **`sidl/`** | **`sidlc.py`**、**`ShmRpcSidl.cmake`**、文档 |
| **`transport/`** | shmipc 实现与文档 |
| **`examples/`** | **`echo_smoke_main.cpp`**、**`callback_smoke_main.cpp`** |
| **`tests/`** | RPC 集成测试、**`test_sidlc_codegen.py`**（CTest） |
| **`tools/`** | 如 FlatBuffers 版本同步脚本 |

---

## 更多文档

- **`transport/README.md`** / **`transport/README_zh-CN.md`** — 传输层  
- **`sidl/README_zh-CN.md`** / **`sidl/README.md`** — SIDL 与代码生成  
- **`rpc/README.md`** — RPC schema 说明  

---

## 许可证

以仓库内许可证文件为准；本文档不单独声明许可条款。
