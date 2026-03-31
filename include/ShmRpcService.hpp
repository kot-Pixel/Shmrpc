#pragma once

#include <atomic>
#include <chrono>
#include <cstdint>
#include <functional>
#include <future>
#include <memory>
#include <mutex>
#include <cstddef>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

#include "flatbuffers/flatbuffers.h"
#include "flatbuffers/verifier.h"
#include "rpc_generated.h"

#ifdef __cplusplus
extern "C" {
#endif
typedef struct shmipc_session shmipc_session_t;
typedef struct shmipc_buf shmipc_buf_t;
#ifdef __cplusplus
}
#endif

class ShmRpcService {
public:
    using HandlerFunc = std::function<void(const void* req_buf, size_t len, std::string& response_out)>;
    using OneWayHandlerFunc = std::function<void(const void* req_buf, size_t len)>;

    class Registrar {
    public:
        explicit Registrar(ShmRpcService& owner) : owner_(owner) {}

        template <typename RequestT, typename ResponseT, typename Fn>
        Registrar& unary(const std::string& method_name, Fn&& fn) {
            owner_.template register_method<RequestT, ResponseT>(
                method_name,
                [call = std::forward<Fn>(fn)](const RequestT* req, flatbuffers::FlatBufferBuilder& fbb) {
                    return call(*req, fbb);
                });
            return *this;
        }

        template <typename ServiceT, typename RequestT, typename ResponseT>
        Registrar& member(const std::string& method_name,
                          ServiceT* service,
                          flatbuffers::Offset<ResponseT> (ServiceT::*method)(const RequestT&,
                                                                              flatbuffers::FlatBufferBuilder&)) {
            owner_.template register_method<RequestT, ResponseT>(
                method_name,
                [service, method](const RequestT* req, flatbuffers::FlatBufferBuilder& fbb) {
                    return (service->*method)(*req, fbb);
                });
            return *this;
        }

        template <typename RequestT, typename Fn>
        Registrar& oneway(const std::string& method_name, Fn&& fn) {
            owner_.template register_oneway_method<RequestT>(
                method_name,
                [call = std::forward<Fn>(fn)](const RequestT* req) {
                    call(*req);
                });
            return *this;
        }

        template <typename ServiceT, typename RequestT>
        Registrar& member_oneway(const std::string& method_name, ServiceT* service, void (ServiceT::*method)(const RequestT&)) {
            owner_.template register_oneway_method<RequestT>(
                method_name,
                [service, method](const RequestT* req) {
                    (service->*method)(*req);
                });
            return *this;
        }

        template <typename ServiceT, typename RequestT>
        Registrar& member_oneway(const std::string& method_name, const ServiceT* service, void (ServiceT::*method)(const RequestT&) const) {
            owner_.template register_oneway_method<RequestT>(
                method_name,
                [service, method](const RequestT* req) {
                    (service->*method)(*req);
                });
            return *this;
        }

        template <typename ServiceT, typename RequestT, typename ResponseT>
        Registrar& member(const std::string& method_name,
                          const ServiceT* service,
                          flatbuffers::Offset<ResponseT> (ServiceT::*method)(const RequestT&,
                                                                              flatbuffers::FlatBufferBuilder&)
                              const) {
            owner_.template register_method<RequestT, ResponseT>(
                method_name,
                [service, method](const RequestT* req, flatbuffers::FlatBufferBuilder& fbb) {
                    return (service->*method)(*req, fbb);
                });
            return *this;
        }

    private:
        ShmRpcService& owner_;
    };

    explicit ShmRpcService(std::string channel_name = "shmrpc.default",
                                bool debug = false);

    ~ShmRpcService();

    ShmRpcService(const ShmRpcService&) = delete;
    ShmRpcService& operator=(const ShmRpcService&) = delete;

    bool start();
    void stop();

    void run_forever();

    template <typename RequestT, typename ResponseT>
    void register_method(
        const std::string& method_name,
        std::function<flatbuffers::Offset<ResponseT>(const RequestT*, flatbuffers::FlatBufferBuilder&)> handler)
    {
        HandlerFunc wrapper = [handler](const void* req_buf, size_t len, std::string& resp_out) {
            const auto* data = reinterpret_cast<const uint8_t*>(req_buf);
            flatbuffers::Verifier verifier(data, len);
            if (!verifier.VerifyBuffer<RequestT>()) {
                return;
            }
            const RequestT* req_obj = flatbuffers::GetRoot<RequestT>(data);
            flatbuffers::FlatBufferBuilder fbb;
            auto resp_offset = handler(req_obj, fbb);
            fbb.Finish(resp_offset);
            resp_out.assign(reinterpret_cast<const char*>(fbb.GetBufferPointer()), fbb.GetSize());
        };
        std::lock_guard<std::mutex> lock(handler_mutex_);
        method_map_[method_name] = std::move(wrapper);
    }

    template <typename RequestT>
    void register_oneway_method(const std::string& method_name, std::function<void(const RequestT*)> handler) {
        OneWayHandlerFunc wrapper = [handler](const void* req_buf, size_t len) {
            const auto* data = reinterpret_cast<const uint8_t*>(req_buf);
            flatbuffers::Verifier verifier(data, len);
            if (!verifier.VerifyBuffer<RequestT>()) {
                return;
            }
            const RequestT* req_obj = flatbuffers::GetRoot<RequestT>(data);
            handler(req_obj);
        };
        std::lock_guard<std::mutex> lock(oneway_handler_mutex_);
        oneway_method_map_[method_name] = std::move(wrapper);
    }

    template <typename ServiceT, typename RequestT>
    void register_member_oneway_method(const std::string& method_name, ServiceT* service,
                                       void (ServiceT::*method)(const RequestT&)) {
        register_oneway_method<RequestT>(method_name, [service, method](const RequestT* req) {
            (service->*method)(*req);
        });
    }

    template <typename ServiceT, typename RequestT>
    void register_member_oneway_method(const std::string& method_name, const ServiceT* service,
                                       void (ServiceT::*method)(const RequestT&) const) {
        register_oneway_method<RequestT>(method_name, [service, method](const RequestT* req) {
            (service->*method)(*req);
        });
    }

    template <typename ServiceT, typename RequestT, typename ResponseT>
    void register_member_method(const std::string& method_name,
                                ServiceT* service,
                                flatbuffers::Offset<ResponseT> (ServiceT::*method)(const RequestT&,
                                                                                    flatbuffers::FlatBufferBuilder&))
    {
        register_method<RequestT, ResponseT>(
            method_name,
            [service, method](const RequestT* req, flatbuffers::FlatBufferBuilder& fbb) {
                return (service->*method)(*req, fbb);
            });
    }

    template <typename ServiceT, typename RequestT, typename ResponseT>
    void register_member_method(
        const std::string& method_name,
        const ServiceT* service,
        flatbuffers::Offset<ResponseT> (ServiceT::*method)(const RequestT&, flatbuffers::FlatBufferBuilder&) const)
    {
        register_method<RequestT, ResponseT>(
            method_name,
            [service, method](const RequestT* req, flatbuffers::FlatBufferBuilder& fbb) {
                return (service->*method)(*req, fbb);
            });
    }

    Registrar registrar() { return Registrar(*this); }

    void dispatch(const std::string& method_name, const void* req_buf, size_t len, std::string& resp_out);

    /// Server-initiated RPC to a specific connected client. \p session must be the pointer from
    /// shmipc's on_connected (same lifetime as that connection).
    bool call_remote(shmipc_session_t* session, const std::string& method, const void* req_buf, size_t len,
                     uint8_t*& resp_buf, size_t* resp_size);
    bool notify_remote(shmipc_session_t* session, const std::string& method, const void* req_buf, size_t len);

    std::size_t session_count() const;

    /// Optional: called after each client connects / disconnects (for server-initiated RPC targeting).
    void set_on_session_connected(std::function<void(shmipc_session_t*)> cb);
    void set_on_session_disconnected(std::function<void(shmipc_session_t*)> cb);

    void set_debug(bool on) { debug_ = on; }

    /// Last RPC status from the most recent completed \p call_remote (or last inbound RESPONSE handled on this side).
    rpc::RpcStatus last_rpc_status() const;
    std::string last_rpc_error_message() const;

private:
    void set_last_rpc_result(rpc::RpcStatus st, const char* msg = nullptr);
    struct Impl;
    std::unique_ptr<Impl> impl_;

    std::string channel_name_;
    bool debug_{false};

    std::mutex handler_mutex_;
    std::unordered_map<std::string, HandlerFunc> method_map_;
    std::mutex oneway_handler_mutex_;
    std::unordered_map<std::string, OneWayHandlerFunc> oneway_method_map_;

    std::atomic<uint32_t> next_request_id_{1};
    std::mutex pending_mutex_;
    std::unordered_map<uint32_t, std::promise<std::shared_ptr<std::vector<uint8_t>>>> pending_requests_;

    std::function<void(shmipc_session_t*)> on_session_connected_;
    std::function<void(shmipc_session_t*)> on_session_disconnected_;

    mutable std::mutex last_rpc_mutex_;
    rpc::RpcStatus last_rpc_status_{rpc::RpcStatus_OK};
    std::string last_error_message_;

    static void on_connected_shim(shmipc_session_t* session, void* ctx);
    static void on_disconnected_shim(shmipc_session_t* session, void* ctx);
    /// Receive path uses shmipc zero-copy buffer; must release buf after handling.
    static void on_data_zc_shim(shmipc_session_t* session, shmipc_buf_t* buf, void* ctx);

    void handle_session_data(shmipc_session_t* session, const void* data, size_t len);
    uint32_t generate_request_id();
};
