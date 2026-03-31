#include "ShmRpcProxy.hpp"

#include "ShmRpcIpcSend.hpp"
#include "ShmRpcUnaryCall.hpp"

#include <cstdio>
#include <cstring>
#include <vector>

#include "shmipc/shmipc.h"

struct ShmRpcProxy::Impl {
    shmipc_client_t* client_{nullptr};
};

ShmRpcProxy::ShmRpcProxy(std::string channel_name, bool debug)
    : impl_(std::make_unique<Impl>()), channel_name_(std::move(channel_name)), debug_(debug) {}

ShmRpcProxy::~ShmRpcProxy() {
    stop();
}

bool ShmRpcProxy::start() {
    if (impl_->client_ != nullptr) {
        return true;
    }

    impl_->client_ = shmipc_client_create();
    if (impl_->client_ == nullptr) {
        return false;
    }

    shmipc_client_set_context(impl_->client_, this);
    shmipc_client_set_config(impl_->client_, &SHMIPC_CONFIG_LOW_FREQ);
    shmipc_client_register_on_connected(impl_->client_, &ShmRpcProxy::on_connected_shim);
    shmipc_client_register_on_disconnected(impl_->client_, &ShmRpcProxy::on_disconnected_shim);
    shmipc_client_register_on_data_zc(impl_->client_, &ShmRpcProxy::on_data_zc_shim);

    if (shmipc_client_connect(impl_->client_, channel_name_.c_str()) != SHMIPC_OK) {
        shmipc_client_destroy(impl_->client_);
        impl_->client_ = nullptr;
        return false;
    }

    running_.store(true);
    return true;
}

void ShmRpcProxy::stop() {
    if (impl_->client_ == nullptr) {
        running_.store(false);
        return;
    }

    shmipc_client_disconnect(impl_->client_);
    shmipc_client_destroy(impl_->client_);
    impl_->client_ = nullptr;
    running_.store(false);
}

void ShmRpcProxy::set_last_rpc_result(rpc::RpcStatus st, const char* msg) {
    std::lock_guard<std::mutex> lock(last_rpc_mutex_);
    last_rpc_status_ = st;
    last_error_message_ = msg ? msg : "";
}

rpc::RpcStatus ShmRpcProxy::last_rpc_status() const {
    std::lock_guard<std::mutex> lock(last_rpc_mutex_);
    return last_rpc_status_;
}

std::string ShmRpcProxy::last_rpc_error_message() const {
    std::lock_guard<std::mutex> lock(last_rpc_mutex_);
    return last_error_message_;
}

void ShmRpcProxy::dispatch(const std::string& method_name, const void* req_buf, size_t len, std::string& resp_out) {
    std::lock_guard<std::mutex> lock(handler_mutex_);
    const auto it = method_map_.find(method_name);
    if (it == method_map_.end()) {
        return;
    }
    it->second(req_buf, len, resp_out);
}

bool ShmRpcProxy::call_remote(const std::string& method, const void* req_buf, size_t len,
                                 std::unique_ptr<uint8_t[]>& resp_buf, size_t& resp_size) {
    if (impl_->client_ == nullptr) {
        return false;
    }

    const uint32_t id = generate_request_id();

    std::shared_ptr<std::vector<uint8_t>> payload;
    shmipc_client_t* client = impl_->client_;
    if (!shmrpc::detail::call_remote_unary(
            method, req_buf, len, id, pending_mutex_, pending_requests_,
            [this](rpc::RpcStatus st, const char* msg) { set_last_rpc_result(st, msg); },
            [this]() { return last_rpc_status(); },
            [client](const uint8_t* data, uint32_t req_len) {
                return shmrpc::detail::client_send_flatbuffer(client, data, req_len);
            },
            debug_, "ShmRpcProxy", "client_send_flatbuffer failed", shmrpc::detail::kCallRemoteDefaultTimeout,
            payload)) {
        return false;
    }

    resp_buf = std::make_unique<uint8_t[]>(payload->size());
    std::memcpy(resp_buf.get(), payload->data(), payload->size());
    resp_size = payload->size();

    return true;
}

bool ShmRpcProxy::notify_remote(const std::string& method, const void* req_buf, size_t len) {
    if (impl_->client_ == nullptr) {
        return false;
    }

    flatbuffers::FlatBufferBuilder builder;
    const auto method_offset = builder.CreateString(method);
    const auto payload_offset = builder.CreateVector(static_cast<const uint8_t*>(req_buf), len);
    const auto rpc_offset =
        rpc::CreateRpcMessage(builder, rpc::RpcMessageType_REQUEST, generate_request_id(), method_offset, payload_offset);
    builder.Finish(rpc_offset);

    const uint32_t n = static_cast<uint32_t>(builder.GetSize());
    if (!shmrpc::detail::client_send_flatbuffer(impl_->client_, builder.GetBufferPointer(), n)) {
        set_last_rpc_result(rpc::RpcStatus_TRANSPORT_SEND_FAILED, "client_send_flatbuffer failed");
        if (debug_) {
            std::fprintf(stderr, "[ShmRpcProxy] notify_remote: client_send_flatbuffer failed method=%s\n",
                         method.c_str());
        }
        return false;
    }
    return true;
}

void ShmRpcProxy::on_connected_shim(shmipc_session_t* /*session*/, void* ctx) {
    auto* self = static_cast<ShmRpcProxy*>(ctx);
    if (self == nullptr) {
        return;
    }
    self->running_.store(true);
    if (self->on_peer_event_) {
        self->on_peer_event_(true);
    }
}

void ShmRpcProxy::on_disconnected_shim(shmipc_session_t* /*session*/, void* ctx) {
    auto* self = static_cast<ShmRpcProxy*>(ctx);
    if (self == nullptr) {
        return;
    }
    self->running_.store(false);
    if (self->on_peer_event_) {
        self->on_peer_event_(false);
    }
}

void ShmRpcProxy::on_data_zc_shim(shmipc_client_t* /*client*/, shmipc_buf_t* buf, void* ctx) {
    auto* self = static_cast<ShmRpcProxy*>(ctx);
    if (buf == nullptr) {
        return;
    }
    if (self == nullptr) {
        shmipc_buf_release(buf);
        return;
    }
    const void* data = shmipc_buf_data(buf);
    const uint32_t len = shmipc_buf_len(buf);
    self->handle_client_data(data, static_cast<size_t>(len));
    shmipc_buf_release(buf);
}

void ShmRpcProxy::handle_client_data(const void* data, size_t len) {
    std::vector<uint8_t> fb_storage;
    const uint8_t* const p = shmrpc::detail::copy_ipc_bytes_for_flatbuffer(data, len, fb_storage);
    flatbuffers::Verifier verifier(p, len);
    if (!verifier.VerifyBuffer<rpc::RpcMessage>()) {
        if (debug_) {
            std::fprintf(stderr, "[ShmRpcProxy] RpcMessage VerifyBuffer failed len=%zu\n", len);
        }
        return;
    }

    const auto* rpc_msg = flatbuffers::GetRoot<rpc::RpcMessage>(p);
    switch (rpc_msg->type()) {
        case rpc::RpcMessageType_REQUEST: {
            if (rpc_msg->method() == nullptr || rpc_msg->payload() == nullptr || impl_->client_ == nullptr) {
                if (impl_->client_ != nullptr &&
                    !shmrpc::detail::client_send_rpc_error(impl_->client_, rpc_msg->id(), "", rpc::RpcStatus_INVALID_REQUEST,
                                                     "missing method or payload")) {
                    if (debug_) {
                        std::fprintf(stderr, "[ShmRpcProxy] client_send_rpc_error failed (INVALID_REQUEST)\n");
                    }
                }
                return;
            }

            const std::string method_name = rpc_msg->method()->str();

            // Server-initiated oneway (e.g. notify_remote toward client): only oneway_method_map_, not method_map_.
            {
                std::lock_guard<std::mutex> lock(oneway_handler_mutex_);
                const auto oit = oneway_method_map_.find(method_name);
                if (oit != oneway_method_map_.end()) {
                    oit->second(rpc_msg->payload()->data(), rpc_msg->payload()->size());
                    flatbuffers::FlatBufferBuilder builder;
                    const auto payload_offset = builder.CreateVector(static_cast<const uint8_t*>(nullptr), 0);
                    const auto method_offset = builder.CreateString(method_name);
                    const auto resp_offset = rpc::CreateRpcMessage(builder, rpc::RpcMessageType_RESPONSE, rpc_msg->id(),
                                                                   method_offset, payload_offset, rpc::RpcStatus_OK, 0);
                    builder.Finish(resp_offset);
                    const uint32_t nl = static_cast<uint32_t>(builder.GetSize());
                    if (!shmrpc::detail::client_send_flatbuffer(impl_->client_, builder.GetBufferPointer(), nl)) {
                        if (debug_) {
                            std::fprintf(stderr,
                                         "[ShmRpcProxy] client_send_flatbuffer failed (oneway RESPONSE) method=%s\n",
                                         method_name.c_str());
                        }
                    }
                    return;
                }
            }

            HandlerFunc handler;
            {
                std::lock_guard<std::mutex> lock(handler_mutex_);
                const auto it = method_map_.find(method_name);
                if (it == method_map_.end()) {
                    if (!shmrpc::detail::client_send_rpc_error(impl_->client_, rpc_msg->id(), method_name,
                                                       rpc::RpcStatus_UNKNOWN_METHOD, "unknown method")) {
                        if (debug_) {
                            std::fprintf(stderr,
                                         "[ShmRpcProxy] client_send_rpc_error failed (UNKNOWN_METHOD) method=%s\n",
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
                if (!shmrpc::detail::client_send_rpc_error(impl_->client_, rpc_msg->id(), method_name,
                                                   rpc::RpcStatus_HANDLER_ERROR, "handler returned empty response")) {
                    if (debug_) {
                        std::fprintf(stderr, "[ShmRpcProxy] client_send_rpc_error failed (HANDLER_ERROR) method=%s\n",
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
                if (!shmrpc::detail::client_send_flatbuffer(impl_->client_, builder.GetBufferPointer(), nl)) {
                    if (debug_) {
                        std::fprintf(stderr, "[ShmRpcProxy] client_send_flatbuffer failed for RESPONSE id=%u\n",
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

uint32_t ShmRpcProxy::generate_request_id() {
    return next_request_id_.fetch_add(1, std::memory_order_relaxed);
}
