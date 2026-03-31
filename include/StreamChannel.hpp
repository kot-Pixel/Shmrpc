#pragma once

// Stream-oriented IPC on top of shmipc transport (queue + slice pool). Use this for
// large/binary payloads (e.g. video frames). For RPC with schemas, use ShmRpcService /
// ShmRpcProxy + SIDL instead.
//
// Use a different channel name than concurrent ShmRpc sessions on the same machine —
// both stack on the same shmipc channel namespace.
//
// Set all callbacks before start() / connect(). For SHMIPC_CONFIG_HIGH_THROUGHPUT and
// shmipc_client_set_config, see shmipc.h.

#include <cstdint>
#include <functional>
#include <string>
#include <utility>

#include "shmipc/shmipc.h"

namespace shmrpc {

/// Owning server-side byte stream: wraps shmipc_server_t + session read/write primitives.
class StreamChannelServer {
public:
    using Session = shmipc_session_t;

    StreamChannelServer() = default;
    ~StreamChannelServer() { stop(); }

    StreamChannelServer(const StreamChannelServer&) = delete;
    StreamChannelServer& operator=(const StreamChannelServer&) = delete;

    /// Optional: async dispatch queue depth; call before start(). 0 = synchronous (default).
    void set_async_dispatch(uint32_t depth) { async_dispatch_depth_ = depth; }

    void set_on_connected(std::function<void(Session*)> cb) { on_connected_ = std::move(cb); }
    void set_on_disconnected(std::function<void(Session*)> cb) { on_disconnected_ = std::move(cb); }
    /// Copying receive path: (session, bytes, len). If set_on_data_zc is also set, zc wins (shmipc rule).
    void set_on_data(std::function<void(Session*, const uint8_t*, uint32_t)> cb) { on_data_ = std::move(cb); }
    /// Zero-copy receive: you must call shmipc_buf_release(buf) when done (see shmipc.h).
    void set_on_data_zc(std::function<void(Session*, shmipc_buf_t*)> cb) { on_data_zc_ = std::move(cb); }

    bool start(const std::string& channel_name);
    void stop();

    int write(Session* session, const void* data, uint32_t len, int32_t timeout_ms = SHMIPC_TIMEOUT_NONBLOCKING);

    shmipc_wbuf_t* alloc_buf(Session* session, uint32_t len) { return shmipc_session_alloc_buf(session, len); }
    int send_buf(Session* session, shmipc_wbuf_t* buf, uint32_t len) {
        return shmipc_session_send_buf(session, buf, len);
    }
    void discard_buf(Session* session, shmipc_wbuf_t* buf) { shmipc_session_discard_buf(session, buf); }

    shmipc_server_t* native_server() const { return server_; }

private:
    static void on_connected_shim(Session* s, void* ctx);
    static void on_disconnected_shim(Session* s, void* ctx);
    static void on_data_shim(Session* s, const void* data, uint32_t len, void* ctx);
    static void on_data_zc_shim(Session* s, shmipc_buf_t* buf, void* ctx);

    void apply_async_dispatch();

    shmipc_server_t* server_{nullptr};
    uint32_t async_dispatch_depth_{0};

    std::function<void(Session*)> on_connected_;
    std::function<void(Session*)> on_disconnected_;
    std::function<void(Session*, const uint8_t*, uint32_t)> on_data_;
    std::function<void(Session*, shmipc_buf_t*)> on_data_zc_;
};

/// Client-side byte stream: wraps shmipc_client_t. Call set_config() before connect() for presets
/// such as SHMIPC_CONFIG_HIGH_THROUGHPUT (see shmipc.h).
class StreamChannelClient {
public:
    StreamChannelClient() = default;
    ~StreamChannelClient() { disconnect(); }

    StreamChannelClient(const StreamChannelClient&) = delete;
    StreamChannelClient& operator=(const StreamChannelClient&) = delete;

    void set_async_dispatch(uint32_t depth) { async_dispatch_depth_ = depth; }

    void set_config(const shmipc_config_t& cfg) { config_ = cfg; config_set_ = true; }

    void set_on_connected(std::function<void()> cb) { on_connected_ = std::move(cb); }
    void set_on_disconnected(std::function<void()> cb) { on_disconnected_ = std::move(cb); }
    void set_on_data(std::function<void(const uint8_t*, uint32_t)> cb) { on_data_ = std::move(cb); }
    void set_on_data_zc(std::function<void(shmipc_buf_t*)> cb) { on_data_zc_ = std::move(cb); }

    bool connect(const std::string& channel_name);
    void disconnect();

    int write(const void* data, uint32_t len, int32_t timeout_ms = SHMIPC_TIMEOUT_NONBLOCKING);

    shmipc_wbuf_t* alloc_buf(uint32_t len) { return shmipc_client_alloc_buf(client_, len); }
    int send_buf(shmipc_wbuf_t* buf, uint32_t len) { return shmipc_client_send_buf(client_, buf, len); }
    void discard_buf(shmipc_wbuf_t* buf) { shmipc_client_discard_buf(client_, buf); }

    shmipc_client_t* native_client() const { return client_; }

private:
    static void on_connected_shim(shmipc_session_t*, void* ctx);
    static void on_disconnected_shim(shmipc_session_t*, void* ctx);
    static void on_data_shim(shmipc_session_t*, const void* data, uint32_t len, void* ctx);
    static void on_data_zc_shim(shmipc_client_t*, shmipc_buf_t* buf, void* ctx);

    void apply_async_dispatch();

    shmipc_client_t* client_{nullptr};
    uint32_t async_dispatch_depth_{0};
    bool config_set_{false};
    shmipc_config_t config_{};

    std::function<void()> on_connected_;
    std::function<void()> on_disconnected_;
    std::function<void(const uint8_t*, uint32_t)> on_data_;
    std::function<void(shmipc_buf_t*)> on_data_zc_;
};

// --- StreamChannelServer ----------------------------------------------------

inline void StreamChannelServer::apply_async_dispatch() {
    if (server_ != nullptr && async_dispatch_depth_ > 0) {
        shmipc_server_set_async_dispatch(server_, async_dispatch_depth_);
    }
}

inline bool StreamChannelServer::start(const std::string& channel_name) {
    stop();
    server_ = shmipc_server_create();
    if (server_ == nullptr) {
        return false;
    }
    shmipc_server_set_context(server_, this);
    apply_async_dispatch();
    if (on_connected_) {
        shmipc_server_register_on_connected(server_, &StreamChannelServer::on_connected_shim);
    }
    if (on_disconnected_) {
        shmipc_server_register_on_disconnected(server_, &StreamChannelServer::on_disconnected_shim);
    }
    if (on_data_zc_) {
        shmipc_server_register_on_data_zc(server_, &StreamChannelServer::on_data_zc_shim);
    } else if (on_data_) {
        shmipc_server_register_on_data(server_, &StreamChannelServer::on_data_shim);
    }
    if (shmipc_server_start(server_, channel_name.c_str()) != SHMIPC_OK) {
        shmipc_server_destroy(server_);
        server_ = nullptr;
        return false;
    }
    return true;
}

inline void StreamChannelServer::stop() {
    if (server_ == nullptr) {
        return;
    }
    shmipc_server_stop(server_);
    shmipc_server_destroy(server_);
    server_ = nullptr;
}

inline int StreamChannelServer::write(Session* session, const void* data, uint32_t len, int32_t timeout_ms) {
    return shmipc_session_write(session, data, len, timeout_ms);
}

inline void StreamChannelServer::on_connected_shim(Session* s, void* ctx) {
    auto* self = static_cast<StreamChannelServer*>(ctx);
    if (self->on_connected_) {
        self->on_connected_(s);
    }
}

inline void StreamChannelServer::on_disconnected_shim(Session* s, void* ctx) {
    auto* self = static_cast<StreamChannelServer*>(ctx);
    if (self->on_disconnected_) {
        self->on_disconnected_(s);
    }
}

inline void StreamChannelServer::on_data_shim(Session* s, const void* data, uint32_t len, void* ctx) {
    auto* self = static_cast<StreamChannelServer*>(ctx);
    if (self->on_data_) {
        self->on_data_(s, static_cast<const uint8_t*>(data), len);
    }
}

inline void StreamChannelServer::on_data_zc_shim(Session* s, shmipc_buf_t* buf, void* ctx) {
    auto* self = static_cast<StreamChannelServer*>(ctx);
    if (self->on_data_zc_) {
        self->on_data_zc_(s, buf);
    } else {
        shmipc_buf_release(buf);
    }
}

// --- StreamChannelClient ----------------------------------------------------

inline void StreamChannelClient::apply_async_dispatch() {
    if (client_ != nullptr && async_dispatch_depth_ > 0) {
        shmipc_client_set_async_dispatch(client_, async_dispatch_depth_);
    }
}

inline bool StreamChannelClient::connect(const std::string& channel_name) {
    disconnect();
    client_ = shmipc_client_create();
    if (client_ == nullptr) {
        return false;
    }
    if (config_set_) {
        shmipc_client_set_config(client_, &config_);
    }
    shmipc_client_set_context(client_, this);
    apply_async_dispatch();
    if (on_connected_) {
        shmipc_client_register_on_connected(client_, &StreamChannelClient::on_connected_shim);
    }
    if (on_disconnected_) {
        shmipc_client_register_on_disconnected(client_, &StreamChannelClient::on_disconnected_shim);
    }
    if (on_data_zc_) {
        shmipc_client_register_on_data_zc(client_, &StreamChannelClient::on_data_zc_shim);
    } else if (on_data_) {
        shmipc_client_register_on_data(client_, &StreamChannelClient::on_data_shim);
    }
    if (shmipc_client_connect(client_, channel_name.c_str()) != SHMIPC_OK) {
        shmipc_client_destroy(client_);
        client_ = nullptr;
        return false;
    }
    return true;
}

inline void StreamChannelClient::disconnect() {
    if (client_ == nullptr) {
        return;
    }
    shmipc_client_disconnect(client_);
    shmipc_client_destroy(client_);
    client_ = nullptr;
}

inline int StreamChannelClient::write(const void* data, uint32_t len, int32_t timeout_ms) {
    return shmipc_client_write(client_, data, len, timeout_ms);
}

inline void StreamChannelClient::on_connected_shim(shmipc_session_t*, void* ctx) {
    auto* self = static_cast<StreamChannelClient*>(ctx);
    if (self->on_connected_) {
        self->on_connected_();
    }
}

inline void StreamChannelClient::on_disconnected_shim(shmipc_session_t*, void* ctx) {
    auto* self = static_cast<StreamChannelClient*>(ctx);
    if (self->on_disconnected_) {
        self->on_disconnected_();
    }
}

inline void StreamChannelClient::on_data_shim(shmipc_session_t*, const void* data, uint32_t len, void* ctx) {
    auto* self = static_cast<StreamChannelClient*>(ctx);
    if (self->on_data_) {
        self->on_data_(static_cast<const uint8_t*>(data), len);
    }
}

inline void StreamChannelClient::on_data_zc_shim(shmipc_client_t*, shmipc_buf_t* buf, void* ctx) {
    auto* self = static_cast<StreamChannelClient*>(ctx);
    if (self->on_data_zc_) {
        self->on_data_zc_(buf);
    } else {
        shmipc_buf_release(buf);
    }
}

}  // namespace shmrpc
