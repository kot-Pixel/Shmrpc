#pragma once

#include <cstdint>
#include <string>

#include "rpc_generated.h"
#include "shmipc/shmipc.h"

namespace shmrpc::detail {

/// Copy serialized bytes into a shmipc write buffer and send via zero-copy send_buf (not shmipc_*_write).
bool client_send_flatbuffer(shmipc_client_t* client, const uint8_t* data, uint32_t len);
bool session_send_flatbuffer(shmipc_session_t* session, const uint8_t* data, uint32_t len);

/// Build an empty-payload RESPONSE with \p status and optional \p detail (UTF-8).
bool session_send_rpc_error(shmipc_session_t* session, uint32_t id, const std::string& method, rpc::RpcStatus st,
                            const char* detail);
bool client_send_rpc_error(shmipc_client_t* client, uint32_t id, const std::string& method, rpc::RpcStatus st,
                           const char* detail);

}  // namespace shmrpc::detail
