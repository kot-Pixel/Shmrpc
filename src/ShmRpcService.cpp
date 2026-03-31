#include "ShmRpcService.hpp"

#include "ShmRpcIpcSend.hpp"
#include "ShmRpcUnaryCall.hpp"

#include <cstdio>
#include <cstring>
#include <thread>
#include <unordered_set>
#include <vector>

#include "shmipc/shmipc.h"

struct ShmRpcService::Impl {
    shmipc_server_t* server_{nullptr};
    mutable std::mutex session_mutex_;
    std::unordered_set<shmipc_session_t*> sessions_;
};

ShmRpcService::ShmRpcService(std::string channel_name, bool debug)
    : impl_(std::make_unique<Impl>()), channel_name_(std::move(channel_name)), debug_(debug) {}

ShmRpcService::~ShmRpcService() {
    stop();
}

bool ShmRpcService::start() {
    if (impl_->server_ != nullptr) {
        return true;
    }

    impl_->server_ = shmipc_server_create();
    if (impl_->server_ == nullptr) {
        return false;
    }

    shmipc_server_set_context(impl_->server_, this);
    shmipc_server_register_on_connected(impl_->server_, &ShmRpcService::on_connected_shim);
    shmipc_server_register_on_disconnected(impl_->server_, &ShmRpcService::on_disconnected_shim);
    shmipc_server_register_on_data_zc(impl_->server_, &ShmRpcService::on_data_zc_shim);

    if (shmipc_server_start(impl_->server_, channel_name_.c_str()) != SHMIPC_OK) {
        shmipc_server_destroy(impl_->server_);
        impl_->server_ = nullptr;
        return false;
    }

    return true;
}

void ShmRpcService::run_forever() {
    while (true) {
        std::this_thread::sleep_for(std::chrono::seconds(1));
    }
}

void ShmRpcService::stop() {
    if (impl_->server_ == nullptr) {
        return;
    }

    shmipc_server_stop(impl_->server_);
    shmipc_server_destroy(impl_->server_);
    impl_->server_ = nullptr;

    std::lock_guard<std::mutex> lock(impl_->session_mutex_);
    impl_->sessions_.clear();
}

void ShmRpcService::dispatch(const std::string& method_name, const void* req_buf, size_t len,
                                  std::string& resp_out) {
    std::lock_guard<std::mutex> lock(handler_mutex_);
    const auto it = method_map_.find(method_name);
    if (it == method_map_.end()) {
        return;
    }
    it->second(req_buf, len, resp_out);
}

void ShmRpcService::set_last_rpc_result(rpc::RpcStatus st, const char* msg) {
    std::lock_guard<std::mutex> lock(last_rpc_mutex_);
    last_rpc_status_ = st;
    last_error_message_ = msg ? msg : "";
}

rpc::RpcStatus ShmRpcService::last_rpc_status() const {
    std::lock_guard<std::mutex> lock(last_rpc_mutex_);
    return last_rpc_status_;
}

std::string ShmRpcService::last_rpc_error_message() const {
    std::lock_guard<std::mutex> lock(last_rpc_mutex_);
    return last_error_message_;
}

bool ShmRpcService::call_remote(shmipc_session_t* target_session, const std::string& method, const void* req_buf,
                                     size_t len, uint8_t*& resp_buf, size_t* resp_size) {
    if (target_session == nullptr) {
        return false;
    }
    {
        std::lock_guard<std::mutex> lock(impl_->session_mutex_);
        if (impl_->sessions_.find(target_session) == impl_->sessions_.end()) {
            return false;
        }
    }

    const uint32_t id = generate_request_id();

    std::shared_ptr<std::vector<uint8_t>> payload;
    if (!shmrpc::detail::call_remote_unary(
            method, req_buf, len, id, pending_mutex_, pending_requests_,
            [this](rpc::RpcStatus st, const char* msg) { set_last_rpc_result(st, msg); },
            [this]() { return last_rpc_status(); },
            [target_session](const uint8_t* data, uint32_t req_len) {
                return shmrpc::detail::session_send_flatbuffer(target_session, data, req_len);
            },
            debug_, "ShmRpcService", "session_send_flatbuffer failed", shmrpc::detail::kCallRemoteDefaultTimeout,
            payload)) {
        return false;
    }

    resp_buf = new uint8_t[payload->size()];
    std::memcpy(resp_buf, payload->data(), payload->size());
    if (resp_size != nullptr) {
        *resp_size = payload->size();
    }
    return true;
}

bool ShmRpcService::notify_remote(shmipc_session_t* target_session, const std::string& method, const void* req_buf,
                                       size_t len) {
    if (target_session == nullptr) {
        return false;
    }
    {
        std::lock_guard<std::mutex> lock(impl_->session_mutex_);
        if (impl_->sessions_.find(target_session) == impl_->sessions_.end()) {
            return false;
        }
    }

    flatbuffers::FlatBufferBuilder builder;
    const auto method_offset = builder.CreateString(method);
    const auto payload_offset = builder.CreateVector(static_cast<const uint8_t*>(req_buf), len);
    const auto rpc_offset =
        rpc::CreateRpcMessage(builder, rpc::RpcMessageType_REQUEST, generate_request_id(), method_offset, payload_offset);
    builder.Finish(rpc_offset);

    const uint32_t n = static_cast<uint32_t>(builder.GetSize());
    if (!shmrpc::detail::session_send_flatbuffer(target_session, builder.GetBufferPointer(), n)) {
        set_last_rpc_result(rpc::RpcStatus_TRANSPORT_SEND_FAILED, "session_send_flatbuffer failed");
        if (debug_) {
            std::fprintf(stderr, "[ShmRpcService] notify_remote: session_send_flatbuffer failed method=%s\n",
                         method.c_str());
        }
        return false;
    }
    return true;
}

void ShmRpcService::on_connected_shim(shmipc_session_t* session, void* ctx) {
    auto* self = static_cast<ShmRpcService*>(ctx);
    if (self == nullptr || session == nullptr) {
        return;
    }
    std::function<void(shmipc_session_t*)> user_cb;
    {
        std::lock_guard<std::mutex> lock(self->impl_->session_mutex_);
        self->impl_->sessions_.insert(session);
        user_cb = self->on_session_connected_;
    }
    if (user_cb) {
        user_cb(session);
    }
}

void ShmRpcService::on_disconnected_shim(shmipc_session_t* session, void* ctx) {
    auto* self = static_cast<ShmRpcService*>(ctx);
    if (self == nullptr) {
        return;
    }
    std::function<void(shmipc_session_t*)> user_cb;
    {
        std::lock_guard<std::mutex> lock(self->impl_->session_mutex_);
        if (session != nullptr) {
            self->impl_->sessions_.erase(session);
        }
        user_cb = self->on_session_disconnected_;
    }
    if (user_cb && session != nullptr) {
        user_cb(session);
    }
}

std::size_t ShmRpcService::session_count() const {
    std::lock_guard<std::mutex> lock(impl_->session_mutex_);
    return impl_->sessions_.size();
}

void ShmRpcService::set_on_session_connected(std::function<void(shmipc_session_t*)> cb) {
    std::lock_guard<std::mutex> lock(impl_->session_mutex_);
    on_session_connected_ = std::move(cb);
}

void ShmRpcService::set_on_session_disconnected(std::function<void(shmipc_session_t*)> cb) {
    std::lock_guard<std::mutex> lock(impl_->session_mutex_);
    on_session_disconnected_ = std::move(cb);
}

void ShmRpcService::on_data_zc_shim(shmipc_session_t* session, shmipc_buf_t* buf, void* ctx) {
    auto* self = static_cast<ShmRpcService*>(ctx);
    if (buf == nullptr) {
        return;
    }
    if (self == nullptr) {
        shmipc_buf_release(buf);
        return;
    }
    const void* data = shmipc_buf_data(buf);
    const uint32_t len = shmipc_buf_len(buf);
    self->handle_session_data(session, data, static_cast<size_t>(len));
    shmipc_buf_release(buf);
}

void ShmRpcService::handle_session_data(shmipc_session_t* session, const void* data, size_t len) {
    std::vector<uint8_t> fb_storage;
    const uint8_t* const p = shmrpc::detail::copy_ipc_bytes_for_flatbuffer(data, len, fb_storage);
    flatbuffers::Verifier verifier(p, len);
    if (!verifier.VerifyBuffer<rpc::RpcMessage>()) {
        if (debug_) {
            std::fprintf(stderr, "[ShmRpcService] RpcMessage VerifyBuffer failed len=%zu\n", len);
        }
        return;
    }

    const auto* rpc_msg = flatbuffers::GetRoot<rpc::RpcMessage>(p);
    switch (rpc_msg->type()) {
        case rpc::RpcMessageType_REQUEST: {
            if (rpc_msg->method() == nullptr || rpc_msg->payload() == nullptr) {
                if (!shmrpc::detail::session_send_rpc_error(session, rpc_msg->id(), "", rpc::RpcStatus_INVALID_REQUEST,
                                                    "missing method or payload")) {
                    if (debug_) {
                        std::fprintf(stderr, "[ShmRpcService] session_send_rpc_error failed (INVALID_REQUEST)\n");
                    }
                }
                return;
            }
            const std::string method_name = rpc_msg->method()->str();

            HandlerFunc handler;
            {
                std::lock_guard<std::mutex> lock(handler_mutex_);
                const auto it = method_map_.find(method_name);
                if (it == method_map_.end()) {
                    if (!shmrpc::detail::session_send_rpc_error(session, rpc_msg->id(), method_name,
                                                        rpc::RpcStatus_UNKNOWN_METHOD, "unknown method")) {
                        if (debug_) {
                            std::fprintf(stderr,
                                         "[ShmRpcService] session_send_rpc_error failed (UNKNOWN_METHOD) method=%s\n",
                                         method_name.c_str());
                        }
                    }
                    return;
                }
                handler = it->second;
            }

            std::string resp_bin;
            handler(rpc_msg->payload()->data(), rpc_msg->payload()->size(), resp_bin);
            if (resp_bin.empty()) {
                std::lock_guard<std::mutex> lock(oneway_handler_mutex_);
                const auto oit = oneway_method_map_.find(method_name);
                if (oit != oneway_method_map_.end()) {
                    oit->second(rpc_msg->payload()->data(), rpc_msg->payload()->size());
                    return;
                }
                if (!shmrpc::detail::session_send_rpc_error(session, rpc_msg->id(), method_name, rpc::RpcStatus_HANDLER_ERROR,
                                                    "handler returned empty response")) {
                    if (debug_) {
                        std::fprintf(stderr,
                                     "[ShmRpcService] session_send_rpc_error failed (HANDLER_ERROR) method=%s\n",
                                     method_name.c_str());
                    }
                }
                return;
            }

            flatbuffers::FlatBufferBuilder builder;
            const auto payload_offset =
                builder.CreateVector(reinterpret_cast<const uint8_t*>(resp_bin.data()), resp_bin.size());
            const auto method_offset = builder.CreateString(method_name);
            const auto resp_offset = rpc::CreateRpcMessage(builder, rpc::RpcMessageType_RESPONSE, rpc_msg->id(),
                                                           method_offset, payload_offset, rpc::RpcStatus_OK, 0);
            builder.Finish(resp_offset);

            {
                const uint32_t nl = static_cast<uint32_t>(builder.GetSize());
                if (!shmrpc::detail::session_send_flatbuffer(session, builder.GetBufferPointer(), nl)) {
                    if (debug_) {
                        std::fprintf(stderr, "[ShmRpcService] session_send_flatbuffer failed for RESPONSE id=%u\n",
                                     rpc_msg->id());
                    }
                }
            }
            break;
        }
        case rpc::RpcMessageType_RESPONSE: {
            const rpc::RpcStatus st = rpc_msg->status();
            const char* err = rpc_msg->error_message() ? rpc_msg->error_message()->c_str() : nullptr;
            set_last_rpc_result(st, err);

            std::shared_ptr<std::vector<uint8_t>> result;
            if (rpc_msg->payload() != nullptr) {
                const auto* payload = rpc_msg->payload();
                result = std::make_shared<std::vector<uint8_t>>(payload->begin(), payload->end());
            }

            std::lock_guard<std::mutex> lock(pending_mutex_);
            const auto it = pending_requests_.find(rpc_msg->id());
            if (it != pending_requests_.end()) {
                it->second.set_value(result);
                pending_requests_.erase(it);
            }
            break;
        }
        default:
            break;
    }
}

uint32_t ShmRpcService::generate_request_id() {
    return next_request_id_.fetch_add(1, std::memory_order_relaxed);
}
