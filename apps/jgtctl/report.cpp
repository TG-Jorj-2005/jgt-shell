#include "doctor.hpp"
#include "gpu_probe.hpp"

#include <algorithm>
#include <array>
#include <cerrno>
#include <charconv>
#include <cstdlib>
#include <dirent.h>
#include <fcntl.h>
#include <iostream>
#include <limits.h>
#include <memory>
#include <optional>
#include <signal.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include <jgt/build_info.hpp>
#include <jgt/config/config.hpp>
#include <jgt/config/settings.hpp>
#include <jgt/core/detail/bounded_json.hpp>
#include <jgt/diagnostics/logger.hpp>

namespace jgt::ctl {
namespace {
namespace fs = std::filesystem;
using os::UniqueFd;
using namespace std::chrono_literals;

constexpr std::size_t bundleLimit = 8 * 1024 * 1024;
constexpr std::size_t manifestReserve = 64 * 1024;
constexpr int directoryFlags = O_RDONLY | O_CLOEXEC | O_DIRECTORY | O_NOFOLLOW;
constexpr std::array excluded{
    "Passwords and authentication tokens", "Clipboard contents and history", "Window titles",
    "Notification text", "Wi-Fi SSIDs, BSSIDs and connection names", "Personal paths",
    "Environment dumps", "Unrelated logs", "Core dumps", "Theme files"
};

Result<UniqueFd> openDirectoryTree(const fs::path& path, bool create) {
    auto root = os::openStorageDirectory(path.is_absolute() ? "/" : ".");
    if (!root) return std::unexpected(root.error());
    for (const auto& component : path.relative_path()) {
        if (component.empty()) continue;
        UniqueFd child(::openat(root->get(), component.c_str(), directoryFlags));
        if (!child && errno == ENOENT && create && component != "." && component != "..") {
            if (::mkdirat(root->get(), component.c_str(), 0700) < 0 && errno != EEXIST) {
                return fail(ErrorCode::REPORT_002, "Could not create report storage", errno);
            }
            child.reset(::openat(root->get(), component.c_str(), directoryFlags));
        }
        if (!child) return fail(ErrorCode::REPORT_002, "Could not open directory without following links", errno);
        *root = std::move(child);
    }
    return root;
}

bool ownedDirectory(int fd) {
    struct stat status{};
    return ::fstat(fd, &status) == 0 && status.st_uid == ::geteuid();
}

// The compositor's version reply is free text that a build or a session wrapper can label. Export
// only the dotted numeric version and an optional parenthesized hexadecimal revision after it.
std::optional<std::string> exportedVersion(std::string_view text) {
    const auto digit = [](char c) { return c >= '0' && c <= '9'; };
    const auto start = std::ranges::find_if(text, digit) - text.begin();
    auto end = static_cast<std::size_t>(start);
    while (end < text.size() && (digit(text[end]) || text[end] == '.')) ++end;
    auto version = std::string(text.substr(static_cast<std::size_t>(start), end - static_cast<std::size_t>(start)));
    while (!version.empty() && version.back() == '.') version.pop_back();
    if (version.empty() || version.size() > 32 || version.find("..") != std::string::npos) return std::nullopt;
    const auto rest = text.substr(end);
    if (rest.starts_with(" (")) {
        const auto close = rest.find(')');
        const auto revision = close == std::string_view::npos ? std::string_view{} : rest.substr(2, close - 2);
        const auto hex = [](char c) { return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'); };
        if (revision.size() >= 7 && revision.size() <= 40 && std::ranges::all_of(revision, hex)) {
            version += " (" + std::string(revision) + ')';
        }
    }
    return version;
}

// Another account must not be able to rename the new report directory away and substitute one of
// the user's existing directories before it is opened: the parent is not writable by group or
// others, or it is sticky, so only its owner can rename entries the user owns.
bool protectedParent(int fd) {
    struct stat status{};
    return ::fstat(fd, &status) == 0 && status.st_uid == ::geteuid() &&
           ((status.st_mode & (S_IWGRP | S_IWOTH)) == 0 || (status.st_mode & S_ISVTX) != 0);
}

struct PrivateUmask {
    mode_t previous = ::umask(0077);
    ~PrivateUmask() { ::umask(previous); }
};

struct Bundle {
    Json files = Json::object();
    Json skipped = Json::array();
    std::size_t bytes = 0;
    int fd;

    void skip(std::string_view item, std::string_view reason, std::size_t count = 0) {
        Json info{{"item", item}, {"reason", reason}, {"code", codeId(ErrorCode::REPORT_002)}};
        if (count != 0) info["count"] = count;
        skipped.push_back(std::move(info));
    }

    bool add(const std::string& name, std::string_view contents) {
        if (contents.size() > bundleLimit - manifestReserve - bytes) {
            skip(name, "bundle byte limit");
            return true;
        }
        const auto digest = os::hashContent(contents);
        if (!digest || !os::atomicWriteAt(fd, name, contents)) return false;
        constexpr std::string_view hex = "0123456789abcdef";
        std::string hash;
        for (const auto byte : *digest) {
            hash += hex[byte >> 4U];
            hash += hex[byte & 15U];
        }
        files[name] = {{"size", contents.size()}, {"sha256", hash}};
        bytes += contents.size();
        return true;
    }

    bool json(const std::string& name, const Json& value) {
        return add(name, value.dump(2, ' ', false, Json::error_handler_t::replace) + '\n');
    }
};

Json member(const Json& object, std::string_view key) {
    const auto found = object.find(key);
    return found == object.end() ? Json(nullptr) : *found;
}

Json observations(const Report& report, std::string_view id) {
    for (const auto& check : report.checks) {
        if (check["id"] == id) return check["observed"];
    }
    return nullptr;
}

void copyNumbers(Json& destination, const Json& source, std::initializer_list<const char*> keys) {
    for (const auto* key : keys) {
        const auto found = source.find(key);
        if (found != source.end() && found->is_number() && *found >= 0) destination[key] = *found;
    }
}

Json healthFields(const Json& raw) {
    Json clean = Json::object();
    const auto state = member(raw, "state");
    if (oneOf(state, {"Starting", "Ready", "Degraded", "Failed", "Recovering", "Unavailable", "Disabled"})) {
        clean["state"] = state;
    }
    const auto cause = member(raw, "cause");
    if (oneOf(cause, {"None", "OptionalUnavailable", "Dependency", "Failure"})) clean["cause"] = cause;
    const auto code = member(raw, "code");
    if (code.is_string() && errorCodeFromId(code.get_ref<const std::string&>())) clean["code"] = code;
    else if (raw.contains("code") && code.is_null()) clean["code"] = nullptr;
    const auto recovery = member(raw, "recovery");
    const auto result = member(recovery, "result");
    const auto attempt = member(recovery, "attempt");
    if (attempt.is_number_unsigned() && oneOf(result, {"not-attempted", "succeeded", "failed", "deferred"})) {
        clean["recovery"] = {{"attempt", attempt}, {"result", result}};
    }
    return clean;
}

Json moduleHealth(const Json& raw) {
    Json clean = Json::object();
    for (const auto* key : {"power", "profiles", "network", "bluetooth", "media", "notifications",
                            "tray", "audio", "niri", "wayland", "graphics", "config", "theme", "memory",
                            "extensions", "wallpaper", "supervisor"}) {
        const auto health = raw.find(key);
        if (health != raw.end() && health->is_object()) clean[key] = healthFields(*health);
    }
    return clean;
}

struct ConfigFields {
    std::string_view section;
    std::initializer_list<std::string_view> names;
};

bool configKey(std::string_view section, std::string_view key) {
    static const ConfigFields fields[]{
        {"", {"schemaVersion", "bar", "dock", "wallpaper", "monitors", "shortcuts", "general", "profiles",
              "graphics", "render", "diagnostics", "accessibility", "notifications", "launcher", "clipboard"}},
        {"bar", {"enabled", "reserveSpace", "showDate", "showSeconds", "height", "widthPercent", "marginX",
                 "edgeMargin", "maxWidth", "radius", "position", "widgetOrder", "shadow", "showBranding",
                 "showTray", "clockFormat", "dateFormat", "titleMaxChars", "showAppName"}},
        {"dock", {"enabled", "autoHide", "showRunning", "groupWindows", "position", "iconSize", "hideDelayMs",
                  "triggerSize", "pinnedApps"}},
        {"wallpaper", {"path", "directory", "intervalMinutes", "color", "backgroundColor", "enabled", "shuffle",
                       "fadeMs", "fillMode", "dynamicPalette", "collectionId"}},
        {"general", {"theme"}}, {"profiles", {"graphics", "energy"}},
        {"profiles.graphics", {"mode"}}, {"profiles.energy", {"mode"}},
        {"graphics", {"softwareRendering", "eglVendor"}}, {"render", {"partialRedraw"}},
        {"diagnostics", {"moduleLevels", "verbosity"}},
        {"accessibility", {"reduceMotion", "reducedMotion", "textScale", "highContrast"}},
        {"notifications", {"mode", "toasts", "doNotDisturb", "output"}},
        {"launcher", {"terminal"}}, {"clipboard", {"enabled", "persist", "images"}},
    };
    if (section == "shortcuts") return std::ranges::find(config::shortcutSchema, key, &config::ShortcutSpec::key)
        != config::shortcutSchema.end();
    if (section == "diagnostics.moduleLevels" || section == "diagnostics.verbosity") {
        return diagnostics::moduleId(key).has_value();
    }
    const auto found = std::ranges::find(fields, section, &ConfigFields::section);
    return found != std::end(fields) && std::ranges::find(found->names, key) != found->names.end();
}

bool configEnum(std::string_view field, const Json& value) {
    if (field == "notifications.mode") return oneOf(value, {"bridge", "server", "disabled"});
    if (field.starts_with("diagnostics.moduleLevels.") || field.starts_with("diagnostics.verbosity.")) {
        field = "diagnostics.moduleLevels";
    }
    const auto schema = config::settingsSchema();
    const auto setting = std::ranges::find(schema, field, &config::SettingSpec::id);
    return setting != schema.end() &&
        std::ranges::find(setting->choices, value.get_ref<const std::string&>()) != setting->choices.end();
}

Json sanitizeConfig(const Json& raw, std::string_view field, std::size_t& dropped) {
    if (raw.is_string()) {
        const auto& text = raw.get_ref<const std::string&>();
        if (field == "wallpaper.path" || field == "wallpaper.directory" || text.contains('/')) {
            return "<redacted:path>";
        }
        return configEnum(field, raw) ? raw : Json("<redacted:string>");
    }
    if (raw.is_array()) {
        Json clean = Json::array();
        for (const auto& value : raw) clean.push_back(sanitizeConfig(value, field, dropped));
        return clean;
    }
    if (!raw.is_object()) return raw;
    Json clean = Json::object();
    std::size_t monitor = 0;
    for (const auto& [key, value] : raw.items()) {
        if (field == "monitors") {
            // Monitor keys may contain display names or serial numbers.
            clean["monitor-" + std::to_string(++monitor)] = sanitizeConfig(value, "", dropped);
        } else if (configKey(field, key)) {
            const auto child = field.empty() ? key : std::string(field) + "." + key;
            clean[key] = sanitizeConfig(value, child, dropped);
        } else {
            ++dropped;
        }
    }
    return clean;
}

Json sanitizedConfig(const os::XdgPaths& paths, Bundle& bundle) {
    const auto& path = paths.path(os::XdgDir::Config);
    if (path.empty()) {
        bundle.skip("config.sanitized.json", "config directory unavailable");
        return nullptr;
    }
    const auto deadline = core::deadlineAfter(1s);
    const auto dir = openDirectoryTree(path, false);
    const auto bytes = dir ? os::readFileBoundedAt(dir->get(), "config.json", config::maxBytes, deadline)
                           : Result<std::string>(std::unexpected(dir.error()));
    if (!bytes) {
        if (bytes.error().systemError == ENOENT) return {{"schemaVersion", 1}};
        bundle.skip("config.sanitized.json", bytes.error().systemError == EFBIG ? "byte limit" :
                    bytes.error().systemError == ETIMEDOUT ? "deadline" : "config unreadable");
        return nullptr;
    }
    const auto parsed = core::detail::BoundedJson::parse(*bytes, 24, 16384);
    if (!parsed || !parsed->is_object() || core::MonoClock::now() >= deadline) {
        bundle.skip("config.sanitized.json", "invalid config or collection limit");
        return nullptr;
    }
    std::size_t dropped = 0;
    auto clean = sanitizeConfig(*parsed, "", dropped);
    if (core::MonoClock::now() >= deadline) {
        bundle.skip("config.sanitized.json", "deadline");
        return nullptr;
    }
    if (dropped != 0) bundle.skip("config.sanitized.json", "unknown keys", dropped);
    return clean;
}

fs::path processExecutable(int process) {
    std::array<char, PATH_MAX> bytes{};
    const auto length = ::readlinkat(process, "exe", bytes.data(), bytes.size());
    if (length <= 0 || static_cast<std::size_t>(length) == bytes.size()) return {};
    return fs::path(std::string_view(bytes.data(), static_cast<std::size_t>(length)));
}

// The IPC peer may exit after its reply and its PID may be reused. A /proc/<pid> directory
// descriptor stays bound to one process, so every read goes through it, and it must belong to the
// user and run jgt-shell; otherwise nothing is attributed to the shell.
std::optional<UniqueFd> shellProcess(pid_t pid) {
    if (pid <= 0) return std::nullopt;
    auto process = os::openStorageDirectory(fs::path("/proc") / std::to_string(pid));
    if (!process || !ownedDirectory(process->get())) return std::nullopt;
    const auto exe = processExecutable(process->get());
    if (!exe.is_absolute() || exe.filename() != "jgt-shell") return std::nullopt;
    return std::move(*process);
}

void collectProcessCounts(Json& clean, pid_t pid, Bundle& bundle) {
    const auto deadline = core::deadlineAfter(1s);
    const auto process = shellProcess(pid);
    if (!process) {
        bundle.skip("process counts", "IPC peer process unavailable");
        return;
    }
    const auto status = os::readFileBoundedAt(process->get(), "status", 32 * 1024, deadline);
    if (status) {
        const auto start = status->find("\nThreads:\t");
        if (start != status->npos) {
            const auto digits = std::string_view(*status).substr(start + std::string_view("\nThreads:\t").size());
            unsigned threads = 0;
            const auto parsed = std::from_chars(digits.data(), digits.data() + digits.size(), threads);
            if (parsed.ec == std::errc{} && threads != 0) clean["threads"] = threads;
        }
    }
    if (!clean.contains("threads")) bundle.skip("process threads", "unavailable or collection limit");

    UniqueFd fds(::openat(process->get(), "fd", directoryFlags));
    const auto closeDir = [](DIR* dir) { ::closedir(dir); };
    const std::unique_ptr<DIR, decltype(closeDir)> directory(fds ? ::fdopendir(fds.get()) : nullptr, closeDir);
    if (!directory) {
        bundle.skip("process file descriptors", "unavailable");
        return;
    }
    static_cast<void>(fds.release());
    constexpr std::size_t limit = 65536;
    std::size_t count = 0;
    while (count < limit && core::MonoClock::now() < deadline) {
        errno = 0;
        const auto* entry = ::readdir(directory.get());
        if (!entry) {
            if (errno == 0) clean["fds"] = count;
            break;
        }
        if (entry->d_name[0] != '.') ++count;
    }
    if (!clean.contains("fds")) bundle.skip("process file descriptors", "unavailable or collection limit");
}

Json performance(const Json& status, pid_t pid, Bundle& bundle) {
    Json clean = Json::object();
    copyNumbers(clean, status, {"rss_bytes"});
    const auto render = member(status, "render");
    Json stats = Json::object();
    copyNumbers(stats, render, {"frames_rendered", "full_frames", "partial_frames", "frames_skipped_idle",
                                "draw_calls", "texture_bytes"});
    Json frameCpu = Json::object();
    copyNumbers(frameCpu, member(render, "frame_cpu_us"), {"p50", "p95", "p99", "max", "count", "samples"});
    if (!frameCpu.empty()) stats["frame_cpu_us"] = std::move(frameCpu);
    else bundle.skip("frame CPU percentiles", "unavailable from shell IPC status");
    if (!stats.empty()) clean["render"] = std::move(stats);
    else bundle.skip("render counters", "unavailable from shell IPC status");
    if (!clean.contains("rss_bytes")) bundle.skip("shell RSS", "unavailable from shell IPC status");
    if (pid > 0) collectProcessCounts(clean, pid, bundle);
    else bundle.skip("process counts", "shell IPC peer unavailable");
    return clean;
}

fs::path shellExecutable(pid_t pid) {
    if (const auto process = shellProcess(pid)) return processExecutable(process->get());
    // /proc/self is a kernel symlink to this process, so it is followed here.
    const UniqueFd selfProcess(::open("/proc/self", O_RDONLY | O_CLOEXEC | O_DIRECTORY));
    const auto self = selfProcess ? processExecutable(selfProcess.get()) : fs::path{};
    const auto sibling = self.parent_path() / "jgt-shell";
    if (self.is_absolute() && ::access(sibling.c_str(), X_OK) == 0) return sibling;
    return findTool("jgt-shell");
}

std::optional<int> crashSignal(const Json& value) {
    if (value.is_number_unsigned() && value > 0 && value < NSIG) return value.get<int>();
    const auto* name = value.get_ptr<const std::string*>();
    if (!name || name->size() > 16) return {};
    std::string_view abbreviation(*name);
    if (abbreviation.starts_with("SIG")) abbreviation.remove_prefix(3);
    for (int signal = 1; signal < NSIG; ++signal) {
        const auto* known = ::sigabbrev_np(signal);
        if (known && abbreviation == known) return signal;
    }
    return {};
}

Json crashEntries(pid_t pid, Bundle& bundle) {
    const auto tool = findTool("coredumpctl");
    const auto exe = tool.empty() ? fs::path{} : shellExecutable(pid);
    Json entries = Json::array();
    if (exe.empty()) {
        bundle.skip("coredumpctl summary", tool.empty() ? "tool unavailable" : "shell executable unavailable");
        return entries;
    }
    const auto uid = ::geteuid();
    std::array args{std::string("--no-pager"), std::string("--json=short"), std::string("list"),
                    exe.string(), "COREDUMP_UID=" + std::to_string(uid)};
    const auto result = captureDiagnostic(tool, args, 3s);
    using State = Probe::State;
    if (result.state != State::Complete || result.exitStatus != 0) {
        bundle.skip("coredumpctl summary", result.state == State::TimedOut ? "deadline" :
                    result.state == State::OutputLimit ? "byte limit" : "no matching entries or unavailable");
        return entries;
    }
    const auto rows = core::detail::BoundedJson::parse(result.bytes, 8, 4096);
    if (!rows || !rows->is_array()) {
        bundle.skip("coredumpctl summary", "invalid output or collection limit");
        return entries;
    }
    std::size_t discarded = 0;
    for (const auto& row : *rows) {
        const auto time = member(row, "time");
        const auto signal = crashSignal(member(row, "sig"));
        if (member(row, "exe") != exe.native() || member(row, "uid") != uid ||
            !(time.is_number_unsigned() || timestamp(time)) || !signal) {
            ++discarded;
            continue;
        }
        entries.push_back({{"timestamp", time}, {"signal", *signal}, {"executable", "jgt-shell"}});
    }
    if (discarded != 0) bundle.skip("coredumpctl summary", "invalid or unrelated entries", discarded);
    return entries;
}

std::string summary(const Json& build, const Json& system, const Json& graphics, const Json& health,
                    const ReportLogs& logs, const Json& recovery, const Bundle& bundle) {
    std::string text = "# JGT Shell support bundle\n\nInspect the files before sharing. Nothing was uploaded.\n";
    const auto section = [&](std::string_view title, const Json& data) {
        text += "\n## ";
        text += title;
        text += "\n\n```json\n" + data.dump(2, ' ', false, Json::error_handler_t::replace) + "\n```\n";
    };
    section("Build", build);
    section("System", system);
    section("Graphics", graphics);
    section("Module health", health);
    Json counts = Json::object();
    std::string_view lines(logs.bytes);
    while (!lines.empty()) {
        const auto end = lines.find('\n');
        if (end == lines.npos) break;
        const auto record = core::detail::BoundedJson::parse(lines.substr(0, end), 8);
        if (record && (*record)["code"] != "-") {
            const auto& code = (*record)["code"].get_ref<const std::string&>();
            counts[code] = counts.value(code, std::size_t{0}) + 1;
        }
        lines.remove_prefix(end + 1);
    }
    section("Recent error codes by count", counts);
    section("Recovery history", recovery);
    text += "\n## Included\n\n";
    for (const auto& [name, info] : bundle.files.items()) {
        text += "- `" + name + "`\n";
    }
    text += "- `manifest.json` records hashes, collection limits and skipped items.\n";
    text += "- `REPORT.md` summarizes the bundle.\n\n## Excluded\n\n";
    for (const auto* category : excluded) text += "- " + std::string(category) + "\n";
    text += "\nThese categories are excluded to avoid sharing private content or unrelated user data.\n";
    text += "\n## Residual privacy risks\n\nTimestamps, hardware vendor IDs, system versions and error-code "
            "timelines can identify a machine or correlate activity. Review every file before sharing.\n";
    return text;
}

int usageReport() {
    std::cerr << "Usage: jgtctl report create --redact [--output DIR] [--probe-graphics]\n"
                 "Unredacted bundles are not supported.\n";
    return Usage;
}

int reportFailure(std::string_view message) {
    std::cerr << codeId(ErrorCode::REPORT_003) << ' ' << message << '\n';
    return Errors;
}

} // namespace

int createReport(const os::XdgPaths& paths, std::span<char* const> args) {
    if (args.empty() || std::string_view(args.front()) != "create") return usageReport();
    bool redacted = false;
    bool probe = false;
    fs::path output;
    for (std::size_t i = 1; i < args.size(); ++i) {
        const std::string_view arg(args[i]);
        if (arg == "--redact" && !redacted) redacted = true;
        else if (arg == "--probe-graphics" && !probe) probe = true;
        else if (arg == "--output" && output.empty() && i + 1 < args.size() && args[i + 1][0] != '\0' &&
                 !std::string_view(args[i + 1]).starts_with("--")) {
            output = args[++i];
        } else return usageReport();
    }
    if (!redacted) return usageReport();
    const PrivateUmask privatePermissions;
    const auto generated = utc(std::time(nullptr));
    if (generated.empty()) return reportFailure("Could not timestamp support bundle");
    const bool defaultOutput = output.empty();
    if (defaultOutput) {
        const auto& state = paths.path(os::XdgDir::State);
        if (state.empty()) return reportFailure("State directory is unavailable");
        auto stamp = generated;
        std::erase_if(stamp, [](char c) { return c == '-' || c == ':'; });
        output = state / "reports" / ("jgt-report-" + stamp);
    }
    while (output.has_relative_path() && !output.has_filename()) output = output.parent_path();
    const auto name = output.filename();
    if (name.empty() || name == "." || name == "..") return usageReport();
    const auto parent = openDirectoryTree(output.parent_path(), defaultOutput);
    if (!parent || !protectedParent(parent->get())) {
        return reportFailure("Report parent is missing, unowned, writable by others or contains a symlink");
    }
    if (::mkdirat(parent->get(), name.c_str(), 0700) != 0) {
        return reportFailure(errno == EEXIST ? "Report output already exists" : "Could not create report directory");
    }
    const UniqueFd directory(::openat(parent->get(), name.c_str(), directoryFlags));
    if (!directory || !ownedDirectory(directory.get()) || ::fchmod(directory.get(), 0700) != 0) {
        return reportFailure("Could not secure the report directory");
    }
    Bundle bundle{.fd = directory.get()};

    const Json build{{"version", build::version}, {"revision", build::revision}, {"build_type", build::type},
                     {"compiler", build::compiler}};
    pid_t peerPid = 0;
    const auto live = shellStatus(paths, &peerPid);
    if (!live) bundle.skip("shell IPC status", shellOffline(live.error()) ? "shell offline" : "status unavailable");
    const Json status = live ? *live : Json::object();
    Report checks;
    reportMachineChecks(checks);
    reportGraphicsChecks(checks, live, probe);
    Json system = Json::object();
    const auto os = observations(checks, "os.release");
    for (const auto* field : {"NAME", "VERSION_ID", "kernelRelease"}) {
        if (os.contains(field)) system[field] = os[field];
    }
    if (!system.contains("NAME") || !system.contains("VERSION_ID") || !system.contains("kernelRelease")) {
        bundle.skip("OS release", "unavailable or collection limit");
    }
    const auto niri = observations(checks, "niri.version");
    const auto niriVersion = member(niri, "version");
    const auto exported = niriVersion.is_string() ? exportedVersion(niriVersion.get_ref<const std::string&>()) :
                                                    std::nullopt;
    if (exported) system["niriVersion"] = *exported;
    else bundle.skip("niri version", "unavailable");
    const auto* display = std::getenv("WAYLAND_DISPLAY");
    system["waylandDisplayPresent"] = display && display[0] != '\0';

    auto hardware = observations(checks, "hardware.capacity");
    const auto drm = observations(checks, "hardware.drm");
    hardware["drm"] = member(drm, "devices");
    if (member(drm, "limited") == true) bundle.skip("DRM devices", "collection limit");
    if (hardware["memTotalKiB"].is_null() || hardware["onlineCpus"].is_null()) {
        bundle.skip("hardware capacity", "unavailable");
    }
    Json graphics = healthFields(member(status, "graphics_health"));
    if (!graphics.contains("state")) graphics["state"] = nullptr;
    const auto vendor = member(observations(checks, "graphics.shell-health"), "vendorSelection");
    if (!vendor.is_null()) graphics["vendorSelection"] = vendor;
    for (const auto& check : checks.checks) {
        if (check["id"] != "graphics.egl-gles") continue;
        graphics["probe"] = {{"status", check["status"]}, {"observed", check["observed"]}, {"code", check["code"]}};
        if (check["status"] != "ok") bundle.skip("graphics probe", "unavailable or collection limit");
    }
    if (!probe) bundle.skip("graphics probe", "opt-in required");
    if (graphics["state"].is_null() || vendor.is_null()) {
        bundle.skip("live graphics health or vendor selection", "unavailable from shell IPC status");
    }

    const auto health = moduleHealth(member(status, "health"));
    if (health.empty()) bundle.skip("module health", "unavailable from shell IPC status");
    const auto config = sanitizedConfig(paths, bundle);
    const auto logs = reportLogs(paths, member(status, "recent_logs"));
    if (logs.invalidLines != 0) bundle.skip("logs.jsonl", "invalid lines", logs.invalidLines);
    if (logs.droppedFields != 0) bundle.skip("logs.jsonl", "fields outside allowlist", logs.droppedFields);
    if (logs.limited) bundle.skip("logs.jsonl", "collection limit");
    if (logs.unreadable) bundle.skip("logs.jsonl", "log source unreadable");
    if (logs.source.empty()) bundle.skip("logs.jsonl", "log source unavailable");

    const auto recovery = reportRecovery(paths);
    const auto& history = recovery["history"];
    if (history.value("invalidLines", std::size_t{0}) != 0) {
        bundle.skip("recovery history", "invalid lines", history["invalidLines"].get<std::size_t>());
    }
    if (history.value("limited", false)) bundle.skip("recovery history", "record limit");
    if (history["state"] == "unreadable" || recovery["startupState"] == "unreadable" ||
        recovery["startupState"] == "invalid" || recovery["crashMarker"]["present"].is_null()) {
        bundle.skip("recovery state", "invalid, unavailable or collection limit");
    }
    if (recovery["crashMarker"]["present"] == true && !recovery["crashMarker"].contains("signal")) {
        bundle.skip("crash marker signal", "invalid, unavailable or collection limit");
    }
    Json crash{{"marker", recovery["crashMarker"]}, {"coredumps", crashEntries(live ? peerPid : 0, bundle)}};
    const auto exit = member(recovery["startup"], "lastExit");
    if (oneOf(member(exit, "kind"), {"crash", "watchdog"})) crash["lastExit"] = exit;
    const auto counters = performance(status, live ? peerPid : 0, bundle);
    if (!bundle.json("build.json", build) || !bundle.json("system.json", system) ||
        !bundle.json("hardware.json", hardware) || !bundle.json("graphics.json", graphics) ||
        !bundle.json("health.json", health) || !bundle.json("config.sanitized.json", config) ||
        !bundle.add("logs.jsonl", logs.bytes) || !bundle.json("performance.json", counters) ||
        !bundle.json("recovery.json", recovery) || !bundle.json("crash.json", crash) ||
        !bundle.add("REPORT.md", summary(build, system, graphics, health, logs, recovery, bundle))) {
        return reportFailure("Could not write support bundle");
    }
    const Json manifest{{"schema", "jgt.report.v1"}, {"generated", generated},
                        {"jgtctl", {{"version", build::version}, {"revision", build::revision}}},
                        {"logSource", logs.source.empty() ? Json(nullptr) : Json(logs.source)},
                        {"files", bundle.files}, {"excluded", excluded}, {"skipped", bundle.skipped}};
    const auto contents = manifest.dump(2) + '\n';
    if (contents.size() > manifestReserve || !os::atomicWriteAt(directory.get(), "manifest.json", contents)) {
        return reportFailure("Could not write support bundle manifest");
    }
    std::cout << codeId(ErrorCode::REPORT_001) << " Local support bundle created at " << redact(output.string())
              << "\n- manifest.json\n";
    for (const auto& [file, info] : bundle.files.items()) std::cout << "- " << file << '\n';
    std::cout << "Review the files before sharing. Nothing was uploaded.\n";
    return Ok;
}

} // namespace jgt::ctl
