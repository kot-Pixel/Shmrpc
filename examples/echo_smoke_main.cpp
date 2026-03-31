// Minimal in-process smoke test: server thread (IEchoServiceHost) + client (IEchoServiceProxy).
// Transport starts in Host/Proxy constructors; stops in destructors (RAII). Run: ./shmrpc_echo_smoke

#include <atomic>
#include <chrono>
#include <cstdlib>
#include <iostream>
#include <string>
#include <thread>

#include "IEchoService.gen.hpp"
#include "echo_generated.h"
#include "rpc_generated.h"

namespace {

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

}  // namespace

int main() {
    std::atomic<bool> server_running{true};

    std::thread server_thread([&]() {
        try {
            EchoServiceImpl impl;
            demo::echo::IEchoServiceHost server(impl, /*debug=*/true);
            while (server_running.load(std::memory_order_acquire)) {
                std::this_thread::sleep_for(std::chrono::milliseconds(10));
            }
        } catch (const std::exception& ex) {
            std::cerr << "server: " << ex.what() << '\n';
            server_running = false;
        }
    });

    /* Give the server thread time to bind and register methods before the client connects. */
    std::this_thread::sleep_for(std::chrono::milliseconds(500));

    try {
        demo::echo::IEchoServiceProxy api(/*debug=*/true);

        bool ok = false;
        std::string msg;
        if (!api.Echo(42, "hello", &ok, &msg) || !ok || msg != "echo: hello") {
            const rpc::RpcStatus st = api.transport().last_rpc_status();
            std::cerr << "Echo RPC failed: last_rpc_status=" << static_cast<int>(st) << " ("
                      << (st <= rpc::RpcStatus_CALL_TIMEOUT ? rpc::EnumNameRpcStatus(st) : "?") << ") msg=\""
                      << api.transport().last_rpc_error_message() << "\"\n";
            server_running = false;
            server_thread.join();
            return EXIT_FAILURE;
        }

        if (!api.Notify(3, "ping")) {
            std::cerr << "Notify RPC failed: last_rpc_status=" << static_cast<int>(api.transport().last_rpc_status())
                      << "\n";
            server_running = false;
            server_thread.join();
            return EXIT_FAILURE;
        }
    } catch (const std::exception& ex) {
        std::cerr << "client: " << ex.what() << '\n';
        server_running = false;
        server_thread.join();
        return EXIT_FAILURE;
    }

    server_running = false;
    server_thread.join();

    std::cout << "shmrpc_echo_smoke: OK\n";
    return EXIT_SUCCESS;
}
