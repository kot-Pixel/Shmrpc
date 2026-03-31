// Integration test: legacy SIDL (IEchoService) over real shmipc transport.
// Run via CTest: ctest -R rpc_echo_integration

#include <atomic>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <string>
#include <thread>

#include "IEchoService.gen.hpp"
#include "echo_generated.h"
#include "rpc_generated.h"

namespace {

#define TEST_FAIL(msg)                                                                         \
    do {                                                                                       \
        std::cerr << "FAIL: " << msg << '\n';                                                  \
        return 1;                                                                              \
    } while (0)

class EchoServiceImpl final : public demo::echo::IEchoService {
public:
    flatbuffers::Offset<::echo::EchoResp> Echo(const ::echo::EchoReq& req,
                                                 flatbuffers::FlatBufferBuilder& fbb) override {
        const std::string in = req.message() ? req.message()->str() : std::string();
        const auto out = fbb.CreateString(std::string("echo: ") + in);
        return ::echo::CreateEchoResp(fbb, true, out);
    }

    void Notify(const ::echo::NotifyReq& req) override { (void)req; }
};

int run_echo_notify_case() {
    std::atomic<bool> server_running{true};

    std::thread server_thread([&]() {
        try {
            EchoServiceImpl impl;
            demo::echo::IEchoServiceHost server(impl, /*debug=*/false);
            while (server_running.load(std::memory_order_acquire)) {
                std::this_thread::sleep_for(std::chrono::milliseconds(10));
            }
        } catch (const std::exception& ex) {
            std::cerr << "server: " << ex.what() << '\n';
            server_running = false;
        }
    });

    std::this_thread::sleep_for(std::chrono::milliseconds(400));

    try {
        demo::echo::IEchoServiceProxy api(/*debug=*/false);

        bool ok = false;
        std::string msg;
        if (!api.Echo(42, "hello", &ok, &msg)) {
            const rpc::RpcStatus st = api.transport().last_rpc_status();
            std::cerr << "Echo RPC failed: last_rpc_status=" << static_cast<int>(st) << " "
                      << (st <= rpc::RpcStatus_CALL_TIMEOUT ? rpc::EnumNameRpcStatus(st) : "?")
                      << " err=\"" << api.transport().last_rpc_error_message() << "\"\n";
            server_running = false;
            server_thread.join();
            TEST_FAIL("Echo call_remote failed");
        }
        if (!ok || msg != "echo: hello") {
            server_running = false;
            server_thread.join();
            TEST_FAIL("Echo response mismatch");
        }

        if (!api.Notify(3, "ping")) {
            std::cerr << "Notify failed: last_rpc_status=" << static_cast<int>(api.transport().last_rpc_status())
                      << '\n';
            server_running = false;
            server_thread.join();
            TEST_FAIL("Notify failed");
        }
    } catch (const std::exception& ex) {
        std::cerr << "client: " << ex.what() << '\n';
        server_running = false;
        server_thread.join();
        TEST_FAIL("client exception");
    }

    server_running = false;
    server_thread.join();
    return 0;
}

int run_echo_buffer_case() {
    std::atomic<bool> server_running{true};

    std::thread server_thread([&]() {
        try {
            EchoServiceImpl impl;
            demo::echo::IEchoServiceHost server(impl, /*debug=*/false);
            while (server_running.load(std::memory_order_acquire)) {
                std::this_thread::sleep_for(std::chrono::milliseconds(10));
            }
        } catch (const std::exception& ex) {
            std::cerr << "server: " << ex.what() << '\n';
            server_running = false;
        }
    });

    std::this_thread::sleep_for(std::chrono::milliseconds(400));

    try {
        demo::echo::IEchoServiceProxy api(/*debug=*/false);

        flatbuffers::FlatBufferBuilder fbb;
        const auto req_off = ::echo::CreateEchoReqDirect(fbb, 7, "buf");
        fbb.Finish(req_off);

        std::vector<uint8_t> response_bytes;
        const ::echo::EchoResp* response = nullptr;
        if (!api.EchoBuffer(fbb.GetBufferPointer(), fbb.GetSize(), response_bytes, response) || !response) {
            server_running = false;
            server_thread.join();
            TEST_FAIL("EchoBuffer failed");
        }
        const std::string got = response->message() ? response->message()->str() : "";
        if (!response->ok() || got != "echo: buf") {
            server_running = false;
            server_thread.join();
            TEST_FAIL("EchoBuffer response mismatch");
        }
    } catch (const std::exception& ex) {
        std::cerr << "client: " << ex.what() << '\n';
        server_running = false;
        server_thread.join();
        TEST_FAIL("EchoBuffer exception");
    }

    server_running = false;
    server_thread.join();
    return 0;
}

}  // namespace

int main() {
    if (run_echo_notify_case() != 0) {
        return 1;
    }
    if (run_echo_buffer_case() != 0) {
        return 1;
    }
    std::cout << "rpc_echo_integration: OK\n";
    return 0;
}
