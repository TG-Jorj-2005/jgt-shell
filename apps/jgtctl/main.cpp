#include "doctor.hpp"

#include <array>
#include <iostream>
#include <unistd.h>

#include <jgt/build_info.hpp>
#include <jgt/config/config.hpp>
#include <jgt/config/migration.hpp>
#include <jgt/ipc/ipc.hpp>

namespace {

using namespace jgt;
using namespace jgt::ctl;
namespace fs = std::filesystem;

int printError(const Error& error, int exitCode) {
    std::cerr << codeId(error.code) << ' ' << redact(error.message) << '\n';
    return exitCode;
}

int validate(const os::XdgPaths& paths, const char* path) {
    const auto checked = path ? config::validateFile(path) : config::ConfigStore(paths).inspect();
    if (!checked) {
        return printError(checked.error(), Errors);
    }
    // Quote pointer text so it cannot inject terminal controls.
    for (const auto& issue : checked->issues) {
        std::cout << (issue.warning ? "warning " : "error ") << codeId(issue.code)
                  << ' ' << Json(redact(issue.pointer)).dump(-1, ' ', true) << '\n';
    }
    if (checked->issues.empty()) {
        std::cout << "Configuration is valid\n";
    }
    return checked->valid() ? (checked->issues.empty() ? Ok : Warning) : Errors;
}

int usage() {
    std::cerr << "Usage: jgtctl version | doctor [--full | --module NAME] [--json] [--fix --dry-run] |\n"
                 "       status | diagnostics | capabilities | config validate [path] |\n"
                 "       bar focus [OUTPUT] | control-center toggle | notifications toggle |\n"
                 "       launcher toggle | clipboard toggle | emoji toggle | studio toggle | settings toggle |\n"
                 "       wallpaper next|set PATH|gallery | recovery status|list [--json] |\n"
                 "       inspect [summary|scene|resources|recovery|windows [--titles]] [--json] |\n"
                 "       recovery restore --last-known-good |\n"
                 "       report create --redact [--output DIR] [--probe-graphics] |\n"
                 "       recovery safe-mode --clear | migrate --from DIRECTORY [--apply] | shortcuts export\n";
    return Usage;
}

int request(const os::XdgPaths& paths, std::string_view method, const Json& params = Json::object()) {
    auto reply = method == "status" ? shellStatus(paths) : requestShell(paths, method, params);
    if (!reply) {
        return printError(reply.error(), shellOffline(reply.error()) ? Offline :
                          reply.error().code == ErrorCode::IPC_002 ? Rejected : IpcFailure);
    }
    printJson(redactJson(std::move(*reply)));
    return Ok;
}

int inspect(const os::XdgPaths& paths, std::span<char*> args) {
    std::string_view section = "summary";
    if (!args.empty() && !std::string_view(args.front()).starts_with("--")) {
        section = args.front();
        args = args.subspan(1);
    }
    if (section != "summary" && section != "scene" && section != "resources" &&
        section != "recovery" && section != "windows") {
        return usage();
    }
    bool titles = false;
    bool json = false;
    for (const std::string_view arg : args) {
        if (arg == "--titles" && section == "windows" && !titles) {
            titles = true;
        } else if (arg == "--json" && !json) {
            json = true;
        } else {
            return usage();
        }
    }
    if (titles && !::isatty(STDOUT_FILENO)) {
        return printError({ErrorCode::INSPECT_001, "--titles requires a terminal on stdout"}, Rejected);
    }
    const auto reply = requestShell(paths, "inspect." + std::string(section),
        titles ? Json{{"titles", true}} : Json::object());
    if (!reply) {
        if (shellOffline(reply.error())) {
            return printError({reply.error().code, "Shell is offline"}, Offline);
        }
        if (reply.error().code == ErrorCode::INSPECT_001) {
            return printError({ErrorCode::INSPECT_001,
                "Inspection is disabled or the request was refused. Enable with jgt-shell --inspect or JGT_INSPECT=1."},
                Rejected);
        }
        return printError(reply.error(), IpcFailure);
    }
    // Escape terminal control characters and Unicode direction overrides in all values.
    if (!json) std::cout << "Inspector " << section << '\n';
    std::cout << reply->dump(json ? -1 : 2, ' ', true) << '\n';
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
    if (command == "doctor") {
        return doctor(*paths, {argv + 2, static_cast<std::size_t>(argc - 2)});
    }
    if (command == "inspect") {
        return inspect(*paths, {argv + 2, static_cast<std::size_t>(argc - 2)});
    }
    if (command == "report") {
        return createReport(*paths, {argv + 2, static_cast<std::size_t>(argc - 2)});
    }
    if (command == "diagnostics" && argc == 2) {
        return showDiagnostics(*paths);
    }
    if (command == "capabilities" && argc == 2) {
        return showCapabilities(*paths);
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
    if (command == "recovery" && argc >= 3) {
        const int result = recovery(*paths, {argv + 2, static_cast<std::size_t>(argc - 2)});
        return result == Usage ? usage() : result;
    }
    return usage();
}

} // namespace

int main(int argc, char** argv) try {
    return run(argc, argv);
} catch (const std::exception&) {
    std::cerr << codeId(ErrorCode::DOCTOR_001) << " jgtctl encountered an internal failure\n";
    return Internal;
}
