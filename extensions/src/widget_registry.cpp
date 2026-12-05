#include <jgt/extensions/widget_registry.hpp>

#include <algorithm>

namespace jgt::extensions {

Result<void> WidgetRegistry::add(WidgetDescriptor descriptor, Factory factory) {
    const auto& size = descriptor.size;
    if (descriptor.id.empty() || !factory || entries_.contains(descriptor.id)
        || (size.maxWidth && *size.maxWidth < size.minWidth)
        || (size.maxHeight && *size.maxHeight < size.minHeight)
        || std::ranges::any_of(descriptor.configOptions, [](const WidgetConfigOption& option) {
            return option.key.empty() || option.schemaId.empty();
        })) {
        return fail(ErrorCode::CORE_006, "Invalid or duplicate widget registration");
    }
    try {
        auto id = descriptor.id;
        entries_.emplace(std::move(id), Entry{std::move(descriptor), std::move(factory)});
        return {};
    } catch (const std::bad_alloc&) {
        return fail(ErrorCode::CORE_003, "Could not register widget");
    }
}

const WidgetDescriptor* WidgetRegistry::descriptor(std::string_view id) const noexcept {
    const auto found = entries_.find(id);
    return found == entries_.end() ? nullptr : &found->second.descriptor;
}

WidgetRegistry::Instance WidgetRegistry::create(std::string_view id, const core::CapabilitySet& services,
                                                const core::CapabilitySet& capabilities) const {
    try {
        const auto found = entries_.find(id);
        if (found == entries_.end()) {
            return std::unexpected(WidgetRefusal{WidgetRefusalReason::UnknownWidget, {}, {}});
        }
        for (const auto& service : found->second.descriptor.requiredServices) {
            if (!core::isAvailable(services, service)) {
                return std::unexpected(WidgetRefusal{WidgetRefusalReason::ServiceUnavailable, service, {}});
            }
        }
        for (const auto& capability : found->second.descriptor.requiredCapabilities) {
            if (!core::isAvailable(capabilities, capability)) {
                return std::unexpected(WidgetRefusal{WidgetRefusalReason::CapabilityUnavailable, capability, {}});
            }
        }
        auto instance = found->second.factory();
        if (!instance) {
            return std::unexpected(WidgetRefusal{WidgetRefusalReason::FactoryFailed, {}, instance.error()});
        }
        if (*instance) {
            return std::move(*instance);
        }
        return std::unexpected(WidgetRefusal{WidgetRefusalReason::FactoryFailed, {},
            Error{ErrorCode::CORE_006, "Widget factory returned no instance"}});
    } catch (const std::bad_alloc&) {
        return std::unexpected(WidgetRefusal{WidgetRefusalReason::FactoryFailed, {},
            Error{ErrorCode::CORE_003, "Could not allocate widget"}});
    } catch (...) {
        return std::unexpected(WidgetRefusal{WidgetRefusalReason::FactoryFailed, {},
            Error{ErrorCode::EXT_001, "Widget factory threw"}});
    }
}

} // namespace jgt::extensions
