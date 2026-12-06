#include <jgt/diagnostics/logger.hpp>

#include <algorithm>
#include <array>
#include <atomic>
#include <cerrno>
#include <charconv>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <format>
#include <limits>
#include <mutex>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

#include <jgt/core/time.hpp>
#include <jgt/os/atomic_file.hpp>
#include <jgt/os/xdg.hpp>

#ifdef JGT_HAVE_JOURNALD
// The default macro includes the absolute build-time source path.
#define SD_JOURNAL_SUPPRESS_LOCATION
#include <systemd/sd-journal.h>
#endif

namespace jgt::diagnostics {
namespace {

constexpr auto moduleCount = static_cast<std::size_t>(ModuleId::Count);
constexpr auto moduleNames = std::to_array<std::string_view>({
    "core", "diagnostics", "platform", "wayland", "graphics", "engine",
    "config", "theme", "ipc", "niri", "desktop", "control", "services", "extensions",
    "audio", "network", "bluetooth", "media", "notifications", "clipboard", "launcher",
    "wallpaper", "recovery", "supervisor"});
static_assert(moduleNames.size() == moduleCount);
constexpr std::array<std::string_view, 6> levelNames{"TRACE", "DEBUG", "INFO", "WARN", "ERROR", "FATAL"};
constexpr std::array<std::string_view, 9> operationNames{
    "initialize", "start", "run", "stop", "read", "write", "dispatch", "render", "recover"};
constexpr std::array<std::string_view, 4> recoveryNames{"not-attempted", "succeeded", "failed", "deferred"};

// Closing a cell with an exchange accounts for notes racing with shutdown.
constexpr auto realtimeClosed = std::uint64_t{1} << 63;
static_assert(std::atomic<std::uint64_t>::is_always_lock_free);
static_assert(std::atomic<bool>::is_always_lock_free);
constinit std::atomic<std::uint64_t> recordSequence{0};
constinit std::atomic<std::uint64_t> operationSequence{0};

struct VerbosityOverrides {
    std::optional<Level> minimum;
    std::array<std::optional<Level>, moduleCount> modules{};
};

std::optional<VerbosityOverrides> parseVerbosity(const char* setting) noexcept {
    constexpr std::array<std::string_view, levelNames.size()> levels{
        "trace", "debug", "info", "warn", "error", "fatal"};
    constexpr std::size_t maxBytes = 1024;
    const auto length = ::strnlen(setting, maxBytes + 1);
    if (length > maxBytes) {
        return std::nullopt;
    }
    std::string_view remaining(setting, length);
    VerbosityOverrides result;
    for (unsigned entries = 0; entries < 32; ++entries) {
        const auto comma = remaining.find(',');
        const auto entry = remaining.substr(0, comma);
        const auto equals = entry.find('=');
        const auto level = std::ranges::find(levels, equals == entry.npos ? entry : entry.substr(equals + 1));
        if (level == levels.end()) {
            return std::nullopt;
        }
        const auto minimum = static_cast<Level>(level - levels.begin());
        if (equals == entry.npos) {
            result.minimum = minimum;
        } else if (const auto module = moduleId(entry.substr(0, equals))) {
            result.modules[static_cast<std::size_t>(*module)] = minimum;
        } else {
            return std::nullopt;
        }
        if (comma == remaining.npos) {
            return result;
        }
        remaining.remove_prefix(comma + 1);
    }
    return std::nullopt;
}

std::string_view checkedAppId(std::optional<std::string_view> input) noexcept {
    constexpr std::string_view allowed =
        "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789._-";
    if (!input || input->size() > 255 || input->find_first_not_of(allowed) != input->npos) {
        return {};
    }
    return *input;
}

os::UniqueFd openLogs() {
    const auto paths = os::XdgPaths::fromEnvironment();
    if (!paths || !paths->ensureDir(os::XdgDir::State)) {
        return os::UniqueFd{};
    }
    constexpr int flags = O_RDONLY | O_CLOEXEC | O_DIRECTORY | O_NOFOLLOW;
    const os::UniqueFd state(::open(paths->path(os::XdgDir::State).c_str(), flags));
    struct stat status {};
    if (!state || ::fstat(state.get(), &status) != 0 || status.st_uid != ::geteuid() ||
        (status.st_mode & 0022) != 0 ||
        (::mkdirat(state.get(), "logs", 0700) != 0 && errno != EEXIST)) {
        return os::UniqueFd{};
    }
    os::UniqueFd logs(::openat(state.get(), "logs", flags));
    if (!logs || ::fstat(logs.get(), &status) != 0 || status.st_uid != ::geteuid() ||
        (status.st_mode & 0777) != 0700) {
        return os::UniqueFd{};
    }
    return logs;
}

void appendFile(int directory, std::string_view line) {
    constexpr off_t limit = 5 * 1024 * 1024;
    constexpr std::array names{"shell.jsonl", "shell.jsonl.1", "shell.jsonl.2", "shell.jsonl.3"};
    constexpr int flags = O_WRONLY | O_APPEND | O_CREAT | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK;
    const auto lock = os::FileLock::acquireAt(directory, false);
    if (!lock || line.size() > static_cast<std::size_t>(limit)) {
        return;
    }
    os::UniqueFd file(::openat(directory, names.front(), flags, 0600));
    struct stat status {};
    if (!file || ::fstat(file.get(), &status) != 0 || !S_ISREG(status.st_mode) ||
        status.st_uid != ::geteuid() || status.st_nlink != 1 || (status.st_mode & 0077) != 0) {
        return;
    }
    if (status.st_size > limit - static_cast<off_t>(line.size())) {
        file.reset();
        for (auto next = names.size() - 1; next > 0; --next) {
            if (::renameat(directory, names[next - 1], directory, names[next]) != 0 && errno != ENOENT) {
                return;
            }
        }
        file.reset(::openat(directory, names.front(), flags | O_EXCL, 0600));
        if (!file) {
            return;
        }
        status.st_size = 0;
    }

    while (!line.empty()) {
        const auto written = ::write(file.get(), line.data(), line.size());
        if (written > 0) {
            line.remove_prefix(static_cast<std::size_t>(written));
        } else if (written == 0 || errno != EINTR) {
            ::ftruncate(file.get(), status.st_size);
            return;
        }
    }
}

void appendQuoted(std::string& output, std::string_view text) {
    output += '"';
    for (const char character : text) {
        switch (character) {
        case '"': output += "\\\""; break;
        case '\\': output += "\\\\"; break;
        default:
            if (static_cast<unsigned char>(character) < 0x20) {
                std::format_to(std::back_inserter(output), "\\u{:04x}", static_cast<unsigned>(character));
            } else {
                output += character;
            }
        }
    }
    output += '"';
}

class Ring {
public:
    void append(std::string_view text) noexcept {
        const auto length = static_cast<std::uint32_t>(text.size());
        const auto bytes = sizeof(length) + text.size();
        if (bytes > data_.size()) {
            return;
        }
        while (used_ + bytes > data_.size()) {
            const auto discarded = sizeof(length) + lengthAt(head_);
            head_ = (head_ + discarded) % data_.size();
            used_ -= discarded;
        }
        const auto tail = (head_ + used_) % data_.size();
        copyIn(tail, reinterpret_cast<const char*>(&length), sizeof(length));
        copyIn((tail + sizeof(length)) % data_.size(), text.data(), text.size());
        used_ += bytes;
    }

    std::vector<std::string> snapshot() const {
        std::vector<std::string> records;
        auto offset = head_;
        auto left = used_;
        while (left != 0) {
            const auto length = lengthAt(offset);
            std::string record(length, '\0');
            copyOut((offset + sizeof(length)) % data_.size(), record.data(), length);
            records.push_back(std::move(record));
            left -= sizeof(length) + length;
            offset = (offset + sizeof(length) + length) % data_.size();
        }
        return records;
    }

    std::size_t bytes() const noexcept { return used_; }

private:
    std::uint32_t lengthAt(std::size_t offset) const noexcept {
        std::uint32_t length = 0;
        copyOut(offset, reinterpret_cast<char*>(&length), sizeof(length));
        return length;
    }

    void copyIn(std::size_t offset, const char* data, std::size_t length) noexcept {
        const auto first = std::min(length, data_.size() - offset);
        std::memcpy(data_.data() + offset, data, first);
        std::memcpy(data_.data(), data + first, length - first);
    }

    void copyOut(std::size_t offset, char* data, std::size_t length) const noexcept {
        const auto first = std::min(length, data_.size() - offset);
        std::memcpy(data, data_.data() + offset, first);
        std::memcpy(data + first, data_.data(), length - first);
    }

    std::array<char, Logger::ringCapacity> data_{};
    std::size_t head_ = 0;
    std::size_t used_ = 0;
};

struct Bucket {
    core::MonoTime last{};
    std::uint32_t tokens = 0;
    std::uint64_t suppressed = 0;
    bool initialized = false;

    bool consume(core::MonoTime now, std::uint32_t burst, core::MonoDuration refill) noexcept {
        if (!initialized) {
            initialized = true;
            last = now;
            tokens = burst;
        }
        if (const auto elapsed = (now - last) / refill; elapsed > 0) {
            const auto capacity = static_cast<decltype((now - last) / refill)>(burst - tokens);
            tokens += static_cast<std::uint32_t>(std::min(elapsed, capacity));
            last += elapsed * refill;
        }
        if (tokens == 0) {
            if (suppressed != std::numeric_limits<std::uint64_t>::max()) {
                ++suppressed;
            }
            return false;
        }
        --tokens;
        return true;
    }
};

std::string serializeFields(const LogRecord& record, std::string_view home) {
    std::string text;
    const auto appendField = [&](std::string_view value, std::size_t limit = std::string_view::npos) {
        const auto redacted = redactHome(value, home);
        appendQuoted(text, std::string_view(redacted).substr(0, limit));
    };
    const auto appendNumber = [&](std::string_view name, auto value) {
        if (value) {
            std::format_to(std::back_inserter(text), "\"{}\":{}", name, *value);
            text += ',';
        }
    };
    appendNumber("id", record.fields.id);
    appendNumber("count", record.fields.count);
    appendNumber("duration_us", record.fields.durationMicroseconds);
    appendNumber("errno", record.fields.systemError);
    if (auto app = checkedAppId(record.fields.appId); !app.empty()) {
        text += "\"app_id\":";
        appendField(app);
        text += ',';
    }
    const auto appendGraphics = [&](std::string_view name, std::string_view value) {
        std::format_to(std::back_inserter(text), "\"{}\":", name);
        appendField(value, 256);
        text += ',';
    };
    if (const auto& graphics = record.fields.graphics; graphics && record.module == ModuleId::Graphics) {
        appendGraphics("egl_vendor", graphics->eglVendor);
        appendGraphics("egl_version", graphics->eglVersion);
        appendGraphics("gl_vendor", graphics->glVendor);
        appendGraphics("gl_renderer", graphics->glRenderer);
        appendGraphics("gl_version", graphics->glVersion);
        text += graphics->software ? "\"software\":true," : "\"software\":false,";
    }
    if (const auto& selection = record.fields.vendorSelection; selection && record.module == ModuleId::Graphics) {
        appendGraphics("egl_policy", selection->policy);
        appendGraphics("main_device_driver", selection->mainDeviceDriver);
        appendGraphics("egl_selected_vendor", selection->vendor);
        appendGraphics("egl_selection_reason", selection->reason);
    }
    if (record.module == ModuleId::Graphics && record.fields.shaderDiagnostic) {
        text += "\"shader_diagnostic\":";
        appendField(*record.fields.shaderDiagnostic, 1024);
        text += ',';
    }
    if (!text.empty()) {
        text.pop_back();
    }
    return text;
}

struct Event {
    Level level;
    ModuleId module;
    std::optional<ErrorCode> code;
    Operation operation;
    std::uint32_t recoveryAttempt;
    RecoveryResult recoveryResult;
    std::optional<std::uint64_t> opId;
    std::string fields;

    bool operator==(const Event&) const = default;
};

struct Repeat {
    Event event;
    core::MonoTime deadline;
    std::uint64_t count = 0;   // identical records held back after the threshold
    std::uint32_t written = 1; // identical records written in this window
    std::size_t bytes = 0;     // exactly what repeatBytes was charged for this entry
};

constexpr std::size_t repeatCapacity = 64;
constexpr std::size_t repeatBytesLimit = 128 * 1024;

} // namespace

struct Logger::State {
    explicit State(LoggerOptions value) : options(value) {
        if (const auto* path = std::getenv("HOME")) {
            home = path;
        }
        verbosity.fill(options.minimumLevel);
        repeats.reserve(repeatCapacity);
        options.burst = std::max(options.burst, 1U);
        const auto interval = std::clamp(options.refillInterval, std::chrono::milliseconds{1},
                                         std::chrono::milliseconds{86400000});
        refill = std::chrono::duration_cast<core::MonoDuration>(interval);
        repeatWindow = std::clamp(options.repeatWindow, std::chrono::milliseconds{0},
                                  std::chrono::milliseconds{86400000});
        repeatThreshold = std::max(options.repeatThreshold, 1U);
    }

    void write(const LogRecord& record, core::MonoTime now, bool force = false);
    void emit(const Event& event, core::MonoTime now, std::uint64_t suppressed, std::uint64_t repeated);
    void closeRepeat(core::MonoTime now) noexcept;
    void expire(core::MonoTime now) noexcept;
    void drain(core::MonoTime now, bool closing) noexcept;
    void flush(core::MonoTime now, bool closing) noexcept;

    LoggerOptions options;
    std::string home;
    std::optional<os::UniqueFd> logs;
    core::MonoDuration refill;
    core::MonoDuration repeatWindow;
    std::uint32_t repeatThreshold = 3;
    mutable std::mutex mutex;
    Ring ring;
    std::array<Level, moduleCount> verbosity;
    VerbosityOverrides overrides;
    std::array<std::array<Bucket, errorCatalogue.size() + 1>, moduleCount> buckets{};
    std::vector<Repeat> repeats;
    std::size_t repeatBytes = 0;
    std::array<std::array<std::atomic<std::uint64_t>, errorCatalogue.size()>, moduleCount> realtime{};
    std::atomic<bool> realtimePending{false};
    std::atomic<std::uint64_t> dropped{0};
    bool stopped = false;
};

std::string redactHome(std::string_view text, std::string_view home) {
    while (home.size() > 1 && home.back() == '/') {
        home.remove_suffix(1);
    }
    if (home.size() <= 1 || home.front() != '/') {
        return std::string(text);
    }

    const auto delimiter = [](char character) {
        return std::string_view{" \t\r\n\"'=:,;()[]{}<>\x60"}.find(character) != std::string_view::npos;
    };
    std::string output;
    std::size_t copied = 0;
    for (auto match = text.find(home); match != text.npos; match = text.find(home, match + home.size())) {
        const auto end = match + home.size();
        if (end == text.size() || text[end] == '/' || delimiter(text[end])) {
            output.append(text.substr(copied, match - copied));
            output += '~';
            copied = end;
        }
    }
    output.append(text.substr(copied));
    return output;
}

Logger::Logger(LoggerOptions options) : state_(std::make_unique<State>(options)) {
    if (const auto* setting = std::getenv("JGT_LOG")) {
        if (auto parsed = parseVerbosity(setting)) {
            state_->overrides = *parsed;
        } else {
            try {
                state_->write({.level = Level::Warn, .module = ModuleId::Diagnostics,
                               .code = ErrorCode::DIAG_001, .operation = Operation::Read, .fields = {}},
                              core::monoNow(), true);
            } catch (...) {
                // Diagnostics remain best-effort if the process is out of memory.
            }
        }
    }
}

Logger::~Logger() { shutdown(); }

std::uint64_t nextOperationId() noexcept {
    return operationSequence.fetch_add(1, std::memory_order_relaxed) + 1;
}

bool stderrIsJournal() noexcept {
    const auto* stream = std::getenv("JOURNAL_STREAM");
    if (!stream) {
        return false;
    }
    // "dev:inode" in decimal. from_chars reports overflow, unlike sscanf.
    const std::string_view text(stream);
    const auto colon = text.find(':');
    const auto number = [](std::string_view digits, unsigned long long& value) {
        const auto [end, error] = std::from_chars(digits.data(), digits.data() + digits.size(), value);
        return !digits.empty() && error == std::errc{} && end == digits.data() + digits.size();
    };
    unsigned long long device = 0;
    unsigned long long inode = 0;
    if (colon == std::string_view::npos || !number(text.substr(0, colon), device) ||
        !number(text.substr(colon + 1), inode)) {
        return false;
    }
    struct stat status {};
    if (::fstat(STDERR_FILENO, &status) != 0) {
        return false;
    }
    return static_cast<unsigned long long>(status.st_dev) == device &&
        static_cast<unsigned long long>(status.st_ino) == inode;
}

std::optional<ModuleId> moduleId(std::string_view name) noexcept {
    const auto found = std::ranges::find(moduleNames, name);
    if (found == moduleNames.end()) {
        return std::nullopt;
    }
    return static_cast<ModuleId>(found - moduleNames.begin());
}

Level levelFor(Severity severity) noexcept {
    switch (severity) {
    case Severity::Info: return Level::Info;
    case Severity::Warning: return Level::Warn;
    case Severity::Error: return Level::Error;
    case Severity::Fatal: return Level::Fatal;
    }
    return Level::Info;
}

void Logger::setVerbosity(ModuleId module, Level minimum) noexcept {
    const auto index = static_cast<std::size_t>(module);
    if (index < moduleCount) {
        const std::scoped_lock lock(state_->mutex);
        state_->verbosity[index] = minimum;
    }
}

void Logger::State::write(const LogRecord& record, core::MonoTime now, bool force) {
    expire(now);
    const auto module = static_cast<std::size_t>(record.module);
    const auto level = static_cast<std::size_t>(record.level);
    const auto operation = static_cast<std::size_t>(record.operation);
    const auto recovery = static_cast<std::size_t>(record.recoveryResult);
    const auto code = record.code ? errorInfo(*record.code) : nullptr;
    if (module >= moduleCount || level >= levelNames.size() ||
        operation >= operationNames.size() || recovery >= recoveryNames.size() ||
        (record.code && !code)) {
        return;
    }
    const auto minimum = overrides.modules[module].value_or(overrides.minimum.value_or(verbosity[module]));
    if (!force && record.level < minimum) {
        return;
    }

    Event event{record.level, record.module, record.code, record.operation, record.recoveryAttempt,
                record.recoveryResult, record.opId, serializeFields(record, home)};
    const bool aggregate = !force && repeatWindow > core::MonoDuration::zero();
    Repeat* window = nullptr;
    if (aggregate) {
        const auto previous = std::ranges::find(repeats, event, &Repeat::event);
        if (previous != repeats.end()) {
            // The first repeatThreshold identical records stay visible at once; later ones are
            // counted and summarised when the window closes.
            if (previous->written >= repeatThreshold) {
                if (previous->count != std::numeric_limits<std::uint64_t>::max()) {
                    ++previous->count;
                }
                return;
            }
            window = &*previous;
        }
    }

    auto& bucket = buckets[module][code ? static_cast<std::size_t>(code->code) : errorCatalogue.size()];
    if (!force && !bucket.consume(now, options.burst, refill)) {
        return;
    }
    emit(event, now, bucket.suppressed, 0);
    bucket.suppressed = 0;
    if (window) {
        ++window->written;
    } else if (const auto bytes = event.fields.capacity(); aggregate && bytes <= repeatBytesLimit) {
        while (!repeats.empty() && (repeats.size() == repeatCapacity || repeatBytes + bytes > repeatBytesLimit)) {
            closeRepeat(now);
        }
        repeatBytes += bytes;
        repeats.push_back({std::move(event), now + repeatWindow, 0, 1, bytes});
    }
}

void Logger::State::emit(const Event& event, core::MonoTime now, std::uint64_t suppressed,
                         std::uint64_t repeated) {
    const auto module = static_cast<std::size_t>(event.module);
    const auto level = static_cast<std::size_t>(event.level);
    const auto operation = operationNames[static_cast<std::size_t>(event.operation)];
    const auto recovery = recoveryNames[static_cast<std::size_t>(event.recoveryResult)];
    const auto code = event.code ? errorInfo(*event.code) : nullptr;
    const auto id = code ? code->id : std::string_view{"-"};
    const auto mono = std::chrono::duration_cast<std::chrono::microseconds>(now.time_since_epoch());
    const auto wall = std::chrono::duration_cast<std::chrono::microseconds>(
        std::chrono::system_clock::now().time_since_epoch());
    const auto seq = recordSequence.fetch_add(1, std::memory_order_relaxed) + 1;
    auto text = std::format(
        R"({{"seq":{},"ts_mono":{},"ts_wall":{},"level":"{}","module":"{}","code":"{}","op":"{}","msg":)",
        seq, mono.count(), wall.count(), levelNames[level], moduleNames[module], id, operation);
    appendQuoted(text, code ? code->title : operation);
    if (event.opId) {
        std::format_to(std::back_inserter(text), R"(,"op_id":{})", *event.opId);
    }
    text += ",\"fields\":{";
    text += event.fields;
    if (suppressed != 0) {
        if (!event.fields.empty()) {
            text += ',';
        }
        std::format_to(std::back_inserter(text), R"("suppressed":{})", suppressed);
    }
    std::format_to(std::back_inserter(text), R"(}},"recovery":{{"attempt":{},"result":"{}"}})",
                   event.recoveryAttempt, recovery);
    if (repeated != 0) {
        std::format_to(std::back_inserter(text), R"(,"repeated":{})", repeated);
    }
    text += '}';
    ring.append(text);

    if (options.stderrSink) {
        std::fprintf(stderr, "%s\n", text.c_str());
    }
    bool journalDelivered = false;
#ifdef JGT_HAVE_JOURNALD
    if (options.journalSink) {
        constexpr std::array priorities{7, 7, 6, 4, 3, 2};
        // String views are passed with explicit lengths; they need not be NUL-terminated.
        const auto length = [](std::string_view value) { return static_cast<int>(value.size()); };
        const auto moduleName = moduleNames[module];
        const auto sent = sd_journal_send("MESSAGE=%s", text.c_str(),
            "JGT_MODULE=%.*s", length(moduleName), moduleName.data(), "JGT_CODE=%.*s", length(id), id.data(),
            "JGT_OP=%.*s", length(operation), operation.data(), "JGT_SEQ=%llu",
            static_cast<unsigned long long>(seq), "PRIORITY=%d", priorities[level], nullptr);
        // libsystemd also returns success when the journal socket is absent.
        journalDelivered = sent >= 0 && ::access("/run/systemd/journal/socket", F_OK) == 0;
    }
#endif
    if (!journalDelivered && options.stateFileFallback) {
        if (!logs) {
            logs.emplace(openLogs());
        }
        if (*logs) {
            text += '\n';
            appendFile(logs->get(), text);
        }
    }
}

void Logger::State::closeRepeat(core::MonoTime now) noexcept {
    const auto& repeat = repeats.front();
    if (repeat.count != 0) {
        try {
            // Summaries report previously admitted events, so they spend no bucket tokens.
            emit(repeat.event, now, 0, repeat.count);
        } catch (...) {
            // Continue closing other windows if a sink or allocation fails.
        }
    }
    repeatBytes -= repeat.bytes;
    repeats.erase(repeats.begin());
}

void Logger::State::expire(core::MonoTime now) noexcept {
    while (!repeats.empty() && repeats.front().deadline <= now) {
        closeRepeat(now);
    }
}

void Logger::State::drain(core::MonoTime now, bool closing) noexcept {
    const bool pending = realtimePending.exchange(false, std::memory_order_acquire);
    if (!pending && !closing) {
        return;
    }
    for (std::size_t module = 0; module < realtime.size(); ++module) {
        for (std::size_t code = 0; code < realtime[module].size(); ++code) {
            const auto count = realtime[module][code].exchange(closing ? realtimeClosed : 0,
                                                                std::memory_order_relaxed);
            if (count != 0) {
                try {
                    const LogFields fields{.id = {}, .count = count, .durationMicroseconds = {},
                                           .systemError = {}, .appId = {}};
                    write({.level = levelFor(errorCatalogue[code].severity), .module = static_cast<ModuleId>(module),
                           .code = errorCatalogue[code].code, .fields = fields}, now);
                } catch (...) {
                    // A failed record does not prevent draining the remaining counters.
                }
            }
        }
    }
}

void Logger::State::flush(core::MonoTime now, bool closing) noexcept {
    drain(now, closing);
    while (!repeats.empty()) {
        closeRepeat(now);
    }
    if (options.stderrSink) {
        std::fflush(stderr);
    }
}

void Logger::write(const LogRecord& record) noexcept {
    try {
        const std::scoped_lock lock(state_->mutex);
        if (state_->stopped) {
            state_->dropped.fetch_add(1, std::memory_order_relaxed);
            return;
        }
        state_->write(record, core::monoNow());
    } catch (...) {
        // Logging is best-effort if an ordinary thread is out of memory.
    }
}

void Logger::noteRealtime(ModuleId module, ErrorCode code) noexcept {
    const auto moduleIndex = static_cast<std::size_t>(module);
    const auto codeIndex = static_cast<std::size_t>(code);
    if (moduleIndex >= moduleCount || codeIndex >= errorCatalogue.size()) {
        return;
    }
    const auto previous = state_->realtime[moduleIndex][codeIndex].fetch_add(1, std::memory_order_relaxed);
    if ((previous & realtimeClosed) != 0) {
        state_->dropped.fetch_add(1, std::memory_order_relaxed);
    } else {
        state_->realtimePending.store(true, std::memory_order_release);
    }
}

void Logger::drainRealtime() noexcept {
    const std::scoped_lock lock(state_->mutex);
    if (!state_->stopped) {
        const auto now = core::monoNow();
        state_->expire(now);
        state_->drain(now, false);
    }
}

void Logger::flush() noexcept {
    const std::scoped_lock lock(state_->mutex);
    if (!state_->stopped) {
        state_->flush(core::monoNow(), false);
    }
}

void Logger::shutdown() noexcept {
    const std::scoped_lock lock(state_->mutex);
    if (!state_->stopped) {
        state_->stopped = true;
        state_->flush(core::monoNow(), true);
        state_->logs.reset();
    }
}

std::uint64_t Logger::droppedAfterShutdown() const noexcept {
    return state_->dropped.load(std::memory_order_relaxed);
}

std::vector<std::string> Logger::recent() const {
    const std::scoped_lock lock(state_->mutex);
    return state_->ring.snapshot();
}

std::size_t Logger::retainedBytes() const noexcept {
    const std::scoped_lock lock(state_->mutex);
    return sizeof(Logger) + sizeof(State) + state_->home.capacity() + 1 +
           state_->repeats.capacity() * sizeof(Repeat) + state_->repeatBytes;
}

std::size_t Logger::ringBytes() const noexcept {
    const std::scoped_lock lock(state_->mutex);
    return state_->ring.bytes();
}

} // namespace jgt::diagnostics
