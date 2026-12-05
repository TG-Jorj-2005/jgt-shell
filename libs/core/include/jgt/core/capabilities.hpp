#pragma once

#include <map>
#include <string>
#include <string_view>

#include <jgt/core/observable.hpp>

namespace jgt::core {

using CapabilitySet = std::map<std::string, Availability, std::less<>>;

inline bool isAvailable(const CapabilitySet& capabilities, std::string_view key) {
    const auto found = capabilities.find(key);
    return found != capabilities.end() && found->second == Availability::Available;
}

} // namespace jgt::core
