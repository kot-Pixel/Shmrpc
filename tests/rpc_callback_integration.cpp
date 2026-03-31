// CTest: server -> client via ICallback.OnProgress + IWorkService.DoWork (same as examples/callback_smoke_main.cpp).

#include <atomic>
#include <chrono>
#include <cstdlib>
#include <iostream>
#include <mutex>
#include <thread>
#include <vector>

#include "ICallback.gen.hpp"
#include "IWorkService.gen.hpp"
#include "ShmRpcProxy.hpp"
#include "ShmRpcService.hpp"
#include "callback_demo_generated.h"

namespace {

namespace cb = demo::callback_smoke_cb;
namespace work = demo::callback_smoke_work;

#define TEST_FAIL(msg)                                                                         \
    do {                                                                                       \
        std::cerr << "FAIL: " << msg << '\n';                                                  \
        return 1;                                                                              \
    } while (0)

const char* kChannel = work::kChannelName;

class WorkServiceImpl final : public work::IWorkService {
public:
    explicit WorkServiceImpl(ShmRpcService& svc) : svc_(svc) {}

    void set_client_session(shmipc_session_t* s) {
        std::lock_guard<std::mutex> lock(mutex_);
        client_ = s;
    }

    flatbuffers::Offset<::cbd::WorkResp> DoWork(const ::cbd::WorkReq& req,
                                                 flatbuffers::FlatBufferBuilder& fbb) override {
        (void)req;
        shmipc_session_t* sess = nullptr;
        {
            std::lock_guard<std::mutex> lock(mutex_);
            sess = client_;
        }
        if (sess == nullptr) {
            return ::cbd::CreateWorkResp(fbb, false);
        }
        for (int p : {0, 33, 66, 100}) {
            if (!cb::notify_ICallback_OnProgress(svc_, sess, p)) {
                return ::cbd::CreateWorkResp(fbb, false);
            }
        }
        return ::cbd::CreateWorkResp(fbb, true);
    }

private:
    ShmRpcService& svc_;
    std::mutex mutex_;
    shmipc_session_t* client_{nullptr};
};

}  // namespace

int main() {
    std::atomic<bool> server_running{true};
    std::atomic<int> last_progress{-1};
    std::atomic<int> callback_hits{0};

    std::thread server_thread([&]() {
        try {
            ShmRpcService svc(std::string(kChannel), false);
            WorkServiceImpl impl(svc);
            svc.set_on_session_connected([&](shmipc_session_t* s) { impl.set_client_session(s); });
            work::IWorkServiceStub stub(svc, impl);
            if (!svc.start()) {
                server_running = false;
                return;
            }
            while (server_running.load(std::memory_order_acquire)) {
                std::this_thread::sleep_for(std::chrono::milliseconds(10));
            }
            svc.stop();
        } catch (const std::exception& ex) {
            std::cerr << "server: " << ex.what() << '\n';
            server_running = false;
        }
    });

    std::this_thread::sleep_for(std::chrono::milliseconds(400));

    try {
        ShmRpcProxy rpc(std::string(kChannel), false);
        cb::listen_ICallback(rpc, [&](const ::cbd::ProgressReq& req) {
            last_progress.store(req.progress(), std::memory_order_release);
            callback_hits.fetch_add(1, std::memory_order_relaxed);
        });
        if (!rpc.start()) {
            server_running = false;
            server_thread.join();
            TEST_FAIL("ShmRpcProxy::start");
        }

        work::IWorkServiceProxy work_proxy(rpc);

        flatbuffers::FlatBufferBuilder fbb;
        const auto req_off = ::cbd::CreateWorkReq(fbb, 42);
        fbb.Finish(req_off);

        std::vector<uint8_t> resp_bytes;
        const ::cbd::WorkResp* resp = nullptr;
        if (!work_proxy.DoWorkBuffer(fbb.GetBufferPointer(), fbb.GetSize(), resp_bytes, resp) || resp == nullptr ||
            !resp->ok()) {
            server_running = false;
            server_thread.join();
            TEST_FAIL("DoWorkBuffer");
        }

        if (callback_hits.load(std::memory_order_acquire) != 4) {
            server_running = false;
            server_thread.join();
            TEST_FAIL("callback count");
        }
        if (last_progress.load(std::memory_order_acquire) != 100) {
            server_running = false;
            server_thread.join();
            TEST_FAIL("last progress");
        }
    } catch (const std::exception& ex) {
        std::cerr << "client: " << ex.what() << '\n';
        server_running = false;
        server_thread.join();
        TEST_FAIL("exception");
    }

    server_running = false;
    server_thread.join();

    std::cout << "rpc_callback_integration: OK\n";
    return 0;
}
