#include "doctor.hpp"
#include "gpu_probe.hpp"

#include <algorithm>
#include <array>
#include <cerrno>
#include <charconv>
#include <cstdlib>
#include <fcntl.h>
#include <iostream>
#include <sstream>
#include <sys/utsname.h>
#include <unistd.h>

#include <jgt/build_info.hpp>
#include <jgt/config/config.hpp>
#include <jgt/diagnostics/logger.hpp>
#include <jgt/theme/theme.hpp>

namespace jgt::ctl {
namespace {
namespace fs = std::filesystem;

constexpr std::array modules{"os", "hardware", "graphics", "wayland", "niri", "deps", "audio",
    "network", "bluetooth", "config", "themes", "extensions", "install", "services", "resources", "recovery"};

struct Options {
    bool full = false;
    bool json = false;
    bool fix = false;
    bool dryRun = false;
    std::string_view module;

    bool includes(std::string_view name) const { return module.empty() || module == name; }
};

std::optional<Options> options(std::span<char* const> args) {
    Options flags;
    for (std::size_t i = 0; i < args.size(); ++i) {
        const std::string_view arg(args[i]);
        if (arg == "--full" && !flags.full) flags.full = true;
        else if (arg == "--json" && !flags.json) flags.json = true;
        else if (arg == "--fix" && !flags.fix) flags.fix = true;
        else if (arg == "--dry-run" && !flags.dryRun) flags.dryRun = true;
        else if (arg == "--module" && flags.module.empty() && i + 1 < args.size()) {
            flags.module = args[++i];
            if (flags.module == "theme") flags.module = "themes";
            if (std::ranges::find(modules, flags.module) == modules.end()) return {};
        } else {
            return {};
        }
    }
    if ((flags.full && !flags.module.empty()) || (flags.dryRun && !flags.fix)) return {};
    return flags;
}

std::string readText(const fs::path& path, std::size_t limit, std::optional<core::MonoTime> deadline = {}) {
    auto bytes = os::readFileBounded(path, limit, deadline);
    return bytes ? std::move(*bytes) : std::string{};
}

void checkOs(Report& report, std::optional<core::MonoTime> deadline = {}) {
    auto bytes = readText("/etc/os-release", 16384, deadline);
    if (bytes.empty()) bytes = readText("/usr/lib/os-release", 16384, deadline);
    std::istringstream lines(bytes);
    Json observed = Json::object();
    for (std::string line; std::getline(lines, line);) {
        const auto equals = line.find('=');
        if (equals == line.npos) continue;
        const auto name = std::string_view(line).substr(0, equals);
        if (name != "NAME" && name != "VERSION" && name != "VERSION_ID") continue;
        auto value = line.substr(equals + 1, 256);
        if (value.size() >= 2 && (value.front() == '"' || value.front() == '\'') &&
            value.back() == value.front()) value = value.substr(1, value.size() - 2);
        if (value.find_first_of("/\\") == value.npos) observed[std::string(name)] = std::move(value);
    }
    utsname info{};
    if (::uname(&info) == 0) observed["kernelRelease"] = info.release;
    const bool complete = observed.contains("NAME") && observed.contains("kernelRelease");
    report.check("os", "os.release", complete ? Status::Ok : Status::Unavailable, std::move(observed));
}

Json memoryValue(std::string_view meminfo, std::string_view name) {
    const auto start = meminfo.find(name);
    if (start == meminfo.npos) return nullptr;
    auto value = meminfo.substr(start + name.size());
    const auto first = value.find_first_not_of(" \t");
    if (first == value.npos) return nullptr;
    value.remove_prefix(first);
    std::uint64_t number = 0;
    const auto result = std::from_chars(value.data(), value.data() + value.size(), number);
    return result.ec == std::errc{} ? Json(number) : Json(nullptr);
}

void checkHardware(Report& report, std::string_view memory, std::optional<core::MonoTime> deadline = {}) {
    const auto cpu = ::sysconf(_SC_NPROCESSORS_ONLN);
    const auto total = memoryValue(memory, "MemTotal:");
    report.check("hardware", "hardware.capacity", cpu > 0 && !total.is_null() ? Status::Ok : Status::Unavailable,
                 {{"onlineCpus", cpu > 0 ? Json(cpu) : Json(nullptr)}, {"memTotalKiB", total}});
    Json drm = Json::array();
    std::error_code ec;
    std::size_t inspected = 0;
    bool limited = false;
    for (fs::directory_iterator it("/sys/class/drm", ec), end; !ec && it != end; it.increment(ec)) {
        if (deadline && (++inspected > 4096 || core::MonoClock::now() >= *deadline || drm.size() == 64)) {
            limited = true;
            break;
        }
        const auto name = it->path().filename().native();
        if (!name.starts_with("card") || name.size() == 4 ||
            name.find_first_not_of("0123456789", 4) != name.npos) continue;
        // The kernel creates card and device symlinks in sysfs. Open that
        // directory once, then read only these two attributes without following links.
        const os::UniqueFd device(::open((it->path() / "device").c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC));
        if (!device) continue;
        const auto vendorValue = os::readFileBoundedAt(device.get(), "vendor", 4096, deadline);
        if (!vendorValue) {
            limited |= vendorValue.error().systemError == EFBIG || vendorValue.error().systemError == ETIMEDOUT;
            continue;
        }
        auto vendor = *vendorValue;
        if (vendor.ends_with('\n')) vendor.pop_back();
        if (vendor.size() != 6 || !vendor.starts_with("0x") ||
            vendor.find_first_not_of("0123456789abcdefABCDEF", 2) != vendor.npos) continue;
        const auto boot = os::readFileBoundedAt(device.get(), "boot_vga", 4096, deadline);
        if (!boot) limited |= boot.error().systemError == EFBIG || boot.error().systemError == ETIMEDOUT;
        Json bootVga = nullptr;
        if (boot && (*boot == "1\n" || *boot == "0\n")) bootVga = (*boot == "1\n");
        drm.push_back({{"vendor", vendor}, {"bootVga", bootVga}});
        if (drm.size() == 64 && !deadline) break;
    }
    // Decide the status before moving: argument evaluation order is unspecified.
    const auto status = drm.empty() ? Status::Unavailable : Status::Ok;
    Json observed{{"devices", std::move(drm)}};
    if (limited || (deadline && core::MonoClock::now() >= *deadline)) observed["limited"] = true;
    report.check("hardware", "hardware.drm", status, std::move(observed));
}

Json pressure(std::string_view line) {
    constexpr std::string_view key = "avg10=";
    const auto start = line.find(key);
    if (start == line.npos) return nullptr;
    const auto number = line.substr(start + key.size());
    double result = 0;
    const auto parsed = std::from_chars(number.data(), number.data() + number.size(), result);
    return parsed.ec == std::errc{} && result >= 0 && result <= 100 ? Json(result) : Json(nullptr);
}

void checkResources(Report& report, std::string_view memory, const Result<Json>& shell) {
    std::istringstream lines(readText("/proc/pressure/memory", 4096));
    Json some = nullptr;
    Json full = nullptr;
    for (std::string line; std::getline(lines, line);) {
        if (line.starts_with("some ")) some = pressure(line);
        if (line.starts_with("full ")) full = pressure(line);
    }
    const auto available = memoryValue(memory, "MemAvailable:");
    report.check("resources", "resources.memory", available.is_null() ? Status::Unavailable : Status::Ok,
                 {{"memAvailableKiB", available}, {"pressureSomeAvg10", some}, {"pressureFullAvg10", full}});
    const auto rss = shell && shell->is_object() ? shell->value("rss_bytes", Json(nullptr)) : Json(nullptr);
    report.check("resources", "resources.shell-rss", rss.is_number_unsigned() ? Status::Ok : Status::Unavailable,
                 {{"rssBytes", rss.is_number_unsigned() ? rss : Json(nullptr)}});
}

void checkConfig(Report& report, const Result<config::LoadedConfig>& active) {
    if (!active) {
        report.check("config", "config.active", Status::Error, "Configuration could not be inspected",
                     "Run jgtctl config validate.", active.error().code);
        return;
    }
    const auto source = active->source == config::Source::Defaults ? "defaults" :
        active->source == config::Source::LastKnownGood ? "last-known-good" : "active";
    const auto issue = std::ranges::find_if(active->issues, [](const auto& entry) { return !entry.warning; });
    const auto severity = !active->valid() ? Status::Error :
        active->issues.empty() ? Status::Ok : Status::Warning;
    const auto code = issue != active->issues.end() ? std::optional(issue->code) :
        active->issues.empty() ? std::nullopt : std::optional(active->issues.front().code);
    report.check("config", "config.active", severity,
                 {{"source", source}, {"valid", active->valid()}, {"issues", active->issues.size()}},
                 active->issues.empty() ? "" : "Run jgtctl config validate.", code);
}

void checkThemes(Report& report, const os::XdgPaths& paths, std::string_view name, const Result<Json>& shell) {
    const auto& data = paths.path(os::XdgDir::Data);
    const auto directory = data.empty() ? fs::path{} : data / "themes";
    const auto& state = paths.path(os::XdgDir::State);
    const theme::ThemeEngine engine(directory, state.empty() ? fs::path{} : state / "theme");
    const auto live = shell ? shell->value("theme", Json(nullptr)) : Json(nullptr);
    const auto id = live.is_object() ? live.value("id", Json(nullptr)) : Json(nullptr);
    const bool liveSelection = token(id, 128, "._-:");
    const auto selected = liveSelection ? id.get<std::string_view>() : name;
    const auto active = engine.active().id == selected ? engine.active() : engine.resolve(selected);
    const auto severity = !active.valid() ? Status::Error :
        active.issues.empty() ? Status::Ok : Status::Warning;
    report.check("themes", "themes.active", severity,
                 {{"valid", active.valid()}, {"issues", active.issues.size()},
                  {"selection", liveSelection ? "live" : "configured"}},
                 active.issues.empty() ? "" : "Select or repair a validated theme.",
                 active.issues.empty() ? std::nullopt : std::optional(active.issues.front().code));
    std::size_t count = 0;
    std::size_t invalid = 0;
    std::size_t scanned = 0;
    std::error_code ec;
    if (!directory.empty()) {
        for (fs::directory_iterator it(directory, ec), end; !ec && it != end && scanned < 1024;
             it.increment(ec), ++scanned) {
            if (it->path().extension() != ".json") continue;
            ++count;
            if (!engine.importTheme(it->path())) ++invalid;
        }
    }
    const bool complete = scanned < 1024 && (!ec || ec == std::errc::no_such_file_or_directory);
    report.check("themes", "themes.user", invalid ? Status::Warning :
                 complete && !directory.empty() ? Status::Ok : Status::Unavailable,
                 {{"count", count}, {"invalid", invalid}, {"complete", complete && !directory.empty()}},
                 invalid ? "Review invalid user themes." : "");
}

void checkInstall(Report& report, const Result<Json>& shell) {
    std::error_code ec;
    const auto self = fs::read_symlink("/proc/self/exe", ec);
    const auto sibling = self.parent_path() / "jgt-shell";
    const bool installed = !ec && fs::is_regular_file(sibling, ec) && ::access(sibling.c_str(), X_OK) == 0;
    report.check("install", "install.sibling", installed ? Status::Ok : Status::Warning,
                 {{"shellExecutableBesideCli", installed}}, installed ? "" : "Check the installation layout.");
    const auto revision = shell && shell->is_object() ? shell->value("revision", Json(nullptr)) : Json(nullptr);
    const bool shellKnown = token(revision, 64, "") && revision != "unknown";
    const bool known = shellKnown && build::revision != "unknown";
    const bool matches = known && revision == build::revision;
    report.check("install", "install.revision", !known ? Status::Unavailable :
                 matches ? Status::Ok : Status::Warning,
                 {{"cli", build::revision}, {"shell", shellKnown ? revision : Json(nullptr)}},
                 known && !matches ? "Use the CLI from the same build as the shell." : "");
}

Json vendorSelectionDetail(const Json& status) {
    const auto selection = status.find("egl_selection");
    if (selection == status.end() || !selection->is_object()) {
        return {};
    }
    const auto token = [&](const char* key) -> std::string_view {
        const auto value = selection->find(key);
        return value != selection->end() && value->is_string() ?
            std::string_view(value->get_ref<const std::string&>()) : std::string_view{};
    };
    const auto policy = token("policy");
    const auto driver = token("main_device_driver");
    const auto vendor = token("vendor");
    const auto reason = token("reason");
    constexpr std::array reasons{"pending", "system-policy", "user-environment",
        "feedback-unavailable", "driver-unknown", "nvidia-driver", "driver-not-allowlisted",
        "mesa-manifest-unavailable", "mesa-driver", "mesa-policy", "environment-update-failed"};
    const bool pending = reason == "pending" && selection->contains("vendor") && (*selection)["vendor"].is_null();
    if ((policy != "auto" && policy != "system" && policy != "mesa") ||
        (!pending && vendor != "system" && vendor != "mesa") ||
        driver.empty() || driver.size() > 64 ||
        driver.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_-") != driver.npos ||
        std::ranges::find(reasons, reason) == reasons.end()) {
        return {};
    }
    return {{"policy", policy}, {"main_device_driver", driver},
        {"vendor", pending ? Json(nullptr) : Json(vendor)}, {"reason", reason}};
}

void checkLiveGraphics(Report& report, const Result<Json>& status) {
    Json health = status ? status->value("graphics_health", Json(nullptr)) : Json(nullptr);
    const auto state = health.is_object() ? health.value("state", Json(nullptr)) : Json(nullptr);
    constexpr auto id = "graphics.shell-health";
    if (!oneOf(state, {"Starting", "Ready", "Degraded", "Failed", "Recovering", "Unavailable", "Disabled"})) {
        report.check("graphics", id, Status::Unavailable, {{"state", nullptr}});
        return;
    }

    Json observed{{"state", state}, {"vendorSelection", vendorSelectionDetail(*status)}};
    const auto cause = health.value("cause", Json(nullptr));
    if (oneOf(cause, {"None", "OptionalUnavailable", "Dependency", "Failure"})) observed["cause"] = cause;
    const auto recovery = health.value("recovery", Json(nullptr));
    if (recovery.is_object()) {
        const auto attempt = recovery.value("attempt", Json(nullptr));
        const auto result = recovery.value("result", Json(nullptr));
        if (attempt.is_number_unsigned() && oneOf(result, {"not-attempted", "succeeded", "failed", "deferred"})) {
            observed["recovery"] = {{"attempt", attempt}, {"result", result}};
        }
    }
    std::optional<ErrorCode> code;
    const auto reason = health.value("code", Json(nullptr));
    if (reason.is_string() && reason.get_ref<const std::string&>().starts_with("JGT-GPU-")) {
        code = errorCodeFromId(reason.get_ref<const std::string&>());
    }
    const auto severity = state == "Failed" ? Status::Error : state == "Ready" ? Status::Ok :
        state == "Disabled" || (state == "Unavailable" && cause == "OptionalUnavailable") ? Status::Unavailable :
        Status::Warning;
    report.check("graphics", id, severity, std::move(observed),
                 severity == Status::Error || severity == Status::Warning ? "Review shell graphics diagnostics." : "", code);
}

void checkGraphics(Report& report, bool enabled) {
    if (!enabled) {
        report.check("graphics", "graphics.egl-gles", Status::Skipped, "EGL/GLES probe was skipped",
                     "Run jgtctl doctor --module graphics for the isolated probe.");
        return;
    }
    const auto probe = runGpuProbe();
    using State = Probe::State;
    const auto observed = [&](std::string_view message) {
        return Json{{"summary", message}, {"exitStatus", probe.exitStatus ? Json(*probe.exitStatus) : Json(nullptr)},
                    {"eglVersion", probe.eglVersion}, {"glesVersion", probe.glesVersion},
                    {"softwareRenderer", probe.state == State::Complete && probe.exitStatus == 0
                        ? Json(probe.software) : Json(nullptr)}};
    };
    constexpr auto id = "graphics.egl-gles";
    constexpr auto action = "Review the graphics initialization evidence.";
    switch (probe.state) {
    case State::Missing:
        report.check("graphics", id, Status::Unavailable, observed("Graphics probe is unavailable"));
        break;
    case State::SpawnFailed:
        report.check("graphics", id, Status::Error, observed("Graphics probe could not be started or reaped"),
                     action, ErrorCode::DOCTOR_001);
        break;
    case State::TimedOut:
        report.check("graphics", id, Status::Error, observed("Graphics probe exceeded its deadline"), action, ErrorCode::GPU_001);
        break;
    case State::OutputLimit:
        report.check("graphics", id, Status::Error, observed("Graphics probe exceeded its output limit"), action, ErrorCode::GPU_001);
        break;
    case State::InvalidOutput:
        report.check("graphics", id, Status::Error, observed("Graphics probe returned an invalid report"), action, ErrorCode::GPU_001);
        break;
    case State::Complete:
        if (probe.exitStatus != 0) {
            const bool unavailable = probe.exitStatus == 1;
            report.check("graphics", id, unavailable ? Status::Unavailable : Status::Error,
                         observed("Graphics probe reported an unavailable EGL or GLES path"), action,
                         unavailable ? std::nullopt : std::optional(ErrorCode::GPU_001));
        } else {
            report.check("graphics", id, Status::Ok, observed("Graphics probe completed"));
        }
        break;
    }
}

} // namespace

void reportMachineChecks(Report& report) {
    checkOs(report, core::deadlineAfter(std::chrono::seconds(1)));
    const auto deadline = core::deadlineAfter(std::chrono::seconds(1));
    checkHardware(report, readText("/proc/meminfo", 32 * 1024, deadline), deadline);
    checkNiri(report);
}

void reportGraphicsChecks(Report& report, const Result<Json>& status, bool probe) {
    checkLiveGraphics(report, status);
    if (probe) checkGraphics(report, true);
}

std::string_view codeId(ErrorCode code) {
    const auto* entry = errorInfo(code);
    return entry ? entry->id : "";
}

bool shellOffline(const Error& error) {
    return error.code == ErrorCode::IPC_001 &&
        (error.systemError == ENOENT || error.systemError == ECONNREFUSED);
}

Result<Json> requestShell(const os::XdgPaths& paths, std::string_view method, const Json& params, pid_t* peerPid) {
    const auto& runtime = paths.path(os::XdgDir::Runtime);
    std::error_code ec;
    // Confirm absence without a connect attempt where the sandbox denies socket access.
    if (!runtime.empty() && fs::symlink_status(runtime / "ipc.sock", ec).type() == fs::file_type::not_found &&
        (!ec || ec == std::errc::no_such_file_or_directory)) {
        return fail(ErrorCode::IPC_001, "Shell IPC socket is absent", ENOENT);
    }
    return ipc::request(paths, method, params, std::chrono::seconds(2), peerPid);
}

Result<Json> shellStatus(const os::XdgPaths& paths, pid_t* peerPid) {
    auto status = requestShell(paths, "status", Json::object(), peerPid);
    if (status && !status->is_object()) return fail(ErrorCode::IPC_004, "Shell status reply is invalid");
    return status;
}

std::string utc(std::time_t time) {
    std::tm broken{};
    std::array<char, 32> output{};
    if (!::gmtime_r(&time, &broken) || !std::strftime(output.data(), output.size(), "%Y-%m-%dT%H:%M:%SZ", &broken)) return {};
    return output.data();
}

std::string redact(std::string_view value) {
    const auto* home = std::getenv("HOME");
    return diagnostics::redactHome(value, home && home[0] == '/' ? home : "");
}

Json redactJson(Json value) {
    if (value.is_string()) return redact(value.get_ref<const std::string&>());
    if (value.is_array()) for (auto& item : value) item = redactJson(std::move(item));
    if (value.is_object()) {
        Json clean = Json::object();
        for (auto& [key, item] : value.items()) clean[redact(key)] = redactJson(std::move(item));
        return clean;
    }
    return value;
}

void printJson(const Json& value) {
    std::cout << value.dump(-1, ' ', true, Json::error_handler_t::replace) << '\n';
}

bool oneOf(const Json& value, std::initializer_list<std::string_view> options) {
    return value.is_string() && std::ranges::find(options, value.get_ref<const std::string&>()) != options.end();
}

bool token(const Json& value, std::size_t limit, std::string_view punctuation) {
    if (!value.is_string()) return false;
    const auto& str = value.get_ref<const std::string&>();
    return !str.empty() && str.size() <= limit && std::ranges::all_of(str, [&](char c) {
        return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
            punctuation.find(c) != punctuation.npos;
    });
}

bool timestamp(const Json& value) {
    if (!value.is_string()) return false;
    const auto& str = value.get_ref<const std::string&>();
    if (str.size() < 20 || str.size() > 30 || str[4] != '-' || str[7] != '-' || str[10] != 'T' ||
        str[13] != ':' || str[16] != ':' || str.back() != 'Z') return false;
    for (std::size_t i = 0; i + 1 < str.size(); ++i) {
        if (i == 4 || i == 7 || i == 10 || i == 13 || i == 16 || (i == 19 && str.size() > 21 && str[i] == '.')) continue;
        if (str[i] < '0' || str[i] > '9') return false;
    }
    return str.size() == 20 || (str.size() >= 22 && str[19] == '.');
}

void Report::check(std::string_view module, std::string_view id, Status status, Json observed,
                   std::string_view action, std::optional<ErrorCode> code) {
    constexpr std::array names{"ok", "warning", "error", "unavailable", "skipped"};
    if (status == Status::Error) exit = Errors;
    if (status == Status::Warning) exit = std::max(exit, static_cast<int>(Warning));
    checks.push_back({{"id", id}, {"module", module}, {"status", names[static_cast<std::size_t>(status)]},
                      {"code", code ? Json(codeId(*code)) : Json(nullptr)},
                      {"observed", redactJson(std::move(observed))}, {"action", action}});
}

int doctor(const os::XdgPaths& paths, std::span<char* const> args) {
    const auto flags = options(args);
    if (!flags) {
        std::cerr << "Usage: jgtctl doctor [--full | --module NAME] [--json] [--fix --dry-run]\n";
        return Usage;
    }
    if (flags->fix && !flags->dryRun) {
        std::cerr << "Use jgtctl doctor --fix --dry-run to preview. Explicit repairs include "
                     "jgtctl recovery restore --last-known-good and jgtctl recovery safe-mode --clear.\n";
        return Usage;
    }

    const auto includes = [&](std::string_view name) { return flags->includes(name); };
    Report report;
    Result<Json> shell = fail(ErrorCode::IPC_001, "Shell status was not requested");
    if (includes("install") || includes("resources") || includes("extensions") || includes("graphics") || includes("themes")) {
        shell = shellStatus(paths);
        // Doctor can evaluate offline facts without the shell. Only commands
        // requiring a live shell use exit 4 when its socket is unavailable.
        if (flags->module.empty()) {
            report.check("ipc", "ipc.status", shell ? Status::Ok : Status::Unavailable,
                         {{"responded", shell.has_value()}}, "", shell ? std::nullopt : std::optional(shell.error().code));
        }
    }
    const auto memory = includes("hardware") || includes("resources") ? readText("/proc/meminfo", 16384) : std::string{};
    if (includes("os")) checkOs(report);
    if (includes("hardware")) checkHardware(report, memory);
    if (includes("graphics")) {
        checkLiveGraphics(report, shell);
        checkGraphics(report, flags->full || flags->module == "graphics");
    }
    if (includes("wayland")) checkWayland(report, flags->full);
    if (includes("niri")) checkNiri(report);
    if (includes("deps")) checkTools(report);
    if (includes("audio")) checkAudio(report, flags->module == "audio");
    if (includes("network") || includes("bluetooth")) checkSystemBus(report, includes("network"), includes("bluetooth"));
    if (includes("config") || includes("themes")) {
        const auto config = config::ConfigStore(paths).inspect();
        if (includes("config")) checkConfig(report, config);
        if (includes("themes")) checkThemes(report, paths, config ? config->snapshot.theme : "jgt-dark", shell);
    }
    if (includes("extensions")) {
        const auto providers = shell && shell->is_object() ? shell->value("extension_providers", Json(nullptr)) : Json(nullptr);
        Json states = Json::object();
        if (providers.is_object()) {
            for (const auto& [key, value] : providers.items()) {
                if (states.size() == 64) break;
                if (token(Json(key), 64) && value.is_boolean()) states[key] = value;
            }
        }
        report.check("extensions", "extensions.providers", providers.is_object() ? Status::Ok : Status::Unavailable,
                     {{"providers", providers.is_object() ? std::move(states) : Json(nullptr)}});
    }
    if (includes("install")) checkInstall(report, shell);
    if (includes("services")) checkSessionBus(report);
    if (includes("resources")) checkResources(report, memory, shell);
    if (includes("recovery")) checkRecovery(report, paths);

    Json preview = Json::array();
    if (flags->fix) {
        preview.push_back({{"command", "jgtctl recovery restore --last-known-good"},
                           {"effect", "Restore the validated config backup over the active config."}});
        preview.push_back({{"command", "jgtctl recovery safe-mode --clear"},
                           {"effect", "Clear Safe Mode and reset the startup-failure counter."}});
    }
    if (flags->json) {
        Json output{{"schema", "jgt.doctor.v2"}, {"jgtctl", {{"version", build::version}, {"revision", build::revision}}},
                    {"generated", utc(std::time(nullptr))}, {"mode", flags->full ? "full" :
                        flags->module.empty() ? "default" : "module"},
                    {"checks", report.checks}, {"exitCode", report.exit}};
        if (flags->fix) output["repairPreview"] = preview;
        printJson(output);
    } else {
        for (const auto& check : report.checks) {
            std::cout << check["id"].get<std::string_view>() << " [" << check["status"].get<std::string_view>() << "] ";
            if (check["code"].is_string()) std::cout << check["code"].get<std::string_view>() << ' ';
            printJson(check["observed"]);
            if (check["action"] != "") std::cout << "  " << check["action"].get<std::string_view>() << '\n';
        }
        for (const auto& repair : preview) {
            std::cout << repair["command"].get<std::string_view>() << " — " << repair["effect"].get<std::string_view>() << '\n';
        }
    }
    return report.exit;
}

} // namespace jgt::ctl
