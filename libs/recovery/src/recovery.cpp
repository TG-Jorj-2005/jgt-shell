#include <jgt/recovery/recovery.hpp>

#include <algorithm>
#include <array>
#include <cerrno>
#include <ctime>
#include <cstring>
#include <deque>
#include <fcntl.h>
#include <limits>
#include <sys/file.h>
#include <sys/stat.h>
#include <unistd.h>

#include <jgt/core/detail/bounded_json.hpp>

namespace jgt::recovery {
namespace {

using Json = nlohmann::json;
constexpr auto startupFile = "startup.json";
constexpr auto historyFile = "recovery.jsonl";
constexpr auto markerFile = "crash-marker";
constexpr std::size_t startupLimit = 8 * 1024;
constexpr std::size_t historyLimit = 128 * 1024;
constexpr std::size_t entryLimit = 256;
constexpr std::array phases{"unknown", "starting", "ready", "running", "stopped"};
constexpr std::array modes{"normal", "recovery", "safe", "refused"};
constexpr std::array exits{"unknown", "clean", "startup-failure", "crash", "watchdog"};
constexpr std::array strategies{"count-startup-failure", "select-recovery", "enter-safe-mode",
                                "refuse-startup", "record-crash", "watchdog", "audio-reconnect",
                                "niri-resync", "wallpaper-fallback", "memory-shedding",
                                "provider-isolation", "graphics-recreation"};
constexpr std::array details{"", "fatal-signal", "config-and-theme-backup", "config-backup",
                             "theme-backup", "built-in-defaults", "solid-color",
                             "applications", "calculator", "windows", "emoji", "restored"};

std::string_view token(const Json& value, const char* key) {
    const auto found = value.find(key);
    return found != value.end() && found->is_string() ? found->get_ref<const std::string&>() : std::string_view{};
}

template<class Enum, std::size_t Size>
Enum parseToken(std::string_view value, const std::array<const char*, Size>& names) {
    const auto found = std::ranges::find(names, value);
    return found == names.end() ? Enum{} : static_cast<Enum>(found - names.begin());
}

std::string timeToken(const Json& value, const char* key) {
    const auto stamp = token(value, key);
    if (stamp.size() < 20 || stamp.size() > 32 || stamp.back() != 'Z' ||
        stamp.find_first_not_of("0123456789T:.-Z") != stamp.npos) return {};
    return std::string(stamp);
}

std::optional<int> smallNumber(const Json& value, const char* key, int max) {
    const auto found = value.find(key);
    if (found == value.end() || !found->is_number_unsigned() || found->get<std::uint64_t>() >
        static_cast<std::uint64_t>(max)) return {};
    return found->get<int>();
}

Result<std::string> readPrivate(int directory, const char* file, std::size_t limit,
                                std::optional<core::MonoTime> deadline = {}) {
    auto fd = os::openFileForReadAt(directory, file);
    if (!fd) return std::unexpected(fd.error());
    struct stat status {};
    if (::fstat(fd->get(), &status) != 0 || !S_ISREG(status.st_mode) ||
        status.st_uid != ::geteuid() || (status.st_mode & 0777) != 0600 || status.st_nlink != 1) {
        return fail(ErrorCode::SUP_007, "Recovery file ownership or permissions are unsafe");
    }
    return os::readFileBounded(fd->get(), limit, deadline);
}

bool startupFailed(Phase phase) {
    return phase == Phase::Starting || phase == Phase::Ready;
}

} // namespace

std::string_view modeName(Mode mode) noexcept { return modes[static_cast<std::size_t>(mode)]; }

std::string_view recoveryName(core::RecoveryOutcome result) noexcept {
    switch (result) {
    case core::RecoveryOutcome::NotAttempted: return "not-attempted";
    case core::RecoveryOutcome::Succeeded: return "succeeded";
    case core::RecoveryOutcome::Failed: return "failed";
    case core::RecoveryOutcome::Deferred: return "deferred";
    }
    return "not-attempted";
}

std::string wallTime() {
    const auto time = std::chrono::system_clock::now();
    const auto seconds = std::chrono::floor<std::chrono::seconds>(time);
    const auto epoch = std::chrono::system_clock::to_time_t(seconds);
    std::tm utc{};
    if (!::gmtime_r(&epoch, &utc)) return {};
    std::array<char, 32> stamp{};
    const auto count = std::strftime(stamp.data(), stamp.size(), "%Y-%m-%dT%H:%M:%S", &utc);
    if (count != 19) return {};
    const auto micros = std::chrono::duration_cast<std::chrono::microseconds>(time - seconds).count();
    auto fraction = std::to_string(1'000'000 + micros);
    fraction.front() = '.';
    return std::string(stamp.data(), count) + fraction + 'Z';
}

Result<os::UniqueFd> openStateDirectory(const std::filesystem::path& path) {
    if (path.empty()) return fail(ErrorCode::SUP_007, "State directory is unavailable");
    auto directory = os::openStorageDirectory(path);
    if (!directory) return std::unexpected(directory.error());
    struct stat status {};
    if (::fstat(directory->get(), &status) != 0 || status.st_uid != ::geteuid() ||
        (status.st_mode & 0077) != 0 || (status.st_mode & 0300) != 0300 ||
        ::faccessat(directory->get(), ".", W_OK, AT_EACCESS) != 0) {
        return fail(ErrorCode::SUP_007, "State directory is unavailable or read-only");
    }
    if (::flock(directory->get(), LOCK_EX | LOCK_NB) != 0) {
        return fail(ErrorCode::SUP_007, "State directory is already in use", errno);
    }
    return directory;
}

Result<StartupState> readStartup(int directory) {
    const auto contents = readPrivate(directory, startupFile, startupLimit);
    if (!contents) {
        if (contents.error().systemError == ENOENT) return StartupState{};
        return std::unexpected(contents.error());
    }
    auto parsed = core::detail::BoundedJson::parse(*contents, 8);
    if (!parsed || !parsed->is_object() || !parsed->contains("consecutiveFailures") ||
        !(*parsed)["consecutiveFailures"].is_number_unsigned() || !parsed->contains("safeMode") ||
        !(*parsed)["safeMode"].is_boolean() ||
        (parsed->contains("schema") && token(*parsed, "schema") != "jgt.startup.v1")) {
        return fail(ErrorCode::SUP_007, "Startup state is invalid");
    }
    StartupState state;
    state.consecutiveFailures = (*parsed)["consecutiveFailures"].get<std::uint64_t>();
    state.safeLatched = (*parsed)["safeMode"].get<bool>();
    state.mode = state.safeLatched ? Mode::Safe : Mode::Normal;
    if (parsed->contains("mode")) state.mode = parseToken<Mode>(token(*parsed, "mode"), modes);
    state.phase = parseToken<Phase>(token(*parsed, "phase"), phases);
    state.lastStart = timeToken(*parsed, "lastStart");
    state.readyAt = timeToken(*parsed, "readyAt");
    if (const auto last = parsed->find("lastExit"); last != parsed->end() && last->is_object()) {
        state.lastExit = {parseToken<ExitKind>(token(*last, "kind"), exits),
                          smallNumber(*last, "signal", 127), smallNumber(*last, "status", 255),
                          timeToken(*last, "at")};
    }
    return state;
}

Result<void> writeStartup(int directory, const StartupState& state) {
    Json exit{{"kind", exits[static_cast<std::size_t>(state.lastExit.kind)]}};
    if (state.lastExit.signal) exit["signal"] = *state.lastExit.signal;
    if (state.lastExit.status) exit["status"] = *state.lastExit.status;
    if (!state.lastExit.at.empty()) exit["at"] = state.lastExit.at;
    Json value{{"schema", "jgt.startup.v1"}, {"consecutiveFailures", state.consecutiveFailures},
               {"safeMode", (state.mode == Mode::Safe && state.safeLatched) || state.mode == Mode::Refused},
               {"phase", phases[static_cast<std::size_t>(state.phase)]}, {"mode", modeName(state.mode)},
               {"lastStart", state.lastStart}, {"lastExit", std::move(exit)}};
    if (!state.readyAt.empty()) value["readyAt"] = state.readyAt;
    auto bytes = value.dump() + '\n';
    if (bytes.size() > startupLimit) return fail(ErrorCode::SUP_007, "Startup state exceeds limit");
    return os::atomicWriteAt(directory, startupFile, bytes);
}

StartupState beginStartup(StartupState previous, std::optional<CrashMarker> marker, bool forceSafe,
                          std::string now) {
    if (previous.mode == Mode::Refused) return previous;

    const bool early = startupFailed(previous.phase);
    const bool abnormal = early || previous.phase == Phase::Running || marker.has_value();
    if (abnormal) {
        const auto status = previous.lastExit.at > previous.lastStart ? previous.lastExit.status : std::nullopt;
        previous.lastExit = {marker ? ExitKind::Crash : early ? ExitKind::StartupFailure : ExitKind::Crash,
                             marker ? std::optional<int>(marker->signal) : std::nullopt,
                             marker ? std::nullopt : status, now};
    } else if (previous.phase == Phase::Stopped) {
        previous.lastExit.kind = ExitKind::Clean;
        previous.consecutiveFailures = 0;
    }
    if (early && previous.consecutiveFailures < std::numeric_limits<std::uint64_t>::max()) {
        ++previous.consecutiveFailures;
    }

    const bool latched = previous.mode == Mode::Safe && previous.safeLatched;
    if (abnormal && latched) {
        previous.mode = Mode::Refused;
        previous.lastExit.status = 78;
        return previous;
    }
    previous.safeLatched = latched || previous.consecutiveFailures >= 2;
    previous.mode = forceSafe || previous.safeLatched ? Mode::Safe :
        previous.consecutiveFailures == 1 ? Mode::Recovery : Mode::Normal;
    previous.phase = Phase::Starting;
    previous.lastStart = std::move(now);
    previous.readyAt.clear();
    return previous;
}

void advanceStartup(StartupState& state, core::MonoDuration sinceReady, core::MonoDuration healthy) noexcept {
    if (state.phase == Phase::Ready && sinceReady >= stableAfter) state.phase = Phase::Running;
    if (state.phase == Phase::Running && healthy >= resetAfter) state.consecutiveFailures = 0;
}

void finishStartup(StartupState& state, bool clean, int status, std::string now) {
    if (clean) {
        state.phase = Phase::Stopped;
        state.consecutiveFailures = 0;
        if (state.mode == Mode::Safe && !state.safeLatched) state.mode = Mode::Normal;
        state.lastExit = {ExitKind::Clean, {}, status, std::move(now)};
    } else {
        const bool early = startupFailed(state.phase);
        if (state.mode == Mode::Safe && state.safeLatched) {
            state.mode = Mode::Refused;
            if (early && state.consecutiveFailures < std::numeric_limits<std::uint64_t>::max()) {
                ++state.consecutiveFailures;
            }
        }
        state.lastExit = {early ? ExitKind::StartupFailure : ExitKind::Crash, {}, status, std::move(now)};
    }
}

Result<std::optional<CrashMarker>> readCrashMarker(int directory, std::optional<core::MonoTime> deadline) {
    const auto bytes = readPrivate(directory, markerFile, sizeof(CrashMarker), deadline);
    if (!bytes) {
        if (bytes.error().systemError == ENOENT) return std::optional<CrashMarker>{};
        return std::unexpected(bytes.error());
    }
    if (bytes->size() != sizeof(CrashMarker)) return fail(ErrorCode::SUP_007, "Crash marker has an invalid size");
    CrashMarker marker{};
    std::memcpy(&marker, bytes->data(), sizeof marker);
    if (marker.signal <= 0 || marker.signal >= 128 || marker.monotonicSeconds < 0 ||
        marker.monotonicNanos < 0 || marker.monotonicNanos >= 1'000'000'000) {
        return fail(ErrorCode::SUP_007, "Crash marker is invalid");
    }
    return std::optional(marker);
}

Result<void> removeCrashMarker(int directory) {
    if (::unlinkat(directory, markerFile, 0) < 0 && errno != ENOENT) {
        return fail(ErrorCode::SUP_007, "Could not remove recorded crash marker", errno);
    }
    return {};
}

std::string_view strategyName(Strategy strategy) noexcept {
    return strategies[static_cast<std::size_t>(strategy)];
}

std::string_view detailName(Detail detail) noexcept {
    return details[static_cast<std::size_t>(detail)];
}

RecoveryHistory::RecoveryHistory(int directory, bool inspect)
    : directory_(::fcntl(directory, F_DUPFD_CLOEXEC, 0)) {
    if (inspect) recent_.emplace();
}

std::vector<RecoveryHistory::Entry> RecoveryHistory::recent() const {
    const std::scoped_lock lock(mutex_);
    return recent_ ? *recent_ : std::vector<Entry>{};
}

std::size_t RecoveryHistory::inspectionBytes() const {
    const std::scoped_lock lock(mutex_);
    if (!recent_) return 0;
    std::size_t bytes = recent_->capacity() * sizeof(Entry);
    for (const auto& entry : *recent_) bytes += entry.at.capacity() + 1;
    return bytes;
}

void RecoveryHistory::record(ErrorCode code, Strategy strategy, std::uint32_t attempt,
                             core::RecoveryOutcome result, Detail detail) {
    auto stamp = wallTime();
    const std::scoped_lock lock(mutex_);
    if (pending_.size() == entryLimit) pending_.erase(pending_.begin());
    pending_.push_back({std::move(stamp), code, strategy, attempt, result, detail});
    if (recent_) {
        if (recent_->size() == entryLimit) recent_->erase(recent_->begin());
        recent_->push_back(pending_.back());
    }
}

bool RecoveryHistory::pending() const {
    const std::scoped_lock lock(mutex_);
    return !pending_.empty();
}

Result<void> RecoveryHistory::flush() {
    const std::scoped_lock writer(writer_);
    std::vector<Entry> batch;
    {
        const std::scoped_lock lock(mutex_);
        batch.swap(pending_);
    }
    if (batch.empty()) return {};

    const auto save = [&]() -> Result<void> {
        auto existing = readPrivate(directory_.get(), historyFile, historyLimit);
        if (!existing && existing.error().systemError != ENOENT) return std::unexpected(existing.error());
        std::deque<std::string> lines;
        std::size_t bytes = 0;
        std::uint64_t sequence = 0;
        const auto append = [&](std::string line) {
            bytes += line.size();
            lines.push_back(std::move(line));
            while (lines.size() > entryLimit || bytes > historyLimit) {
                bytes -= lines.front().size();
                lines.pop_front();
            }
        };
        std::string_view tail = existing ? std::string_view(*existing) : std::string_view{};
        while (!tail.empty()) {
            const auto end = tail.find('\n');
            const auto line = tail.substr(0, end);
            tail.remove_prefix(end == tail.npos ? tail.size() : end + 1);
            const auto parsed = core::detail::BoundedJson::parse(line, 8);
            if (!parsed || !parsed->is_object() || token(*parsed, "schema") != "jgt.recovery.v1") continue;
            const auto seq = parsed->find("seq");
            if (seq == parsed->end() || !seq->is_number_unsigned()) continue;
            sequence = std::max(sequence, seq->get<std::uint64_t>());
            append(std::string(line) + '\n');
        }
        for (const auto& entry : batch) {
            const auto* info = errorInfo(entry.code);
            if (!info) continue;
            if (sequence == std::numeric_limits<std::uint64_t>::max()) {
                sequence = 0;
                lines.clear();
                bytes = 0;
            }
            Json line{{"schema", "jgt.recovery.v1"}, {"ts_wall", entry.at}, {"seq", ++sequence},
                      {"module", "Supervisor"}, {"code", info->id},
                      {"strategy", strategyName(entry.strategy)},
                      {"attempt", entry.attempt}, {"result", recoveryName(entry.result)}};
            if (entry.detail != Detail::None) line["detail"] = detailName(entry.detail);
            append(line.dump() + '\n');
        }
        std::string output;
        output.reserve(bytes);
        for (const auto& line : lines) output += line;
        return os::atomicWriteAt(directory_.get(), historyFile, output);
    };
    auto saved = save();
    if (!saved && saved.error().outcome != ErrorOutcome::DurabilityUncertain) {
        const std::scoped_lock lock(mutex_);
        const auto keep = std::min(batch.size(), entryLimit - pending_.size());
        pending_.insert(pending_.begin(), std::make_move_iterator(batch.end() - static_cast<std::ptrdiff_t>(keep)),
                        std::make_move_iterator(batch.end()));
    }
    return saved;
}

} // namespace jgt::recovery
