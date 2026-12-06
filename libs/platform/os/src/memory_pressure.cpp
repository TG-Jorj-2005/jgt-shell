#include <jgt/os/memory_pressure.hpp>

#include <array>
#include <charconv>
#include <cmath>
#include <limits>

#include <cerrno>
#include <fcntl.h>

#include <jgt/os/unique_fd.hpp>

namespace jgt::os {
namespace {

using namespace std::chrono_literals;
constexpr char psiPath[] = "/proc/pressure/memory";
constexpr char memInfoPath[] = "/proc/meminfo";

std::string_view takeLine(std::string_view& contents) noexcept {
    const auto end = contents.find('\n');
    const auto line = contents.substr(0, end);
    contents.remove_prefix(end == std::string_view::npos ? contents.size() : end + 1);
    return line;
}

std::string_view takeWord(std::string_view& line) noexcept {
    const auto start = line.find_first_not_of(" \t\r");
    if (start == std::string_view::npos) {
        line = {};
        return {};
    }
    line.remove_prefix(start);
    const auto end = line.find_first_of(" \t\r");
    const auto word = line.substr(0, end);
    line.remove_prefix(word.size());
    return word;
}

std::optional<std::uint64_t> parseKiB(std::string_view line) noexcept {
    constexpr std::uint64_t bytesPerKiB = 1024;
    const auto value = takeWord(line);
    if (value.empty() || takeWord(line) != "kB" || !takeWord(line).empty()) {
        return {};
    }
    std::uint64_t kib = 0;
    const auto end = value.data() + value.size();
    const auto [parsed, error] = std::from_chars(value.data(), end, kib);
    if (error != std::errc{} || parsed != end ||
        kib > std::numeric_limits<std::uint64_t>::max() / bytesPerKiB) {
        return {};
    }
    return kib * bytesPerKiB;
}

template <class T>
Result<T> readProc(const char* path, Result<T> (*parse)(std::string_view) noexcept) noexcept {
    const UniqueFd fd(::open(path, O_RDONLY | O_CLOEXEC | O_NONBLOCK));
    if (!fd) {
        return fail(ErrorCode::CORE_003, "Could not open kernel memory statistics", errno);
    }
    std::array<char, 8192> buffer;
    std::size_t used = 0;
    while (used < buffer.size()) {
        const auto count = ::read(fd.get(), buffer.data() + used, buffer.size() - used);
        if (count < 0 && errno == EINTR) {
            continue;
        }
        if (count < 0) {
            return fail(ErrorCode::CORE_003, "Could not read kernel memory statistics", errno);
        }
        if (count == 0) {
            return parse(std::string_view(buffer.data(), used));
        }
        used += static_cast<std::size_t>(count);
    }
    return fail(ErrorCode::CORE_003, "Kernel memory statistics exceed read limit");
}

bool triggerUnavailable(const Error& error) noexcept {
    switch (error.systemError.value_or(0)) {
    case EACCES:
    case EPERM:
    case ENOENT:
    case EINVAL:
    case ENOSYS:
    case EOPNOTSUPP:
        return true;
    default:
        return false;
    }
}

class ProcPressureSource final : public MemoryPressureSource {
public:
    explicit ProcPressureSource(core::EventLoop& loop) : loop_(loop) {}

    Result<core::Subscription> watchPsi(Watch callback) override {
        struct Registration {
            UniqueFd fd;
            core::WatchHandle watch;
        };
        Registration registration{UniqueFd(::open(psiPath, O_RDWR | O_CLOEXEC | O_NONBLOCK)), {}};
        if (!registration.fd) {
            return fail(ErrorCode::CORE_003, "Could not open PSI trigger", errno);
        }
        static_assert(PsiTriggerFilter::thresholdMicros == 150'000);
        constexpr char trigger[] = "some 150000 2000000\n";
        ssize_t written;
        do {
            written = ::write(registration.fd.get(), trigger, sizeof(trigger) - 1);
        } while (written < 0 && errno == EINTR);
        if (written != sizeof(trigger) - 1) {
            return fail(ErrorCode::CORE_003, "Could not arm PSI trigger", written < 0 ? errno : EIO);
        }

        using core::ReadyMask;
        PsiTriggerFilter filter;
        filter.baseline(someTotal());
        auto watch = loop_.watch(registration.fd.get(), ReadyMask::Priority,
            [notify = std::move(callback), filter](ReadyMask ready) mutable {
                if (core::hasReady(ready, ReadyMask::Error | ReadyMask::Hangup)) {
                    notify(PsiEvent::Unavailable);
                } else if (core::hasReady(ready, ReadyMask::Priority)) {
                    switch (filter.onWakeup(someTotal())) {
                    case PsiTriggerFilter::Verdict::Confirmed: notify(PsiEvent::Triggered); break;
                    case PsiTriggerFilter::Verdict::Ignored: break;
                    case PsiTriggerFilter::Verdict::Unreliable: notify(PsiEvent::Unavailable); break;
                    }
                }
            });
        if (!watch) {
            return std::unexpected(watch.error());
        }
        registration.watch = std::move(*watch);
        return core::Subscription([registration = std::move(registration)]() mutable noexcept {
            registration.watch.cancel();
            registration.fd.reset();
        });
    }

    Result<double> readPsiAvg10() noexcept override { return readProc(psiPath, parsePsiSomeAvg10); }

    static std::optional<std::uint64_t> someTotal() noexcept {
        const auto total = readProc(psiPath, parsePsiSomeTotal);
        return total ? std::optional(*total) : std::nullopt;
    }
    Result<MemoryInfo> readMemInfo() noexcept override { return readMemoryInfo(); }

private:
    core::EventLoop& loop_;
};

} // namespace

Result<double> parsePsiSomeAvg10(std::string_view contents) noexcept {
    constexpr std::string_view prefix = "avg10=";
    while (!contents.empty()) {
        auto line = takeLine(contents);
        if (takeWord(line) != "some") {
            continue;
        }
        for (auto field = takeWord(line); !field.empty(); field = takeWord(line)) {
            if (!field.starts_with(prefix) || field.size() == prefix.size()) {
                continue;
            }
            field.remove_prefix(prefix.size());
            double value = 0;
            const auto end = field.data() + field.size();
            const auto [parsed, error] = std::from_chars(field.data(), end, value, std::chars_format::fixed);
            if (error == std::errc{} && parsed == end && std::isfinite(value) && value >= 0 && value <= 100) {
                return value;
            }
            break;
        }
        break;
    }
    return fail(ErrorCode::CORE_003, "Missing or invalid PSI some avg10");
}

Result<std::uint64_t> parsePsiSomeTotal(std::string_view contents) noexcept {
    constexpr std::string_view prefix = "total=";
    while (!contents.empty()) {
        auto line = takeLine(contents);
        if (takeWord(line) != "some") {
            continue;
        }
        for (auto field = takeWord(line); !field.empty(); field = takeWord(line)) {
            if (!field.starts_with(prefix) || field.size() == prefix.size()) {
                continue;
            }
            field.remove_prefix(prefix.size());
            std::uint64_t value = 0;
            const auto end = field.data() + field.size();
            const auto [parsed, error] = std::from_chars(field.data(), end, value);
            if (error == std::errc{} && parsed == end) {
                return value;
            }
            break;
        }
        break;
    }
    return fail(ErrorCode::CORE_003, "Missing or invalid PSI some total");
}

Result<MemoryInfo> parseMemoryInfo(std::string_view contents) noexcept {
    MemoryInfo info{};
    while (!contents.empty()) {
        auto line = takeLine(contents);
        const auto key = takeWord(line);
        if (key == "MemTotal:") {
            const auto total = parseKiB(line);
            if (info.totalBytes || !total || *total == 0) {
                return fail(ErrorCode::CORE_003, "Invalid MemTotal");
            }
            info.totalBytes = *total;
        } else if (key == "MemAvailable:") {
            const auto available = parseKiB(line);
            if (info.availableBytes || !available) {
                return fail(ErrorCode::CORE_003, "Invalid MemAvailable");
            }
            info.availableBytes = *available;
        }
    }
    if (!info.totalBytes || (info.availableBytes && *info.availableBytes > info.totalBytes)) {
        return fail(ErrorCode::CORE_003, "Missing or inconsistent memory statistics");
    }
    return info;
}

Result<MemoryInfo> readMemoryInfo() noexcept {
    return readProc(memInfoPath, parseMemoryInfo);
}

struct MemoryPressureMonitor::State : std::enable_shared_from_this<State> {
    State(core::EventLoop& eventLoop, core::ResourcePolicy& resourcePolicy,
          std::unique_ptr<MemoryPressureSource> input, core::MonotonicNow clock)
        : loop(eventLoop), policy(resourcePolicy), source(std::move(input)),
          now(clock ? std::move(clock) : core::MonotonicNow(core::monoNow)) {}

    Result<void> begin() {
        auto watch = source->watchPsi([owner = weak_from_this()](PsiEvent event) {
            if (auto state = owner.lock(); state && !state->stopped) {
                state->onPsiEvent(event);
            }
        });
        if (watch && *watch) {
            trigger = std::move(*watch);
            if (policy.effective().pressure == core::MemoryPressure::Reduce) {
                return schedule(1s);
            }
            return {};
        }
        if (!watch && !triggerUnavailable(watch.error())) {
            return std::unexpected(watch.error());
        }
        return useFallback();
    }

    void remember(Result<void> result) noexcept {
        if (!result) {
            lastError = result.error();
        }
    }

    Result<void> schedule(core::MonoDuration delay) {
        if (stopped || timer) {
            return {};
        }
        try {
            auto next = loop.at(core::deadlineAfter(delay, now()), [owner = weak_from_this()] {
                if (auto state = owner.lock(); state && !state->stopped) {
                    state->timer.cancel();
                    state->sample();
                }
            });
            if (!next) {
                return std::unexpected(next.error());
            }
            timer = std::move(*next);
            return {};
        } catch (const std::bad_alloc&) {
            return fail(ErrorCode::CORE_003, "Could not schedule memory sampling");
        }
    }

    Result<void> useFallback() {
        trigger.cancel();
        timer.cancel();
        policy.resetPsiRecovery();
        fallback = true;
        if (auto scheduled = schedule(10s); !scheduled) {
            return scheduled;
        }
        sampleAvailable();
        return {};
    }

    void onPsiEvent(PsiEvent event) {
        if (fallback) {
            return;
        }
        if (event == PsiEvent::Unavailable) {
            remember(useFallback());
            return;
        }
        remember(policy.psiTriggered());
        remember(schedule(1s));
    }

    void sampleAvailable() {
        auto info = source->readMemInfo();
        if (!info) {
            lastError = info.error();
        } else if (info->availableBytes) {
            remember(policy.sampleMemAvailable(*info->availableBytes, info->totalBytes));
        } else {
            lastError = Error{ErrorCode::CORE_003, "MemAvailable is not reported"};
        }
    }

    void sample() {
        if (fallback) {
            sampleAvailable();
            remember(schedule(10s));
            return;
        }
        if (policy.effective().pressure != core::MemoryPressure::Reduce) {
            return;
        }
        const auto avg10 = source->readPsiAvg10();
        if (!avg10) {
            lastError = avg10.error();
            remember(useFallback());
            return;
        }
        remember(policy.samplePsi(*avg10, now()));
        if (policy.effective().pressure == core::MemoryPressure::Reduce) {
            remember(schedule(1s));
        }
    }

    core::EventLoop& loop;
    core::ResourcePolicy& policy;
    std::unique_ptr<MemoryPressureSource> source;
    core::MonotonicNow now;
    core::Subscription trigger;
    core::TimerHandle timer;
    std::optional<Error> lastError;
    bool fallback = false;
    bool stopped = false;
};

MemoryPressureMonitor::~MemoryPressureMonitor() {
    state_->stopped = true;
    state_->timer.cancel();
    state_->trigger.cancel();
    state_->policy.resetPsiRecovery();
}

Result<std::unique_ptr<MemoryPressureMonitor>> MemoryPressureMonitor::start(
    core::EventLoop& loop, core::ResourcePolicy& policy) {
    try {
        return start(loop, policy, std::make_unique<ProcPressureSource>(loop));
    } catch (const std::bad_alloc&) {
        return fail(ErrorCode::CORE_003, "Could not allocate PSI source");
    }
}

Result<std::unique_ptr<MemoryPressureMonitor>> MemoryPressureMonitor::start(
    core::EventLoop& loop, core::ResourcePolicy& policy,
    std::unique_ptr<MemoryPressureSource> source, core::MonotonicNow now) {
    if (!source) {
        return fail(ErrorCode::CORE_003, "Missing memory pressure source");
    }
    try {
        auto state = std::make_shared<State>(loop, policy, std::move(source), std::move(now));
        auto monitor = std::unique_ptr<MemoryPressureMonitor>(new MemoryPressureMonitor(state));
        if (auto started = state->begin(); !started) {
            return std::unexpected(started.error());
        }
        return monitor;
    } catch (const std::bad_alloc&) {
        return fail(ErrorCode::CORE_003, "Could not allocate memory pressure monitor");
    } catch (...) {
        return fail(ErrorCode::CORE_001, "Memory pressure source threw");
    }
}

std::optional<Error> MemoryPressureMonitor::lastError() const noexcept {
    return state_->lastError;
}

} // namespace jgt::os
