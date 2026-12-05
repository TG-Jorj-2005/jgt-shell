#include <jgt/desktop/monitor_key.hpp>

#include <algorithm>
#include <iterator>
#include <map>

namespace jgt::desktop {
namespace {

std::string baseKey(const platform::OutputInfo& output) {
    std::string base;
    for (const auto* field : {&output.make, &output.model, &output.serial}) {
        if (*field) {
            std::ranges::replace_copy(**field, std::back_inserter(base), '|', '_');
        }
        base.push_back('|');
    }
    const auto first = base.find_first_not_of('|');
    return first == base.npos ? std::string{} : base.substr(first, base.find_last_not_of('|') - first + 1);
}

} // namespace

MonitorKeys monitorKeys(std::span<const platform::OutputInfo> outputs,
                       std::set<std::string> ambiguousBases) {
    std::vector<std::string> bases;
    bases.reserve(outputs.size());
    std::map<std::string, std::size_t> counts;
    for (const auto& output : outputs) {
        const auto& base = bases.emplace_back(baseKey(output));
        if (!base.empty() && ++counts[base] == 2) {
            ambiguousBases.insert(base);
        }
    }
    MonitorKeys result{{}, std::move(ambiguousBases)};
    result.keys.reserve(outputs.size());
    for (std::size_t i = 0; i < outputs.size(); ++i) {
        auto& base = bases[i];
        const auto& output = outputs[i];
        if (base.empty()) {
            result.keys.push_back({output.name, MonitorKeyKind::Connector});
        } else if (!output.serial || output.serial->empty() || result.ambiguousBases.contains(base)) {
            result.keys.push_back({std::move(base) + '|' + output.name, MonitorKeyKind::EdidConnector});
        } else {
            result.keys.push_back({std::move(base), MonitorKeyKind::Edid});
        }
    }
    return result;
}

} // namespace jgt::desktop
