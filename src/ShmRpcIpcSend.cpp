#include "ShmRpcIpcSend.hpp"

#include <cstring>

#include "flatbuffers/flatbuffers.h"
#include "shmipc/shmipc.h"

namespace shmrpc::detail {
namespace {

bool copy_into_wbuf(shmipc_wbuf_t* wb, const uint8_t* src, uint32_t len) {
    uint32_t off = 0;
    const uint32_t ns = shmipc_wbuf_num_slices(wb);
    for (uint32_t i = 0; i < ns; ++i) {
        void* dst = shmipc_wbuf_slice_data(wb, i);
        const uint32_t seg = shmipc_wbuf_slice_bytes(wb, i);
        if (!dst || seg == 0) {
            return false;
        }
        std::memcpy(dst, src + off, seg);
        off += seg;
    }
    return off == len;
}

}  // namespace

bool client_send_flatbuffer(shmipc_client_t* client, const uint8_t* data, uint32_t len) {
    if (client == nullptr || data == nullptr || len == 0) {
        return false;
    }
    shmipc_wbuf_t* wb = shmipc_client_alloc_buf(client, len);
    if (wb == nullptr) {
        return false;
    }
    if (!copy_into_wbuf(wb, data, len)) {
        shmipc_client_discard_buf(client, wb);
        return false;
    }
    return shmipc_client_send_buf(client, wb, len) == SHMIPC_OK;
}

bool session_send_flatbuffer(shmipc_session_t* session, const uint8_t* data, uint32_t len) {
    if (session == nullptr || data == nullptr || len == 0) {
        return false;
    }
    shmipc_wbuf_t* wb = shmipc_session_alloc_buf(session, len);
    if (wb == nullptr) {
        return false;
    }
    if (!copy_into_wbuf(wb, data, len)) {
        shmipc_session_discard_buf(session, wb);
        return false;
    }
    return shmipc_session_send_buf(session, wb, len) == SHMIPC_OK;
}

namespace {

template <typename SendFn>
bool send_rpc_error_buffer(SendFn&& send, uint32_t id, const std::string& method, rpc::RpcStatus st,
                           const char* detail) {
    flatbuffers::FlatBufferBuilder builder;
    const auto method_off = builder.CreateString(method);
    const auto payload_off = builder.CreateVector(static_cast<const uint8_t*>(nullptr), 0);
    const auto err_off = detail ? builder.CreateString(detail) : 0;
    const auto rpc_off = rpc::CreateRpcMessage(builder, rpc::RpcMessageType_RESPONSE, id, method_off, payload_off, st,
                                                 err_off);
    builder.Finish(rpc_off);
    return send(builder.GetBufferPointer(), static_cast<uint32_t>(builder.GetSize()));
}

}  // namespace

bool session_send_rpc_error(shmipc_session_t* session, uint32_t id, const std::string& method, rpc::RpcStatus st,
                            const char* detail) {
    if (session == nullptr) {
        return false;
    }
    return send_rpc_error_buffer(
        [&](const uint8_t* data, uint32_t len) { return session_send_flatbuffer(session, data, len); }, id, method, st,
        detail);
}

bool client_send_rpc_error(shmipc_client_t* client, uint32_t id, const std::string& method, rpc::RpcStatus st,
                           const char* detail) {
    if (client == nullptr) {
        return false;
    }
    return send_rpc_error_buffer(
        [&](const uint8_t* data, uint32_t len) { return client_send_flatbuffer(client, data, len); }, id, method, st,
        detail);
}

}  // namespace shmrpc::detail
