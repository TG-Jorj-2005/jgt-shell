#include "doctor.hpp"

#include <algorithm>
#include <array>
#include <cerrno>
#include <deque>
#include <dirent.h>
#include <fcntl.h>
#include <iostream>
#include <memory>
#include <sys/file.h>
#include <sys/stat.h>

#include <jgt/config/config.hpp>
#include <jgt/core/detail/bounded_json.hpp>
#include <jgt/diagnostics/logger.hpp>
#include <jgt/recovery/recovery.hpp>

namespace jgt::ctl {
namespace {
namespace fs = std::filesystem;
using os::UniqueFd;
constexpr auto startupFile = "startup.json";
constexpr auto recoveryFile = "recovery.jsonl";
constexpr auto markerFile = "crash-marker";

struct Startup {
    std::string_view state;
    Json data = nullptr;
    Json original = nullptr;
    bool unknownStartupValue = false;
};

Startup decodeStartup(const Result<std::string>& bytes) {
    if (!bytes) return {bytes.error().systemError == ENOENT ? "absent" : "unreadable"};
    const auto parsed = core::detail::BoundedJson::parse(*bytes, 8);
    if (!parsed || !parsed->is_object()) return {"invalid"};
    const auto count = parsed->value("consecutiveFailures", Json(nullptr));
    const auto safe = parsed->value("safeMode", Json(nullptr));
    if (!count.is_number_unsigned() || !safe.is_boolean()) return {"invalid"};
    Json clean{{"consecutiveFailures", count}, {"safeMode", safe},
               {"mode", safe == true ? "safe" : "normal"}, {"lastExit", nullptr}};
    if (!parsed->contains("schema") && (!parsed->contains("schemaVersion") || (*parsed)["schemaVersion"] == 1)) {
        return {"legacy", std::move(clean)};
    }
    const auto phase = parsed->value("phase", Json(nullptr));
    const auto mode = parsed->value("mode", Json(nullptr));
    const auto started = parsed->value("lastStart", Json(nullptr));
    if (parsed->value("schema", Json(nullptr)) != "jgt.startup.v1" ||
        !(phase.is_string() || phase.is_null()) || !mode.is_string() || !timestamp(started)) return {"invalid"};
    // `safe-mode --clear` removes the phase: no run is in progress and none is counted as failed.
    const bool knownPhase = phase.is_null() || oneOf(phase, {"starting", "ready", "running", "stopped"});
    const bool knownMode = oneOf(mode, {"normal", "recovery", "safe", "refused"});
    if (!phase.is_null()) clean["phase"] = knownPhase ? phase : Json("unknown");
    clean["mode"] = knownMode ? mode : Json("unknown");
    clean["lastStart"] = started;
    if (const auto ready = parsed->find("readyAt"); ready != parsed->end() && !ready->is_null()) {
        if (!timestamp(*ready)) return {"invalid"};
        clean["readyAt"] = *ready;
    }
    if (const auto exit = parsed->find("lastExit"); exit != parsed->end() && !exit->is_null()) {
        if (!exit->is_object()) return {"invalid"};
        const auto kind = exit->value("kind", Json(nullptr));
        if (!oneOf(kind, {"clean", "startup-failure", "crash", "watchdog", "unknown"})) return {"invalid"};
        Json result{{"kind", kind}};
        for (const auto* key : {"signal", "status"}) {
            const auto num = exit->value(key, Json(nullptr));
            if (!num.is_null()) {
                if (!num.is_number_integer()) return {"invalid"};
                result[key] = num;
            }
        }
        const auto at = exit->value("at", Json(nullptr));
        if (!at.is_null()) {
            if (!timestamp(at)) return {"invalid"};
            result["at"] = at;
        }
        clean["lastExit"] = std::move(result);
    }
    return {"valid", std::move(clean), std::move(*parsed), !knownPhase || !knownMode};
}

Startup readStartup(const fs::path& state, std::optional<core::MonoTime> deadline = {}) {
    if (state.empty()) return {"unavailable"};
    // Same bound as the writer (libs/recovery, jgt.startup.v1): 8 KiB.
    return decodeStartup(os::readFileBounded(state / startupFile, 8192, deadline));
}

Json crashMarker(const fs::path& state) {
    if (state.empty()) return nullptr;
    const auto directory = os::openStorageDirectory(state);
    if (!directory) return directory.error().systemError == ENOENT ? Json(false) : Json(nullptr);
    struct stat status{};
    if (::fstatat(directory->get(), markerFile, &status, AT_SYMLINK_NOFOLLOW) != 0) {
        return errno == ENOENT ? Json(false) : Json(nullptr);
    }
    return S_ISREG(status.st_mode) && status.st_uid == ::geteuid() ? Json(true) : Json(nullptr);
}

bool badStartup(const Startup& startup) {
    return startup.state == "invalid" || startup.state == "unreadable";
}

std::optional<ErrorCode> startupCode(const Startup& startup) {
    if (startup.state == "unreadable" || startup.state == "unavailable") return ErrorCode::SUP_007;
    if (!startup.data.is_object()) return {};
    if (startup.data["mode"] == "refused") return ErrorCode::SUP_004;
    if (startup.data["safeMode"] == true || startup.data["mode"] == "safe") return ErrorCode::SUP_003;
    if (startup.data["mode"] == "recovery") return ErrorCode::SUP_002;
    if (startup.data["consecutiveFailures"] != 0) return ErrorCode::SUP_001;
    return {};
}

bool startupWarning(const Startup& startup) {
    return badStartup(startup) || startup.unknownStartupValue ||
        (startup.data.is_object() && startupCode(startup).has_value());
}

bool outcome(const Json& value) {
    return oneOf(value, {"succeeded", "failed", "deferred", "not-attempted"});
}

bool catalogueCode(const Json& value) {
    return value.is_string() && errorCodeFromId(value.get_ref<const std::string&>()).has_value();
}

template<typename Fn>
void lines(std::string_view bytes, Fn process) {
    while (!bytes.empty()) {
        const auto end = bytes.find('\n');
        process(bytes.substr(0, end));
        if (end == bytes.npos) return;
        bytes.remove_prefix(end + 1);
    }
}

void appendRecent(std::deque<Json>& records, std::size_t limit, Json value) {
    if (records.size() == limit) records.pop_front();
    records.push_back(std::move(value));
}

Json recentRecovery(const fs::path& state, std::size_t limit = 10, bool support = false) {
    if (state.empty()) return {{"state", "unavailable"}};
    const auto deadline = core::deadlineAfter(std::chrono::seconds(1));
    const auto bytes = os::readFileBounded(state / recoveryFile, 128 * 1024, deadline);
    if (!bytes) return {{"state", bytes.error().systemError == ENOENT ? "absent" : "unreadable"}};
    std::deque<Json> recent;
    std::size_t invalid = 0;
    bool limited = false;
    lines(*bytes, [&](std::string_view line) {
        if (core::MonoClock::now() >= deadline) return;
        const auto json = core::detail::BoundedJson::parse(line, 8, 256);
        if (!json || !json->is_object() ||
            (json->contains("schema") && (*json)["schema"] != "jgt.recovery.v1") ||
            !json->contains("code") || !catalogueCode((*json)["code"]) ||
            !json->contains("result") || !outcome((*json)["result"])) {
            ++invalid;
            return;
        }
        Json clean{{"code", (*json)["code"]}, {"result", (*json)["result"]}};
        if (support) {
            const auto time = json->value("ts_wall", Json(nullptr));
            if (timestamp(time)) clean["ts_wall"] = time;
            for (const auto* key : {"seq", "attempt"}) {
                const auto value = json->value(key, Json(nullptr));
                if (value.is_number_unsigned()) clean[key] = value;
            }
            const auto strategy = json->value("strategy", Json(nullptr));
            if (oneOf(strategy, {"count-startup-failure", "select-recovery", "enter-safe-mode",
                                "refuse-startup", "record-crash", "watchdog"})) clean["strategy"] = strategy;
            if (json->value("module", Json(nullptr)) == "Supervisor") clean["module"] = "Supervisor";
        }
        if (recent.size() == limit) limited = true;
        appendRecent(recent, limit, std::move(clean));
    });
    if (core::MonoClock::now() >= deadline) return {{"state", "unreadable"}};
    Json result{{"state", "read"}, {"invalidLines", invalid}, {"records", recent}};
    if (support && limited) result["limited"] = true;
    return result;
}

bool backupName(std::string_view name, std::string_view prefix, std::string_view allowed) {
    return name.starts_with(prefix) && name.size() > prefix.size() && name.size() <= 80 &&
        name.find_first_not_of(allowed, prefix.size()) == name.npos;
}

struct Files {
    explicit Files(int fd) : dir(open(fd)) {}
    std::unique_ptr<DIR, decltype([](DIR* handle) { ::closedir(handle); })> dir;
private:
    static DIR* open(int fd) {
        UniqueFd copy(::fcntl(fd, F_DUPFD_CLOEXEC, 3));
        if (!copy) return nullptr;
        auto* result = ::fdopendir(copy.get());
        if (result) copy.release();
        return result;
    }
};

std::optional<struct stat> regularFile(int directory, const char* name) {
    struct stat status{};
    if (::fstatat(directory, name, &status, AT_SYMLINK_NOFOLLOW) != 0 ||
        !S_ISREG(status.st_mode) || status.st_uid != ::geteuid() || status.st_nlink != 1) return {};
    return status;
}

UniqueFd subdir(int directory, const char* name) {
    return UniqueFd(::openat(directory, name, O_RDONLY | O_CLOEXEC | O_DIRECTORY | O_NOFOLLOW));
}

int listRecovery(const os::XdgPaths& paths, bool json) {
    std::vector<Json> candidates;
    const auto add = [&](int fd, const char* name, std::string_view kind, std::string_view directory) {
        if (const auto status = regularFile(fd, name)) {
            candidates.push_back({{"kind", kind}, {"name", name}, {"directory", directory},
                                  {"mtime", utc(status->st_mtim.tv_sec)}});
        }
    };
    bool complete = true;
    const auto scan = [&](int fd, std::string_view source, std::string_view prefix, std::string_view chars) {
        const Files files(fd);
        if (!files.dir) {
            complete = false;
            return;
        }
        for (std::size_t index = 0; index < 2048; ++index) {
            errno = 0;
            const auto* entry = ::readdir(files.dir.get());
            if (!entry) {
                if (errno) complete = false;
                return;
            }
            if (backupName(entry->d_name, prefix, chars)) add(fd, entry->d_name, "config-backup", source);
        }
        complete = false;
    };
    const auto state = os::openStorageDirectory(paths.path(os::XdgDir::State));
    if (state) {
        if (const auto backups = subdir(state->get(), "backups")) {
            add(backups.get(), "config.last-known-good.json", "config-last-known-good", "state/backups");
            add(backups.get(), "theme-last-known-good.json", "theme-last-known-good", "state/backups");
            scan(backups.get(), "state/backups", "backup-", "0123456789");
        } else if (errno != ENOENT) complete = false;
        if (const auto theme = subdir(state->get(), "theme")) {
            add(theme.get(), "theme-last-known-good.json", "theme-last-known-good", "state/theme");
        } else if (errno != ENOENT) complete = false;
    } else if (state.error().systemError != ENOENT) complete = false;
    const auto config = os::openStorageDirectory(paths.path(os::XdgDir::Config));
    if (config) scan(config->get(), "config", "config.json.backup-", "0123456789TZ-");
    else if (config.error().systemError != ENOENT) complete = false;
    std::ranges::sort(candidates, [](const Json& left, const Json& right) {
        if (left["mtime"] != right["mtime"]) return left["mtime"] > right["mtime"];
        if (left["directory"] != right["directory"]) return left["directory"] < right["directory"];
        return left["name"] < right["name"];
    });
    if (json) {
        printJson({{"candidates", candidates}, {"complete", complete}});
    } else {
        for (const auto& candidate : candidates) {
            std::cout << candidate["kind"].get<std::string_view>() << ' ' << candidate["directory"].get<std::string_view>()
                      << '/' << candidate["name"].get<std::string_view>() << ' ' << candidate["mtime"].get<std::string_view>() << '\n';
        }
        if (candidates.empty()) std::cout << "No recovery candidates found\n";
        if (!complete) std::cout << "Some recovery directories could not be fully inspected\n";
    }
    return complete ? Ok : Warning;
}

int printFailure(const Error& error) {
    std::cerr << codeId(error.code) << ' ' << redact(error.message) << '\n';
    return Errors;
}

int clearSafeMode(const os::XdgPaths& paths) {
    if (const auto ready = paths.ensureDir(os::XdgDir::State); !ready) return printFailure(ready.error());
    const auto& state = paths.path(os::XdgDir::State);
    const auto dir = os::openStorageDirectory(state);
    if (!dir) return printFailure(dir.error());
    const auto lock = os::FileLock::acquireAt(dir->get(), core::deadlineAfter(std::chrono::seconds(2)));
    if (!lock) return printFailure(lock.error());
    // A running shell holds this lock on the state directory and rewrites startup.json when it exits.
    if (::flock(dir->get(), LOCK_EX | LOCK_NB) != 0) {
        std::cerr << codeId(ErrorCode::SUP_007) << " The shell is running. Stop it before clearing Safe Mode.\n";
        return Errors;
    }
    const auto startup = decodeStartup(os::readFileBoundedAt(dir->get(), startupFile, 8192));
    if (badStartup(startup)) {
        std::cerr << "Startup record is unreadable or invalid. Preserve it before clearing Safe Mode.\n";
        return Errors;
    }
    Json clean = startup.original.is_object() ? startup.original : Json::object();
    clean["consecutiveFailures"] = 0;
    clean["safeMode"] = false;
    if (startup.state == "valid") {
        clean["schema"] = "jgt.startup.v1";
        clean["mode"] = "normal";
        // An unfinished phase would count the cleared run as one more startup failure.
        clean.erase("phase");
        clean.erase("readyAt");
    }
    const auto saved = os::atomicWriteAt(dir->get(), startupFile, clean.dump() + '\n');
    return saved ? Ok : printFailure(saved.error());
}

Json projectRecord(const Json& json, ReportLogs* audit = nullptr) {
    if (!json.is_object()) return nullptr;
    const auto code = json.value("code", Json(nullptr));
    const auto wall = json.value("ts_wall", Json(nullptr));
    const auto level = json.value("level", Json(nullptr));
    if ((!catalogueCode(code) && code != "-") || (!wall.is_number_unsigned() && !timestamp(wall)) ||
        !oneOf(level, {"TRACE", "DEBUG", "INFO", "WARN", "ERROR", "FATAL", "trace", "debug", "info", "warn", "error", "fatal"})) return nullptr;
    Json clean{{"code", code}, {"ts_wall", wall}, {"level", level}};
    const auto module = json.value("module", Json(nullptr));
    if (module.is_string() && diagnostics::moduleId(module.get_ref<const std::string&>())) clean["module"] = module;
    const auto op = json.value("op", Json(nullptr));
    if (oneOf(op, {"initialize", "start", "run", "stop", "read", "write", "dispatch", "render", "recover"})) {
        clean["op"] = op;
    }
    for (const auto* key : {"seq", "op_id", "repeated", "suppressed"}) {
        const auto value = json.value(key, Json(nullptr));
        if (value.is_number_unsigned()) clean[key] = value;
    }
    if (!clean.contains("suppressed")) {
        const auto fields = json.find("fields");
        if (fields != json.end() && fields->is_object()) {
            const auto suppressed = fields->value("suppressed", Json(nullptr));
            if (suppressed.is_number_unsigned()) clean["suppressed"] = suppressed;
        }
    }
    const auto recovery = json.find("recovery");
    if (recovery != json.end() && recovery->is_object()) {
        const auto result = recovery->value("result", Json(nullptr));
        if (outcome(result)) {
            clean["recovery"] = {{"result", result}};
            const auto attempt = recovery->value("attempt", Json(nullptr));
            if (attempt.is_number_unsigned()) clean["recovery"]["attempt"] = attempt;
        }
    }
    if (audit) {
        const auto mono = json.value("ts_mono", Json(nullptr));
        if (mono.is_number_integer()) clean["ts_mono"] = mono;
        const auto id = code.get_ref<const std::string&>();
        if (const auto known = errorCodeFromId(id)) {
            const auto message = json.find("msg");
            const auto* info = errorInfo(*known);
            if (info && message != json.end() && *message == info->title) clean["msg"] = info->title;
        }
        const auto fields = json.find("fields");
        if (fields != json.end() && fields->is_object()) {
            Json safe = Json::object();
            for (const auto& [key, value] : fields->items()) {
                if (value.is_number() && (key == "id" || key == "count" || key == "duration_us" || key == "errno")) {
                    safe[key] = value;
                } else if (key != "suppressed" || !value.is_number_unsigned()) {
                    ++audit->droppedFields;
                }
            }
            clean["fields"] = std::move(safe);
        }
        for (const auto* key : {"id", "count", "duration_us", "errno"}) {
            const auto value = json.find(key);
            if (value != json.end() && value->is_number()) clean[key] = *value;
        }
        for (const auto& [key, value] : json.items()) {
            if (!clean.contains(key)) ++audit->droppedFields;
        }
        if (recovery != json.end() && recovery->is_object() && clean.contains("recovery")) {
            audit->droppedFields += recovery->size() - clean["recovery"].size();
        }
    }
    return clean;
}

std::deque<Json> recentLogRecords(const fs::path& state) {
    std::deque<Json> records;
    if (state.empty()) return records;
    const auto storage = os::openStorageDirectory(state);
    if (!storage) return records;
    const auto logs = subdir(storage->get(), "logs");
    if (!logs) return records;
    std::size_t remaining = 1024 * 1024;
    // Rotation order is part of the logger's on-disk layout. Pin each file before reading.
    for (const auto* name : {"shell.jsonl", "shell.jsonl.1", "shell.jsonl.2", "shell.jsonl.3"}) {
        if (remaining == 0 || records.size() == 200) break;
        const auto fd = os::openFileForReadAt(logs.get(), name);
        struct stat status{};
        if (!fd || ::fstat(fd->get(), &status) != 0 || !S_ISREG(status.st_mode) ||
            status.st_uid != ::geteuid() || status.st_nlink != 1 || status.st_size <= 0 ||
            (status.st_mode & 0077) != 0) continue;
        const auto size = static_cast<std::size_t>(status.st_size);
        const auto take = std::min(size, remaining);
        std::string bytes(take, '\0');
        const auto read = ::pread(fd->get(), bytes.data(), take, status.st_size - static_cast<off_t>(take));
        remaining -= take;
        if (read <= 0) continue;
        bytes.resize(static_cast<std::size_t>(read));
        std::string_view tail(bytes);
        if (size > take) {
            const auto first = tail.find('\n');
            if (first == tail.npos) continue;
            tail.remove_prefix(first + 1);
        }
        std::deque<Json> fileRecords;
        lines(tail, [&](std::string_view line) {
            const auto parsed = core::detail::BoundedJson::parse(line, 16);
            if (parsed) {
                auto projected = projectRecord(*parsed);
                if (!projected.is_null()) appendRecent(fileRecords, 200, std::move(projected));
            }
        });
        while (records.size() < 200 && !fileRecords.empty()) {
            records.push_front(std::move(fileRecords.back()));
            fileRecords.pop_back();
        }
    }
    return records;
}

int liveExit(const Result<Json>& shell) {
    if (shell) return shell->is_object() ? Ok : IpcFailure;
    if (shellOffline(shell.error())) return Offline;
    return shell.error().code == ErrorCode::IPC_002 ? Rejected : IpcFailure;
}

} // namespace

Json reportRecovery(const os::XdgPaths& paths) {
    const auto& state = paths.path(os::XdgDir::State);
    const auto deadline = core::deadlineAfter(std::chrono::seconds(1));
    auto startup = readStartup(state, deadline);
    if (core::MonoClock::now() >= deadline) startup = {"unreadable"};
    Json marker{{"present", core::MonoClock::now() < deadline ? crashMarker(state) : Json(nullptr)}};
    if (marker["present"] == true) {
        const auto dir = os::openStorageDirectory(state);
        const auto data = dir ? jgt::recovery::readCrashMarker(dir->get(), deadline)
                              : Result<std::optional<jgt::recovery::CrashMarker>>(std::unexpected(dir.error()));
        if (data && *data && core::MonoClock::now() < deadline) marker["signal"] = (**data).signal;
    }
    return {{"startupState", startup.state}, {"startup", startup.data}, {"crashMarker", marker},
            {"history", recentRecovery(state, 50, true)}};
}

ReportLogs reportLogs(const os::XdgPaths& paths, const Json& recent) {
    constexpr std::size_t byteLimit = 2 * 1024 * 1024;
    constexpr std::size_t recordLimit = 2000;
    constexpr std::size_t lineLimit = 16 * 1024;
    const auto deadline = core::deadlineAfter(std::chrono::seconds(1));
    ReportLogs logs;
    std::deque<std::string> records;
    std::size_t serialized = 0;
    const auto readLine = [&](std::string_view line, auto& fileRecords) {
        if (core::MonoClock::now() >= deadline) {
            logs.limited = true;
            return;
        }
        if (line.size() > lineLimit) {
            ++logs.invalidLines;
            logs.limited = true;
            return;
        }
        const auto parsed = core::detail::BoundedJson::parse(line, 16, 512);
        const auto projected = parsed ? projectRecord(*parsed, &logs) : Json(nullptr);
        if (projected.is_null()) {
            ++logs.invalidLines;
            return;
        }
        if (fileRecords.size() == recordLimit) {
            logs.limited = true;
            fileRecords.pop_front();
        }
        fileRecords.push_back(projected.dump() + '\n');
    };
    const auto store = [&](auto& fileRecords) {
        while (!fileRecords.empty()) {
            auto& line = fileRecords.back();
            if (records.size() == recordLimit || line.size() > byteLimit - serialized) {
                logs.limited = true;
                break;
            }
            serialized += line.size();
            records.push_front(std::move(line));
            fileRecords.pop_back();
        }
    };
    std::size_t remaining = byteLimit;
    if (recent.is_array()) {
        logs.source = "ipc";
        std::deque<std::string> fileRecords;
        for (const auto& record : recent) {
            const auto line = record.is_string() ? record.get<std::string>() : record.dump();
            if (line.size() > remaining || core::MonoClock::now() >= deadline) {
                logs.limited = true;
                break;
            }
            remaining -= line.size();
            readLine(line, fileRecords);
        }
        store(fileRecords);
    } else {
        const auto& state = paths.path(os::XdgDir::State);
        if (state.empty()) return logs;
        const auto storage = os::openStorageDirectory(state);
        if (!storage) {
            logs.unreadable = storage.error().systemError != ENOENT;
            return logs;
        }
        const auto directory = subdir(storage->get(), "logs");
        if (!directory) {
            logs.unreadable = errno != ENOENT;
            return logs;
        }
        // Start with the live file, then walk rotations from newest to oldest.
        for (const auto* name : {"shell.jsonl", "shell.jsonl.1", "shell.jsonl.2", "shell.jsonl.3"}) {
            const auto fd = os::openFileForReadAt(directory.get(), name);
            if (!fd) {
                if (fd.error().systemError != ENOENT) logs.unreadable = true;
                continue;
            }
            struct stat status{};
            if (::fstat(fd->get(), &status) != 0 || !S_ISREG(status.st_mode) ||
                status.st_uid != ::geteuid() || status.st_nlink != 1 || status.st_size < 0) {
                logs.unreadable = true;
                continue;
            }
            logs.source = "state-files";
            if (status.st_size == 0) continue;
            if (remaining == 0 || records.size() == recordLimit || core::MonoClock::now() >= deadline) {
                logs.limited = true;
                break;
            }
            const auto size = static_cast<std::uintmax_t>(status.st_size);
            const auto take = static_cast<std::size_t>(std::min<std::uintmax_t>(size, remaining));
            remaining -= take;
            std::string bytes(take, '\0');
            std::size_t offset = 0;
            while (offset < take && core::MonoClock::now() < deadline) {
                const auto count = ::pread(fd->get(), bytes.data() + offset, std::min(take - offset, lineLimit),
                                           status.st_size - static_cast<off_t>(take - offset));
                if (count < 0 && errno == EINTR) continue;
                if (count <= 0) break;
                offset += static_cast<std::size_t>(count);
            }
            if (offset != take) {
                if (core::MonoClock::now() >= deadline) logs.limited = true;
                else logs.unreadable = true;
                continue;
            }
            std::string_view tail(bytes);
            if (size > take) {
                logs.limited = true;
                const auto first = tail.find('\n');
                if (first == tail.npos) continue;
                tail.remove_prefix(first + 1);
            }
            std::deque<std::string> fileRecords;
            lines(tail, [&](std::string_view line) { readLine(line, fileRecords); });
            store(fileRecords);
        }
    }
    logs.bytes.reserve(serialized);
    for (const auto& line : records) logs.bytes += line;
    return logs;
}

void checkRecovery(Report& report, const os::XdgPaths& paths) {
    const auto& state = paths.path(os::XdgDir::State);
    const auto startup = readStartup(state);
    report.check("recovery", "recovery.startup", startupWarning(startup) ? Status::Warning :
                 startup.data.is_object() ? Status::Ok : Status::Unavailable,
                 {{"state", startup.state}, {"startup", startup.data},
                  {"unknownStartupValue", startup.unknownStartupValue}},
                 startupWarning(startup) ? "Run jgtctl recovery status." : "", startupCode(startup));
    const auto marker = crashMarker(state);
    report.check("recovery", "recovery.crash-marker", marker == true ? Status::Warning :
                 marker == false ? Status::Ok : Status::Unavailable, {{"present", marker}},
                 marker == true ? "Review the previous shell diagnostics." : "",
                 marker == true ? std::optional(ErrorCode::SUP_005) : std::nullopt);
    auto recent = recentRecovery(state);
    const auto stateName = recent.value("state", std::string{});
    const bool invalid = stateName == "unreadable" ||
        recent.value("invalidLines", std::size_t{0}) > 0;
    const bool failed = recent.contains("records") && std::any_of(recent["records"].begin(), recent["records"].end(), [](const Json& record) {
        return record["result"] == "failed";
    });
    report.check("recovery", "recovery.recent", invalid || failed ? Status::Warning :
                 stateName == "read" ? Status::Ok : Status::Unavailable, std::move(recent));
}

int recovery(const os::XdgPaths& paths, std::span<char* const> args) {
    const std::string_view command(args.front());
    const std::string_view flag = args.size() == 2 ? args[1] : "";
    if ((command == "status" || command == "list") && (args.size() == 1 || flag == "--json")) {
        const bool json = flag == "--json";
        if (command == "list") return listRecovery(paths, json);
        const auto& state = paths.path(os::XdgDir::State);
        const auto startup = readStartup(state);
        const auto marker = crashMarker(state);
        if (json) {
            printJson({{"state", startup.state}, {"startup", startup.data}, {"crashMarkerPresent", marker},
                       {"unknownStartupValue", startup.unknownStartupValue}});
        } else {
            std::cout << "Startup record " << startup.state << '\n';
            if (startup.data.is_object()) {
                std::cout << "Mode " << startup.data["mode"].get<std::string_view>() << '\n'
                          << "Safe Mode " << (startup.data["safeMode"] == true ? "active" : "inactive") << '\n'
                          << "Last exit ";
                printJson(startup.data["lastExit"]);
                if (startup.data.contains("phase")) {
                    std::cout << "Startup phase " << startup.data["phase"].get<std::string_view>() << '\n';
                }
                std::cout << "Consecutive startup failures " << startup.data["consecutiveFailures"] << '\n';
            }
            std::cout << "Crash marker " << (marker.is_null() ? "unavailable" : marker == true ? "present" : "absent") << '\n';
        }
        return startupWarning(startup) || marker == true ? Warning : Ok;
    }
    if (command == "restore" && flag == "--last-known-good") {
        const auto restored = config::ConfigStore(paths).restoreLastKnownGood();
        return restored ? Ok : printFailure(restored.error());
    }
    if (command == "safe-mode" && flag == "--clear") return clearSafeMode(paths);
    return Usage;
}

int showDiagnostics(const os::XdgPaths& paths) {
    // This IPC protocol version exposes no diagnostics method.
    const auto shell = shellStatus(paths);
    for (const auto& record : recentLogRecords(paths.path(os::XdgDir::State))) printJson(record);
    return liveExit(shell);
}

int showCapabilities(const os::XdgPaths& paths) {
    const auto shell = shellStatus(paths);
    const auto exit = liveExit(shell);
    if (exit == Ok) {
        const auto live = shell->value("capabilities", Json(nullptr));
        Json capabilities = Json::object();
        if (live.is_object()) {
            for (const auto& [key, value] : live.items()) {
                if (capabilities.size() == 64) break;
                if (token(Json(key), 64) && (value.is_boolean() || value.is_number_unsigned())) capabilities[key] = value;
            }
        }
        for (const auto* key : {"compositor_available", "ready", "safe_mode", "lite"}) {
            const auto value = shell->value(key, Json(nullptr));
            if (value.is_boolean()) capabilities[key] = value;
        }
        const auto controls = shell->value("desktop_controls", Json(nullptr));
        if (controls.is_object()) {
            const auto audio = controls.value("audio_available", Json(nullptr));
            if (audio.is_boolean()) capabilities["audio_available"] = audio;
        }
        printJson({{"source", "shell"}, {"capabilities", capabilities}});
    } else {
        Report offline;
        checkWayland(offline, true);
        checkNiri(offline);
        checkTools(offline);
        printJson({{"source", "offline"}, {"checks", offline.checks}});
    }
    return exit;
}

} // namespace jgt::ctl
