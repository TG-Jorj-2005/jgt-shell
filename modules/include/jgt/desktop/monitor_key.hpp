#pragma once

#include <set>
#include <span>

#include <jgt/platform/compositor.hpp>

namespace jgt::desktop {

enum class MonitorKeyKind { Connector, Edid, EdidConnector };

struct MonitorKey {
    std::string value;
    MonitorKeyKind kind;
};

struct MonitorKeys {
    std::vector<MonitorKey> keys; // Same order as the connected outputs.
    std::set<std::string> ambiguousBases;
};

MonitorKeys monitorKeys(std::span<const platform::OutputInfo>,
                       std::set<std::string> ambiguousBases = {});

} // namespace jgt::desktop
