#pragma once

#include <chrono>
#include <cstdio>
#include <future>
#include <memory>
#include <utility>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

#include "flatbuffers/flatbuffers.h"
#include "rpc_generated.h"

namespace shmrpc::detail {

inline constexpr std::chrono::seconds kCallRemoteDefaultTimeout{3};

/// Copy IPC payload into a heap buffer before FlatBuffers \p Verifier / \p GetRoot. SHM zero-copy
/// pointers can be under-aligned or otherwise unsafe for scalar reads; silent verify failure leaves
/// the peer RPC waiting until timeout.
inline const uint8_t* copy_ipc_bytes_for_flatbuffer(const void* data, size_t len, std::vector<uint8_t>& storage) {
    if (len == 0) {
        return static_cast<const uint8_t*>(data);
    }
    storage.assign(static_cast<const uint8_t*>(data), static_cast<const uint8_t*>(data) + len);
    return storage.data();
}


/// Shared unary RPC: build REQUEST, register pending, send, wait, validate status + payload.
/// On success, \p out_payload holds the response bytes (non-null, non-empty).
template <typename SetLastFn, typename LastStatusFn, typename SendFn>
bool call_remote_unary(const std::string& method, const void* req_buf, size_t len, uint32_t id,
                       std::mutex& pending_mutex,
                       std::unordered_map<uint32_t, std::promise<std::shared_ptr<std::vector<uint8_t>>>>& pending,
                       SetLastFn&& set_last, LastStatusFn&& last_status, SendFn&& send_request,
                       bool debug, const char* log_tag, const char* transport_fail_detail,
                       std::chrono::seconds call_timeout,
                       std::shared_ptr<std::vector<uint8_t>>& out_payload) {
    set_last(rpc::RpcStatus_OK, nullptr);

    flatbuffers::FlatBufferBuilder builder;
    const auto method_offset = builder.CreateString(method);
    const auto payload_offset = builder.CreateVector(static_cast<const uint8_t*>(req_buf), len);
    const auto rpc_offset =
        rpc::CreateRpcMessage(builder, rpc::RpcMessageType_REQUEST, id, method_offset, payload_offset);
    builder.Finish(rpc_offset);

    std::promise<std::shared_ptr<std::vector<uint8_t>>> prom;
    std::future<std::shared_ptr<std::vector<uint8_t>>> fut = prom.get_future();
    {
        std::lock_guard<std::mutex> lock(pending_mutex);
        pending[id] = std::move(prom);
    }

    const uint32_t req_len = static_cast<uint32_t>(builder.GetSize());
    if (!send_request(builder.GetBufferPointer(), req_len)) {
        std::lock_guard<std::mutex> lock(pending_mutex);
        pending.erase(id);
        set_last(rpc::RpcStatus_TRANSPORT_SEND_FAILED, transport_fail_detail);
        if (debug) {
            std::fprintf(stderr, "[%s] call_remote: %s id=%u method=%s\n", log_tag, transport_fail_detail, id,
                         method.c_str());
        }
        return false;
    }

    if (fut.wait_for(call_timeout) != std::future_status::ready) {
        std::lock_guard<std::mutex> lock(pending_mutex);
        pending.erase(id);
        set_last(rpc::RpcStatus_CALL_TIMEOUT, "call_remote timed out");
        if (debug) {
            std::fprintf(stderr, "[%s] call_remote: timeout id=%u method=%s\n", log_tag, id, method.c_str());
        }
        return false;
    }

    const auto data_ptr = fut.get();
    if (last_status() != rpc::RpcStatus_OK) {
        return false;
    }
    if (!data_ptr || data_ptr->empty()) {
        return false;
    }
    out_payload = std::move(data_ptr);
    return true;
}

}  // namespace shmrpc::detail
