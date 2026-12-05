#pragma once

#include <jgt/core/module.hpp>

namespace jgt::extensions {

struct WidgetConfigOption {
    std::string key;
    std::string schemaId;
};

struct WidgetSizeConstraints {
    std::uint32_t minWidth = 0;
    std::uint32_t minHeight = 0;
    std::optional<std::uint32_t> maxWidth;
    std::optional<std::uint32_t> maxHeight;
};

enum class WidgetActivity { WhileVisible, WhileEnabled };

struct WidgetDescriptor {
    std::string id;
    std::vector<std::string> requiredServices;
    std::vector<WidgetConfigOption> configOptions;
    WidgetSizeConstraints size;
    std::vector<std::string> requiredCapabilities;
    std::vector<std::string> optionalCapabilities;
    WidgetActivity activity = WidgetActivity::WhileVisible;
    std::vector<std::string> stateTopics;
};

enum class WidgetRefusalReason { UnknownWidget, ServiceUnavailable, CapabilityUnavailable, FactoryFailed };

struct WidgetRefusal {
    WidgetRefusalReason reason;
    std::string requirement;
    std::optional<Error> error;
};

class WidgetRegistry {
public:
    using Factory = std::move_only_function<Result<std::unique_ptr<core::Module>>() const>;
    using Instance = std::expected<std::unique_ptr<core::Module>, WidgetRefusal>;

    Result<void> add(WidgetDescriptor descriptor, Factory factory);
    const WidgetDescriptor* descriptor(std::string_view id) const noexcept;
    Instance create(std::string_view id, const core::CapabilitySet& services,
                    const core::CapabilitySet& capabilities) const;

private:
    struct Entry {
        WidgetDescriptor descriptor;
        Factory factory;
    };
    std::map<std::string, Entry, std::less<>> entries_;
};

} // namespace jgt::extensions
