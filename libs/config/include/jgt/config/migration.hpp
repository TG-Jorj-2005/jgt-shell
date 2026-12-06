#pragma once

#include <jgt/config/config.hpp>

namespace jgt::config {

enum class MigrationMode { Preview, Apply };
enum class MigrationKind { Mapped, Unmapped, Lossy };
enum class MigrationChange { None, Added, Updated };

struct MigrationItem {
    MigrationKind kind;
    std::string source;
    std::string target;
    MigrationChange change = MigrationChange::None;
    std::string_view reason = {};
};

struct MigrationReport {
    std::vector<MigrationItem> items;
    std::size_t omitted = 0;
    bool applied = false;
};

// Only the legacy directory's config.json is read. Preview has no side effects.
Result<MigrationReport> migrateQml(const os::XdgPaths& paths, const std::filesystem::path& sourceDirectory,
                                   MigrationMode mode = MigrationMode::Preview);

} // namespace jgt::config
