#pragma once

#include <span>
#include <string_view>

namespace jgt::theme::detail {

struct BuiltinDocument {
    std::string_view id;
    std::string_view json;
};

std::span<const BuiltinDocument> builtinDocuments() noexcept;

} // namespace jgt::theme::detail
