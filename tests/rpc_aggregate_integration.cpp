// Integration test: aggregate SIDL (in / out / inout) — IMultiDemoService::Combine.
// Requires multi_demo.fbs codegen (multi_demo_generated.h, IMultiDemoService.gen.hpp).

#include <atomic>
#include <chrono>
#include <cstdlib>
#include <iostream>
#include <string>
#include <thread>
#include <vector>

#include "IMultiDemoService.gen.hpp"
#include "multi_demo_generated.h"
#include "rpc_generated.h"

namespace {

#define TEST_FAIL(msg)                                                                         \
    do {                                                                                       \
        std::cerr << "FAIL: " << msg << '\n';                                                  \
        return 1;                                                                              \
    } while (0)

class MultiDemoImpl final : public test::multidemo::IMultiDemoService {
public:
    flatbuffers::Offset<::md::IMultiDemoService_Combine_Response> Combine(
        const ::md::IMultiDemoService_Combine_Request& req, flatbuffers::FlatBufferBuilder& fbb) override {
        const int av = req.a() ? req.a()->v() : 0;
        const int bv = req.b() ? req.b()->v() : 0;
        const int cv = req.c() ? req.c()->v() : 0;
        const auto r = md::CreateMultiResp(fbb, true);
        const auto c_out = md::CreateC(fbb, cv + av);
        const auto d_out = md::CreateD(fbb, av + bv);
        md::IMultiDemoService_Combine_ResponseBuilder rb(fbb);
        rb.add_d(d_out);
        rb.add_c(c_out);
        rb.add_result(r);
        return rb.Finish();
    }
};

}  // namespace

int main() {
    std::atomic<bool> server_running{true};

    std::thread server_thread([&]() {
        try {
            MultiDemoImpl impl;
            test::multidemo::IMultiDemoServiceHost server(impl, /*debug=*/false);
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
        test::multidemo::IMultiDemoServiceProxy api(/*debug=*/false);

        flatbuffers::FlatBufferBuilder fbb;
        const auto a = md::CreateA(fbb, 10);
        const auto b = md::CreateB(fbb, 20);
        const auto c = md::CreateC(fbb, 3);
        const auto req_off = md::CreateIMultiDemoService_Combine_Request(fbb, a, b, c);
        fbb.Finish(req_off);

        std::vector<uint8_t> response_bytes;
        const md::IMultiDemoService_Combine_Response* resp = nullptr;
        if (!api.CombineBuffer(fbb.GetBufferPointer(), fbb.GetSize(), response_bytes, resp) || !resp) {
            const rpc::RpcStatus st = api.transport().last_rpc_status();
            std::cerr << "CombineBuffer failed: last_rpc_status=" << static_cast<int>(st) << " "
                      << (st <= rpc::RpcStatus_CALL_TIMEOUT ? rpc::EnumNameRpcStatus(st) : "?") << '\n';
            server_running = false;
            server_thread.join();
            TEST_FAIL("CombineBuffer");
        }

        if (!resp->result() || !resp->result()->ok()) {
            server_running = false;
            server_thread.join();
            TEST_FAIL("result.ok");
        }
        if (!resp->c() || resp->c()->v() != 13) {  // 3 + 10
            server_running = false;
            server_thread.join();
            TEST_FAIL("inout c");
        }
        if (!resp->d() || resp->d()->v() != 30) {  // 10 + 20
            server_running = false;
            server_thread.join();
            TEST_FAIL("out d");
        }
    } catch (const std::exception& ex) {
        std::cerr << "client: " << ex.what() << '\n';
        server_running = false;
        server_thread.join();
        TEST_FAIL("exception");
    }

    server_running = false;
    server_thread.join();
    std::cout << "rpc_aggregate_integration: OK\n";
    return 0;
}
