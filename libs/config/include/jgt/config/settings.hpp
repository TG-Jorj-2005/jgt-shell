#pragma once

#include <memory>
#include <span>

#include <jgt/config/config.hpp>

namespace jgt::config {

enum class SettingType { Boolean, Integer, Number, Text, NullableText, Choice, TextList, TextMap, Chord };
using SettingValue = std::variant<std::monostate, bool, int, double, std::string,
                                  std::vector<std::string>, std::map<std::string, std::string>>;
struct SettingSpec {
    std::string_view id;
    SettingType type;
    SettingValue defaultValue;
    std::string_view descriptionKey;
    bool perMonitor;
    std::optional<double> minimum = {};
    std::optional<double> maximum = {};
    std::span<const std::string_view> choices = {};
    std::size_t maxLength = 0;
    std::size_t maxItems = 0;
};

std::span<const SettingSpec> settingsSchema();

// Owned by one thread. Readers can retain an immutable snapshot across apply().
class SettingsModel {
public:
    static Result<SettingsModel> open(ConfigStore store);
    SettingsModel(SettingsModel&&) = default;
    SettingsModel& operator=(SettingsModel&&) = default;
    std::shared_ptr<const ConfigSnapshot> current() const noexcept { return current_; }
    Result<SettingValue> get(std::string_view id, std::string_view monitor = {}) const;
    Result<void> set(std::string_view id, SettingValue value, std::string_view monitor = {});
    // A lock deadline bounds the wait for a contended store lock (see ConfigStore::commit).
    Result<void> apply(std::optional<core::MonoTime> lockDeadline = {});
    void revert() noexcept;

private:
    SettingsModel(ConfigStore store, ConfigDocument document, ConfigSnapshot snapshot);
    ConfigStore store_;
    ConfigDocument document_;
    std::shared_ptr<const ConfigSnapshot> current_;
    std::optional<std::string> pending_;
};

} // namespace jgt::config
