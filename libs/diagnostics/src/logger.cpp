#include <jgt/diagnostics/logger.hpp>

#include <algorithm>
#include <array>
#include <cstdio>
#include <cstring>
#include <format>
#include <limits>
#include <mutex>

#include <jgt/core/time.hpp>

#ifdef JGT_HAVE_JOURNALD
#include <systemd/sd-journal.h>
#endif

namespace jgt::diagnostics {
namespace {

constexpr auto moduleCount = static_cast<std::size_t>(ModuleId::Count);
constexpr std::array<std::string_view, moduleCount> moduleNames{
    "core", "diagnostics", "platform", "wayland", "graphics", "engine",
    "config", "theme", "ipc", "niri", "desktop", "control", "services", "extensions"};
constexpr std::array<std::string_view, 6> levelNames{"TRACE", "DEBUG", "INFO", "WARN", "ERROR", "FATAL"};
constexpr std::array<std::string_view, 9> operationNames{
    "initialize", "start", "run", "stop", "read", "write", "dispatch", "render", "recover"};
constexpr std::array<std::string_view, 4> recoveryNames{"not-attempted", "succeeded", "failed", "deferred"};

std::string_view checkedAppId(std::optional<std::string_view> input) noexcept {
    constexpr std::string_view allowed =
        "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789._-";
    if (!input || input->size() > 255 || input->find_first_not_of(allowed) != input->npos) {
        return {};
    }
    return *input;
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

} // namespace

struct Logger::State {
    explicit State(LoggerOptions value) : options(value) {
        verbosity.fill(options.minimumLevel);
        options.burst = std::max(options.burst, 1U);
        const auto interval = std::clamp(options.refillInterval, std::chrono::milliseconds{1},
                                         std::chrono::milliseconds{86400000});
        refill = std::chrono::duration_cast<core::MonoDuration>(interval);
    }

    LoggerOptions options;
    core::MonoDuration refill;
    mutable std::mutex mutex;
    Ring ring;
    std::array<Level, moduleCount> verbosity;
    std::array<std::array<Bucket, errorCatalogue.size() + 1>, moduleCount> buckets{};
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
        if ((match == 0 || delimiter(text[match - 1])) &&
            (end == text.size() || text[end] == '/' || delimiter(text[end]))) {
            output.append(text.substr(copied, match - copied));
            output += '~';
            copied = end;
        }
    }
    output.append(text.substr(copied));
    return output;
}

Logger::Logger(LoggerOptions options) : state_(std::make_unique<State>(options)) {}
Logger::~Logger() = default;

void Logger::setVerbosity(ModuleId module, Level minimum) noexcept {
    const auto index = static_cast<std::size_t>(module);
    if (index < moduleCount) {
        const std::scoped_lock lock(state_->mutex);
        state_->verbosity[index] = minimum;
    }
}

void Logger::write(const LogRecord& record) noexcept {
    try {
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
        const auto now = core::monoNow();
        const std::scoped_lock lock(state_->mutex);
        if (record.level < state_->verbosity[module]) {
            return;
        }

        auto& bucket = state_->buckets[module][code ? static_cast<std::size_t>(code->code) : errorCatalogue.size()];
        if (!bucket.consume(now, state_->options.burst, state_->refill)) {
            return;
        }
        const auto mono = std::chrono::duration_cast<std::chrono::microseconds>(now.time_since_epoch());
        const auto wall = std::chrono::duration_cast<std::chrono::microseconds>(
            std::chrono::system_clock::now().time_since_epoch());
        const auto id = code ? code->id : std::string_view{"-"};
        const auto op = operationNames[operation];
        auto text = std::format(
            R"({{"ts_mono":{},"ts_wall":{},"level":"{}","module":"{}","code":"{}","op":"{}","msg":)",
            mono.count(), wall.count(), levelNames[level], moduleNames[module], id, op);
        appendQuoted(text, code ? code->title : op);
        text += ",\"fields\":{";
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
            appendQuoted(text, app);
            text += ',';
        }
        if (const auto& graphics = record.fields.graphics; graphics && record.module == ModuleId::Graphics) {
            const auto appendGraphics = [&](std::string_view name, std::string_view value) {
                std::format_to(std::back_inserter(text), "\"{}\":", name);
                appendQuoted(text, value.substr(0, 256));
                text += ',';
            };
            appendGraphics("egl_vendor", graphics->eglVendor);
            appendGraphics("egl_version", graphics->eglVersion);
            appendGraphics("gl_vendor", graphics->glVendor);
            appendGraphics("gl_renderer", graphics->glRenderer);
            appendGraphics("gl_version", graphics->glVersion);
            text += graphics->software ? "\"software\":true," : "\"software\":false,";
        }
        if (bucket.suppressed != 0) {
            appendNumber("suppressed", std::optional{bucket.suppressed});
        }
        if (text.back() == ',') {
            text.pop_back();
        }
        std::format_to(std::back_inserter(text), R"(}},"recovery":{{"attempt":{},"result":"{}"}}}})",
                       record.recoveryAttempt, recoveryNames[recovery]);
        state_->ring.append(text);
        bucket.suppressed = 0;

        if (state_->options.stderrSink) {
            std::fprintf(stderr, "%s\n", text.c_str());
        }
#ifdef JGT_HAVE_JOURNALD
        if (state_->options.journalSink) {
            constexpr std::array priorities{7, 7, 6, 4, 3, 2};
            sd_journal_send("MESSAGE=%s", text.c_str(), "JGT_MODULE=%s", moduleNames[module].data(),
                            "JGT_CODE=%s", id.data(), "JGT_OP=%s", op.data(),
                            "PRIORITY=%d", priorities[level], nullptr);
        }
#endif
    } catch (...) {
        // Logging is best-effort if an ordinary thread is out of memory.
    }
}

std::vector<std::string> Logger::recent() const {
    const std::scoped_lock lock(state_->mutex);
    return state_->ring.snapshot();
}

std::size_t Logger::ringBytes() const noexcept {
    const std::scoped_lock lock(state_->mutex);
    return state_->ring.bytes();
}

} // namespace jgt::diagnostics
