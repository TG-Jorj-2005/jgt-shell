#pragma once

#include <ctime>
#include <span>

#include <jgt/ipc/ipc.hpp>

namespace jgt::ctl {

using ipc::Json;
enum Exit { Ok = 0, Warning = 1, Errors = 2, Internal = 3, Offline = 4,
            IpcFailure = 5, Rejected = 6, Usage = 64 };
enum class Status { Ok, Warning, Error, Unavailable, Skipped };

struct Report {
    int exit = Ok;
    Json checks = Json::array();

    void check(std::string_view module, std::string_view id, Status status, Json observed,
               std::string_view action = {}, std::optional<ErrorCode> code = {});
};

std::string_view codeId(ErrorCode code);
bool shellOffline(const Error& error);
Result<Json> requestShell(const os::XdgPaths& paths, std::string_view method, const Json& params = Json::object(),
                          pid_t* peerPid = nullptr);
Result<Json> shellStatus(const os::XdgPaths& paths, pid_t* peerPid = nullptr);
std::string utc(std::time_t time);
std::string redact(std::string_view text);
Json redactJson(Json value);
void printJson(const Json& value);
bool oneOf(const Json& value, std::initializer_list<std::string_view> options);
bool token(const Json& value, std::size_t limit, std::string_view punctuation = "._-");
bool timestamp(const Json& value);

int doctor(const os::XdgPaths& paths, std::span<char* const> args);
int recovery(const os::XdgPaths& paths, std::span<char* const> args);
int createReport(const os::XdgPaths& paths, std::span<char* const> args);
void reportMachineChecks(Report& report);
void reportGraphicsChecks(Report& report, const Result<Json>& status, bool probe);
Json reportRecovery(const os::XdgPaths& paths);

struct ReportLogs {
    std::string bytes;
    std::string_view source;
    std::size_t invalidLines = 0;
    std::size_t droppedFields = 0;
    bool limited = false;
    bool unreadable = false;
};
ReportLogs reportLogs(const os::XdgPaths& paths, const Json& recent);
int showDiagnostics(const os::XdgPaths& paths);
int showCapabilities(const os::XdgPaths& paths);
void checkRecovery(Report& report, const os::XdgPaths& paths);
void checkWayland(Report& report, bool globals);
void checkNiri(Report& report);
void checkTools(Report& report);
void checkAudio(Report& report, bool probe);
void checkSystemBus(Report& report, bool network, bool bluetooth);
void checkSessionBus(Report& report);

} // namespace jgt::ctl
