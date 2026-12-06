#include "gpu_probe.hpp"

#include <algorithm>
#include <array>
#include <cerrno>
#include <cstdlib>
#include <iostream>
#include <sys/stat.h>

#include <jgt/build_info.hpp>
#include <jgt/config/config.hpp>
#include <jgt/config/migration.hpp>
#include <jgt/core/detail/bounded_json.hpp>
#include <jgt/ipc/ipc.hpp>
#include <jgt/theme/theme.hpp>

namespace {

using namespace jgt;
using Json = ipc::Json;
namespace fs = std::filesystem;
constexpr auto startupFile = "startup.json";
constexpr auto maxStartupBytes = 4096;

enum Exit { Ok = 0, Warning = 1, Errors = 2, Internal = 3, Offline = 4,
            IpcFailure = 5, Rejected = 6, Usage = 64 };

std::string_view codeId(ErrorCode code) {
    const auto* entry = errorInfo(code);
    return entry ? entry->id : "";
}

int printError(const Error& error, int exitCode) {
    std::cerr << codeId(error.code) << ' ' << error.message << '\n';
    return exitCode;
}

bool present(const char* name) {
    const auto* value = std::getenv(name);
    return value && *value;
}

fs::path themeDirectory() {
    const char* data = std::getenv("XDG_DATA_HOME");
    if (data && data[0] == '/') {
        return fs::path(data) / "jgt-shell/themes";
    }
    const char* home = std::getenv("HOME");
    return home && home[0] == '/' ? fs::path(home) / ".local/share/jgt-shell/themes" : fs::path{};
}

bool unavailable(const Error& error) {
    return error.code == ErrorCode::IPC_001 &&
        (error.systemError == ENOENT || error.systemError == ECONNREFUSED);
}

struct Report {
    int exit = Ok;
    Json reachable = nullptr;
    Json vendorSelection = nullptr;
    Json checks = Json::array();

    void check(std::string_view module, int severity, std::string message,
               std::optional<ErrorCode> code = {}, std::string detail = {}) {
        exit = std::max(exit, severity);
        checks.push_back({{"module", module},
                          {"health", severity >= Errors ? "Failed" : severity ? "Degraded" : "Ready"},
                          {"severity", severity >= Errors ? "error" : severity ? "warning" : "ok"},
                          {"code", code ? Json(codeId(*code)) : Json(nullptr)},
                          {"message", std::move(message)},
                          {"cause", {{"certainty", detail.empty() ? "notApplicable" : "confirmed"},
                                     {"detail", detail.empty() ? Json(nullptr) : Json(detail)}}},
                          {"recovery", nullptr}});
    }

    int print(bool json) const {
        if (json) {
            std::cout << Json{{"schemaVersion", 1}, {"exitCode", exit}, {"shellReachable", reachable},
                              {"egl_selection", vendorSelection},
                              {"build", {{"version", build::version}, {"revision", build::revision},
                                         {"describe", build::description}, {"dirty", build::dirty},
                                         {"build_type", build::type}}},
                              {"checks", checks}}.dump() << '\n';
        } else {
            for (const auto& check : checks) {
                std::cout << check["module"].get_ref<const std::string&>() << " ["
                          << check["severity"].get_ref<const std::string&>() << "] "
                          << check["message"].get_ref<const std::string&>();
                if (!check["cause"]["detail"].is_null()) {
                    std::cout << " (" << check["cause"]["detail"].get_ref<const std::string&>() << ')';
                }
                std::cout << '\n';
            }
        }
        return exit;
    }
};

void checkTheme(Report& report, std::string_view name) {
    const auto theme = theme::ThemeEngine(themeDirectory()).resolve(name);
    if (theme.issues.empty()) {
        report.check("theme", Ok, "Theme validated");
    } else {
        const auto code = theme.issues.front().code;
        report.check("theme", theme.valid() ? Warning : Errors,
                     theme.valid() ? "Theme requires an opaque fill" : "Theme validation failed", code);
    }
}

void checkConfig(Report& report, const os::XdgPaths& paths) {
    const auto active = config::ConfigStore(paths).inspect();
    if (!active) {
        report.check("config", Errors, "Configuration could not be inspected", active.error().code);
        checkTheme(report, "jgt-dark");
        return;
    }
    if (!active->valid()) {
        const auto issue = std::ranges::find_if(active->issues, [](const auto& entry) { return !entry.warning; });
        report.check("config", Errors, "Configuration failed validation", issue->code);
    } else if (!active->issues.empty()) {
        report.check("config", Warning, "Configuration contains unrecognized fields", ErrorCode::CONFIG_001);
    } else {
        const auto message = active->source == config::Source::Defaults ?
            "Configuration is missing and safe defaults apply" :
            active->source == config::Source::LastKnownGood ?
                "Configuration is missing and the last-known-good copy applies" : "Configuration validated";
        report.check("config", Ok, message);
    }
    checkTheme(report, active->snapshot.theme);
}

void checkStartup(Report& report, const os::XdgPaths& paths) {
    const auto& state = paths.path(os::XdgDir::State);
    if (state.empty()) {
        report.check("recovery", Warning, "State directory is unavailable");
        return;
    }
    const auto contents = os::readFileBounded(state / startupFile, maxStartupBytes);
    if (!contents) {
        const bool missing = contents.error().systemError == ENOENT;
        report.check("recovery", missing ? Ok : Errors,
                     missing ? "Startup counter is absent" : "Startup counter could not be read");
        return;
    }
    auto parsed = core::detail::BoundedJson::parse(*contents, 8);
    if (!parsed || !parsed->is_object() || !parsed->contains("consecutiveFailures") ||
        !(*parsed)["consecutiveFailures"].is_number_unsigned() || !parsed->contains("safeMode") ||
        !(*parsed)["safeMode"].is_boolean()) {
        report.check("recovery", Errors, "Startup counter is invalid");
        return;
    }
    const auto count = (*parsed)["consecutiveFailures"].get<std::uint64_t>();
    const bool safeMode = (*parsed)["safeMode"].get<bool>();
    report.check("recovery", count || safeMode ? Warning : Ok,
                 safeMode ? "Safe Mode is active" : "Startup counter read", {},
                 std::to_string(count) + " consecutive startup failures");
}

void checkIpc(Report& report, const Result<Json>& status) {
    report.reachable = status.has_value();
    if (status) {
        report.check("ipc", Ok, "Shell responded");
    } else if (unavailable(status.error())) {
        report.check("ipc", Warning, "Shell socket is absent or has no listener");
    } else {
        report.check("ipc", Warning, "Shell status request failed", status.error().code);
    }
}

std::string vendorSelectionDetail(Report& report, const Json& status) {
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
    report.vendorSelection = {{"policy", policy}, {"main_device_driver", driver},
        {"vendor", pending ? Json(nullptr) : Json(vendor)}, {"reason", reason}};
    return "EGL policy " + std::string(policy) + ", main device driver " + std::string(driver) +
        ", vendor " + std::string(pending ? "pending" : vendor) + ", " + std::string(reason);
}

bool checkLiveGraphics(Report& report, const Result<Json>& status) {
    if (!status || !status->is_object()) {
        return false;
    }
    const auto graphics = status->find("graphics_health");
    if (graphics == status->end() || !graphics->is_object()) {
        return false;
    }
    const auto state = graphics->find("state");
    if (state == graphics->end() || !state->is_string()) {
        return false;
    }
    const auto& name = state->get_ref<const std::string&>();
    if (name != "Starting" && name != "Ready" && name != "Degraded" && name != "Failed" &&
        name != "Recovering" && name != "Unavailable" && name != "Disabled") {
        return false;
    }
    const auto reason = graphics->find("code");
    auto code = reason != graphics->end() && reason->is_string() ?
        errorCodeFromId(reason->get_ref<const std::string&>()) : std::nullopt;
    if (code && !codeId(*code).starts_with("JGT-GPU-")) {
        code.reset();
    }
    report.check("graphics", name == "Failed" ? Errors : name == "Ready" ? Ok : Warning,
        "Shell graphics health is " + name, code, vendorSelectionDetail(report, *status));
    auto& check = report.checks.back();
    check["health"] = name;
    const auto cause = graphics->find("cause");
    if (cause != graphics->end() && (*cause == "None" || *cause == "OptionalUnavailable" ||
                                    *cause == "Dependency" || *cause == "Failure")) {
        check["cause"]["kind"] = *cause;
    }
    const auto recovery = graphics->find("recovery");
    if (recovery != graphics->end() && recovery->is_object()) {
        const auto attempt = recovery->find("attempt");
        const auto outcome = recovery->find("result");
        if (attempt != recovery->end() && attempt->is_number_unsigned() && *attempt <= 1 &&
            outcome != recovery->end() && (*outcome == "not-attempted" || *outcome == "succeeded" ||
                                           *outcome == "failed" || *outcome == "deferred")) {
            check["recovery"] = {{"attempt", *attempt}, {"result", *outcome}};
        }
    }
    return true;
}

void checkGraphics(Report& report, const Result<Json>& shellStatus) {
    if (checkLiveGraphics(report, shellStatus)) {
        return;
    }
    const auto probe = ctl::runGpuProbe();
    using State = ctl::Probe::State;
    const auto status = probe.exitStatus ? "Probe exit status " + std::to_string(*probe.exitStatus) : "";
    switch (probe.state) {
    case State::Missing:
        report.check("graphics", Warning, "Graphics probe is unavailable");
        break;
    case State::SpawnFailed:
        report.check("graphics", Errors, "Graphics probe could not be started or reaped", ErrorCode::CORE_003);
        break;
    case State::TimedOut:
        report.check("graphics", Errors, "Graphics probe exceeded its deadline", ErrorCode::GPU_001, status);
        break;
    case State::OutputLimit:
        report.check("graphics", Errors, "Graphics probe exceeded its output limit", ErrorCode::GPU_001, status);
        break;
    case State::InvalidOutput:
        report.check("graphics", Errors, "Graphics probe returned an invalid report", ErrorCode::GPU_001, status);
        break;
    case State::Complete:
        if (*probe.exitStatus != 0) {
            report.check("graphics", *probe.exitStatus == 1 ? Warning : Errors,
                         "Graphics probe reported an unavailable EGL or GLES path", ErrorCode::GPU_001, status);
        } else if (probe.software) {
            report.check("graphics", Warning, "Graphics probe detected a software renderer", ErrorCode::GPU_005, status);
        } else {
            report.check("graphics", Ok, "Graphics probe completed", {}, status);
        }
        break;
    }
}

int doctor(const os::XdgPaths& paths, bool json) {
    Report report;
    for (const auto* name : {"WAYLAND_DISPLAY", "XDG_RUNTIME_DIR", "NIRI_SOCKET"}) {
        const bool set = present(name);
        report.check("environment", set ? Ok : Warning, std::string(name) + (set ? " is set" : " is absent"));
    }
    checkConfig(report, paths);
    const auto status = ipc::request(paths, "status");
    checkIpc(report, status);
    checkStartup(report, paths);
    checkGraphics(report, status);
    return report.print(json);
}

int validate(const os::XdgPaths& paths, const char* path) {
    const auto checked = path ? config::validateFile(path) : config::ConfigStore(paths).inspect();
    if (!checked) {
        return printError(checked.error(), Errors);
    }
    // Quote pointer text so it cannot inject terminal controls.
    for (const auto& issue : checked->issues) {
        std::cout << (issue.warning ? "warning " : "error ") << codeId(issue.code)
                  << ' ' << Json(issue.pointer).dump(-1, ' ', true) << '\n';
    }
    if (checked->issues.empty()) {
        std::cout << "Configuration is valid\n";
    }
    return checked->valid() ? (checked->issues.empty() ? Ok : Warning) : Errors;
}

int usage() {
    std::cerr << "Usage: jgtctl version | doctor [--json] | config validate [path] | status |\n"
                 "       bar focus [OUTPUT] | control-center toggle | notifications toggle |\n"
                 "       launcher toggle | clipboard toggle | emoji toggle | studio toggle | settings toggle |\n"
                 "       wallpaper next|set PATH|gallery | recovery restore --last-known-good |\n"
                 "       recovery safe-mode --clear | migrate --from DIRECTORY [--apply] | shortcuts export\n";
    return Usage;
}

int request(const os::XdgPaths& paths, std::string_view method, const Json& params = Json::object()) {
    const auto reply = ipc::request(paths, method, params);
    if (!reply) {
        return printError(reply.error(), unavailable(reply.error()) ? Offline :
                          reply.error().code == ErrorCode::IPC_002 ? Rejected : IpcFailure);
    }
    std::cout << reply->dump(-1, ' ', true) << '\n';
    return Ok;
}

int migrate(const os::XdgPaths& paths, const fs::path& source, bool apply) {
    const auto report = config::migrateQml(paths, source,
        apply ? config::MigrationMode::Apply : config::MigrationMode::Preview);
    if (!report) {
        return printError(report.error(), Errors);
    }
    for (const auto& item : report->items) {
        constexpr std::array kinds{"mapped", "unmapped", "lossy"};
        std::cout << kinds[static_cast<std::size_t>(item.kind)] << ' ' << item.source;
        if (!item.target.empty()) {
            std::cout << " -> " << item.target;
        }
        if (!item.reason.empty()) {
            std::cout << " (" << item.reason << ')';
        }
        std::cout << '\n';
    }
    std::cout << (apply ? (report->applied ? "Applied changes" : "No changes to apply") : "Dry-run diff") << '\n';
    for (const auto& item : report->items) {
        if (item.change != config::MigrationChange::None) {
            std::cout << (item.change == config::MigrationChange::Added ? "+ " : "~ ") << item.target << '\n';
        }
    }
    if (report->omitted) {
        std::cout << report->omitted << " additional report entries omitted\n";
    }
    return Ok;
}

int exportShortcuts(const os::XdgPaths& paths) {
    const auto document = config::ConfigStore(paths).document();
    if (!document) {
        return printError(document.error(), Errors);
    }
    const auto checked = config::validate(document->bytes);
    if (!checked.valid()) {
        return printError({ErrorCode::SETTINGS_001, "Active configuration failed validation"}, Errors);
    }
    const auto snippet = config::niriShortcutSnippet(checked.snapshot.shortcuts);
    if (!snippet) {
        return printError(snippet.error(), Errors);
    }
    std::cout << *snippet;
    return Ok;
}

int run(int argc, char** argv) {
    if (argc < 2) {
        return usage();
    }
    const std::string_view command(argv[1]);
    if (command == "version" && argc == 2) {
        std::cout << "jgtctl " << build::versionLine << '\n';
        return Ok;
    }

    auto paths = os::XdgPaths::fromEnvironment();
    if (!paths) {
        return printError(paths.error(), Internal);
    }
    if (command == "doctor" && (argc == 2 || (argc == 3 && std::string_view(argv[2]) == "--json"))) {
        return doctor(*paths, argc == 3);
    }
    if (command == "config" && (argc == 3 || argc == 4) && std::string_view(argv[2]) == "validate") {
        return validate(*paths, argc == 4 ? argv[3] : nullptr);
    }
    if (command == "migrate" && (argc == 4 || argc == 5) && std::string_view(argv[2]) == "--from" &&
        (argc == 4 || std::string_view(argv[4]) == "--apply")) {
        return migrate(*paths, argv[3], argc == 5);
    }
    if (command == "shortcuts" && argc == 3 && std::string_view(argv[2]) == "export") {
        return exportShortcuts(*paths);
    }
    if (argc == 3) {
        for (const auto& shortcut : config::shortcutSchema) {
            if (command == shortcut.command && std::string_view(argv[2]) == shortcut.argument) {
                return request(*paths, shortcut.method);
            }
        }
    }
    if (command == "status" && argc == 2) {
        return request(*paths, "status");
    }
    // notifications toggle and wallpaper next resolve through shortcutSchema above.
    if (command == "wallpaper" && argc == 3 && std::string_view(argv[2]) == "gallery") {
        return request(*paths, "wallpaper.gallery");
    }
    if (command == "wallpaper" && argc == 4 && std::string_view(argv[2]) == "set") {
        return request(*paths, "wallpaper.set", Json{{"path", argv[3]}});
    }
    if (command == "bar" && (argc == 3 || argc == 4) && std::string_view(argv[2]) == "focus") {
        return request(*paths, "bar.focus", argc == 4 ? Json{{"output", argv[3]}} : Json::object());
    }
    if (command == "recovery" && argc == 4) {
        const std::string_view operation(argv[2]);
        const std::string_view option(argv[3]);
        if (operation == "restore" && option == "--last-known-good") {
            const auto restored = config::ConfigStore(*paths).restoreLastKnownGood();
            return restored ? Ok : printError(restored.error(), Errors);
        }
        if (operation == "safe-mode" && option == "--clear") {
            if (const auto ready = paths->ensureDir(os::XdgDir::State); !ready) {
                return printError(ready.error(), Errors);
            }
            const auto& state = paths->path(os::XdgDir::State);
            auto lock = os::FileLock::acquire(state);
            if (!lock) {
                return printError(lock.error(), Errors);
            }
            const auto cleared = os::atomicWrite(state / startupFile,
                R"({"schemaVersion":1,"consecutiveFailures":0,"safeMode":false})" "\n");
            return cleared ? Ok : printError(cleared.error(), Errors);
        }
    }
    return usage();
}

} // namespace

int main(int argc, char** argv) try {
    return run(argc, argv);
} catch (const std::exception&) {
    std::cerr << "jgtctl encountered an internal failure\n";
    return Internal;
}
