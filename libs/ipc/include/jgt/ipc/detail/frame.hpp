#pragma once

#include <jgt/ipc/ipc.hpp>

namespace jgt::ipc::detail {

inline constexpr std::size_t frameHeaderBytes = 4;
Result<std::string> encodeFrame(const Json& value, std::size_t payloadLimit);

} // namespace jgt::ipc::detail
