#include <algorithm>
#include <array>
#include <cerrno>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <map>
#include <thread>
#include <sys/socket.h>
#include <sys/un.h>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <jgt/niri/niri.hpp>
#include <jgt/os/event_loop.hpp>
#include <jgt/os/unique_fd.hpp>

using namespace std::chrono_literals;
using namespace jgt;
using namespace jgt::core;
using namespace jgt::niri;
using namespace jgt::platform;

namespace {

constexpr auto handled = "{\"Ok\":\"Handled\"}\n";
constexpr auto version = "{\"Ok\":{\"Version\":\"26.04\"}}\n";
constexpr auto workspaces = "{\"WorkspacesChanged\":{\"workspaces\":[]}}\n";
constexpr auto windows = "{\"WindowsChanged\":{\"windows\":[]}}\n";
constexpr auto layouts = "{\"KeyboardLayoutsChanged\":{\"keyboard_layouts\":{\"names\":[\"US\",\"RO\"],\"current_idx\":0}}}\n";

class FakeNiri {
public:
    explicit FakeNiri(os::EventLoop& loop) : loop_(loop) {
        char pattern[] = "/tmp/jgt-niri-XXXXXX";
        const auto* name = ::mkdtemp(pattern);
        REQUIRE(name);
        path = std::filesystem::path(name) / "ipc.sock";
    }

    ~FakeNiri() {
        listenerWatch_.cancel();
        ::unlink(path.c_str());
        ::rmdir(path.parent_path().c_str());
    }

    int bindSocket() {
        listener_.reset(::socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC | SOCK_NONBLOCK, 0));
        if (!listener_) {
            return errno;
        }
        sockaddr_un address{};
        address.sun_family = AF_UNIX;
        std::strcpy(address.sun_path, path.c_str());
        if (::bind(listener_.get(), reinterpret_cast<const sockaddr*>(&address), sizeof(address)) < 0 ||
            ::listen(listener_.get(), 16) < 0) {
            return errno;
        }
        auto watch = loop_.watch(listener_.get(), ReadyMask::Read, [this](ReadyMask) {
            const int fd = ::accept4(listener_.get(), nullptr, nullptr, SOCK_CLOEXEC | SOCK_NONBLOCK);
            if (fd < 0) {
                fault = true;
                return;
            }
            auto [it, inserted] = clients_.try_emplace(fd, fd);
            auto clientWatch = loop_.watch(fd, ReadyMask::Read, [this, fd](ReadyMask) { readRequest(fd); });
            if (clientWatch) {
                it->second.watch = std::move(*clientWatch);
            } else {
                fault = true;
                clients_.erase(it);
            }
        });
        if (!watch) {
            return EIO;
        }
        listenerWatch_ = std::move(*watch);
        return 0;
    }

    void closeSocket() {
        listenerWatch_.cancel();
        listener_.reset();
        ::unlink(path.c_str());
        clients_.clear();
        stream = -1;
    }

    void closeStream() {
        clients_.erase(stream);
        stream = -1;
    }

    void send(int fd, std::string_view bytes) {
        const auto written = ::send(fd, bytes.data(), bytes.size(), MSG_NOSIGNAL);
        // A client may legitimately abandon a short-lived request (for example, the adapter
        // cancels an Outputs request from an obsolete generation during resync). That is not a
        // harness fault, but any failure on the event stream still is.
        if (written < 0 && (errno == EPIPE || errno == ECONNRESET) && fd != stream) {
            ++abandonedReplies;
            return;
        }
        if (written < 0 || static_cast<std::size_t>(written) != bytes.size()) {
            fault = true;
        }
    }

    void initial(int fd) {
        send(fd, std::string(handled) + workspaces + windows + layouts);
    }

    std::filesystem::path path;
    int stream = -1;
    int subscriptions = 0;
    bool fault = false;
    int abandonedReplies = 0;
    std::vector<std::string> actions;
    std::move_only_function<void(int)> onStream;
    std::move_only_function<void(int)> onVersion;
    std::move_only_function<void(int)> onOutputs;
    std::move_only_function<void(int)> onAction;

private:
    struct Client {
        explicit Client(int fd) : socket(fd) {}
        os::UniqueFd socket;
        WatchHandle watch;
        std::string wire;
    };

    void readRequest(int fd) {
        std::array<char, 1024> bytes;
        const auto count = ::recv(fd, bytes.data(), bytes.size(), 0);
        if (count < 0 && (errno == EAGAIN || errno == EINTR)) {
            return;
        }
        if (count <= 0) {
            clients_.erase(fd);
            return;
        }
        auto& wire = clients_.at(fd).wire;
        wire.append(bytes.data(), static_cast<std::size_t>(count));
        if (!wire.ends_with('\n')) {
            return;
        }
        if (wire == "\"EventStream\"\n") {
            stream = fd;
            ++subscriptions;
            if (onStream) {
                onStream(fd);
            } else {
                initial(fd);
            }
        } else if (wire == "\"Version\"\n") {
            if (onVersion) {
                onVersion(fd);
            } else {
                send(fd, version);
                clients_.erase(fd);
            }
        } else if (wire == "\"Outputs\"\n") {
            if (onOutputs) {
                onOutputs(fd);
            } else {
                send(fd, "{\"Ok\":{\"Outputs\":{}}}\n");
                clients_.erase(fd);
            }
        } else {
            actions.push_back(wire);
            if (onAction) {
                onAction(fd);
            } else {
                send(fd, actions.size() == 1 ? handled : "{\"Err\":\"private-marker\"}\n");
                clients_.erase(fd);
            }
        }
    }

    os::EventLoop& loop_;
    os::UniqueFd listener_;
    WatchHandle listenerWatch_;
    std::map<int, Client> clients_;
};

struct Fixture {
    std::unique_ptr<os::EventLoop> loop = os::EventLoop::create().value();
    FakeNiri fake{*loop};
    std::vector<ErrorCode> reports;
    std::deque<TimerHandle> timers; // GCC 16 -O3 warns on vector relocation of handles.
    std::unique_ptr<CompositorAdapter> adapter;
    bool timedOut = false;

    NiriOptions options() {
        NiriOptions result;
        result.socketPath = fake.path;
        result.backoffMin = 5ms;
        result.backoffMax = 15ms;
        result.retryWindow = 1s;
        result.requestTimeout = 250ms;
        result.snapshotBarrier = 150ms;
        result.jitter = 0;
        result.report = [this](ErrorCode code) { reports.push_back(code); };
        return result;
    }

    void requireBind() {
        const auto result = fake.bindSocket();
        if (result == EPERM) {
            SKIP("Unix socket binding is prohibited by the runner");
        }
        REQUIRE(result == 0);
    }

    void start(NiriOptions options) {
        auto result = makeNiriAdapter(*loop, std::move(options));
        REQUIRE(result);
        adapter = std::move(*result);
    }

    void after(MonoDuration delay, Task task) {
        timers.push_back(loop->after(delay, std::move(task)).value());
    }

    void run() {
        after(3s, [this] {
            timedOut = true;
            loop->stop();
        });
        REQUIRE(loop->run());
        REQUIRE_FALSE(timedOut);
        CHECK_FALSE(fake.fault);
    }
};

} // namespace

TEST_CASE("niri adapter waits for the full initial burst and reassembles event fragments", "[integration]") {
    Fixture f;
    f.requireBind();
    bool premature = false;
    f.fake.onVersion = [&](int fd) {
        f.fake.send(fd, R"({"Ok":{"Version":"25.11"}})" "\n");
    };
    f.fake.onStream = [&](int fd) {
        f.fake.send(fd, std::string(handled) + workspaces + windows);
        f.after(10ms, [&, fd] {
            premature = f.adapter->state().snapshot().availability == Availability::Available;
            f.fake.send(fd, std::string_view(layouts).substr(0, 15));
        });
        f.after(20ms, [&, fd] { f.fake.send(fd, std::string_view(layouts).substr(15, 20)); });
        f.after(30ms, [&, fd] { f.fake.send(fd, std::string_view(layouts).substr(35)); });
    };
    f.start(f.options());
    int publications = 0;
    const auto subscription = f.adapter->state().subscribe([&](const auto& rev) {
        if (rev.value) {
            ++publications;
            f.loop->stop();
        }
    });
    REQUIRE(subscription);
    f.run();
    CHECK_FALSE(premature);
    CHECK(publications == 1);
    const auto snapshot = f.adapter->state().snapshot().value;
    REQUIRE(snapshot);
    CHECK(snapshot->generation == 1);
    CHECK_FALSE(snapshot->workspacesStale);
    CHECK_FALSE(snapshot->windowsStale);
    CHECK_FALSE(snapshot->keyboardLayoutsStale);
    CHECK(snapshot->overviewStale);
    CHECK(snapshot->castsStale);
    CHECK(f.adapter->status().snapshot().value->link == CompositorLink::Ready);
    CHECK(snapshot->keyboardLayouts == std::vector<std::string>{"US", "RO"});
}

TEST_CASE("niri adapter publishes stale domains when the snapshot barrier expires", "[integration]") {
    Fixture f;
    f.requireBind();
    f.fake.onStream = [&](int fd) { f.fake.send(fd, std::string(handled) + workspaces); };
    auto options = f.options();
    options.snapshotBarrier = 15ms;
    f.start(std::move(options));
    const auto subscription = f.adapter->status().subscribe([&](const auto& rev) {
        if (rev.value->lastError == ErrorCode::NIRI_005) {
            f.loop->stop();
        }
    });
    REQUIRE(subscription);
    f.run();
    const auto snapshot = f.adapter->state().snapshot().value;
    REQUIRE(snapshot);
    CHECK_FALSE(snapshot->workspacesStale);
    CHECK(snapshot->windowsStale);
    CHECK(snapshot->keyboardLayoutsStale);
    CHECK(f.adapter->status().snapshot().value->link == CompositorLink::Degraded);
    CHECK(std::ranges::find(f.reports, ErrorCode::NIRI_005) != f.reports.end());
}

TEST_CASE("niri adapter resyncs and rejects actions from obsolete generations", "[integration]") {
    Fixture f;
    f.requireBind();
    auto options = f.options();
    options.maxEventLine = 160;
    f.start(std::move(options));
    std::vector<std::uint64_t> generations;
    int unavailable = 0;
    std::optional<Error> stale;
    const auto subscription = f.adapter->state().subscribe([&](const auto& rev) {
        if (rev.availability == Availability::Unavailable) {
            ++unavailable;
        } else if (rev.value && (generations.empty() || generations.back() != rev.value->generation)) {
            generations.push_back(rev.value->generation);
            if (generations.size() == 1) {
                f.fake.send(f.fake.stream, std::string(161, 'x'));
            } else if (generations.size() == 2) {
                auto result = f.adapter->execute(FocusWindow{{7, generations.front()}}, {});
                if (!result) {
                    stale = result.error();
                }
                f.fake.closeStream();
            } else {
                f.loop->stop();
            }
        }
    });
    REQUIRE(subscription);
    f.run();
    CHECK(generations == std::vector<std::uint64_t>{1, 2, 3});
    CHECK(unavailable == 2);
    CHECK(f.fake.subscriptions == 3);
    CHECK(f.fake.actions.empty());
    REQUIRE(stale);
    CHECK(stale->code == ErrorCode::NIRI_001);
    CHECK(stale->outcome == ErrorOutcome::NotApplied);
    CHECK(std::ranges::find(f.reports, ErrorCode::NIRI_002) != f.reports.end());
    CHECK(std::ranges::find(f.reports, ErrorCode::NIRI_001) != f.reports.end());
}

TEST_CASE("niri adapter round-trips actions and reports rejected or lost replies", "[integration]") {
    Fixture f;
    f.requireBind();
    f.start(f.options());
    std::vector<Result<void>> replies;
    std::vector<Result<void>> admissions;
    f.fake.onAction = [&](int fd) {
        if (f.fake.actions.size() == 1) {
            f.fake.send(fd, handled);
        } else if (f.fake.actions.size() == 2) {
            f.fake.send(fd, "{\"Err\":\"private-marker\"}\n");
        } else {
            f.fake.closeStream();
        }
    };
    const auto subscription = f.adapter->status().subscribe([&](const auto& rev) {
        if (rev.value->link != CompositorLink::Ready || rev.value->compositorVersion.empty() ||
            !admissions.empty()) {
            return;
        }
        const auto generation = rev.value->generation;
        admissions.push_back(f.adapter->execute(FocusWindow{{7, generation}}, [&, generation](auto first) {
            replies.push_back(first);
            admissions.push_back(f.adapter->execute(CloseWindow{{7, generation}}, [&, generation](auto second) {
                replies.push_back(second);
                admissions.push_back(f.adapter->execute(FocusWorkspace{{8, generation}}, [&](auto third) {
                    replies.push_back(third);
                    f.loop->stop();
                }));
            }));
        }));
    });
    REQUIRE(subscription);
    f.run();
    REQUIRE(admissions.size() == 3);
    for (const auto& admission : admissions) {
        CHECK(admission);
    }
    REQUIRE(replies.size() == 3);
    CHECK(replies[0]);
    REQUIRE_FALSE(replies[1]);
    CHECK(replies[1].error().code == ErrorCode::NIRI_004);
    CHECK(replies[1].error().outcome == ErrorOutcome::NotApplied);
    REQUIRE_FALSE(replies[2]);
    CHECK(replies[2].error().code == ErrorCode::NIRI_001);
    CHECK(replies[2].error().outcome == ErrorOutcome::Unspecified);
    CHECK(f.fake.actions == std::vector<std::string>{
        R"({"Action":{"FocusWindow":{"id":7}}})" "\n",
        R"({"Action":{"CloseWindow":{"id":7}}})" "\n",
        R"({"Action":{"FocusWorkspace":{"reference":{"Id":8}}}})" "\n"});
}

TEST_CASE("niri gates actions on Version and observed domains before opening a request", "[integration]") {
    Fixture f;
    f.requireBind();
    int versionFd = -1;
    std::optional<Result<void>> beforeHandshake, unsupported, invalid, admitted, completion;
    std::vector<CompositorCapabilities> capabilities;
    f.fake.onVersion = [&](int fd) {
        versionFd = fd;
        if (beforeHandshake) {
            f.fake.send(fd, version);
        }
    };
    f.start(f.options());
    const auto statusSubscription = f.adapter->status().subscribe([&](const auto& rev) {
        if (rev.value->link == CompositorLink::Ready && !beforeHandshake) {
            beforeHandshake = f.adapter->execute(FocusOutput{"DP-1"}, {});
            if (versionFd >= 0) {
                f.fake.send(versionFd, version);
            }
        }
    });
    const auto capSubscription = f.adapter->capabilities().subscribe([&](const auto& rev) {
        if (!rev.value) {
            return;
        }
        capabilities.push_back(*rev.value);
        if (capabilities.size() == 1) {
            unsupported = f.adapter->execute(ToggleOverview{}, {});
            invalid = f.adapter->execute(FocusOutput{""}, {});
            f.fake.send(f.fake.stream, R"({"OverviewOpenedOrClosed":{"is_open":false}})" "\n");
        } else {
            admitted = f.adapter->execute(ToggleOverview{}, [&](auto result) {
                completion = std::move(result);
                f.loop->stop();
            });
        }
    });
    REQUIRE(statusSubscription);
    REQUIRE(capSubscription);
    f.run();
    for (const auto* result : {&beforeHandshake, &unsupported, &invalid}) {
        REQUIRE(*result);
        REQUIRE_FALSE(**result);
        CHECK((**result).error().outcome == ErrorOutcome::NotApplied);
    }
    CHECK(beforeHandshake->error().code == ErrorCode::NIRI_006);
    CHECK(unsupported->error().code == ErrorCode::NIRI_006);
    CHECK(invalid->error().code == ErrorCode::NIRI_007);
    REQUIRE(capabilities.size() == 2);
    CHECK_FALSE(capabilities[0].overview);
    CHECK_FALSE(capabilities[0].casts);
    CHECK(capabilities[0].keyboardLayoutSwitching);
    CHECK(capabilities[0].supports(CompositorActionKind::FocusOutput));
    CHECK_FALSE(capabilities[0].supports(CompositorActionKind::ToggleOverview));
    CHECK(capabilities[1].overview);
    CHECK(capabilities[1].supports(CompositorActionKind::ToggleOverview));
    REQUIRE(admitted);
    CHECK(*admitted);
    REQUIRE(completion);
    CHECK(*completion);
    CHECK(f.fake.actions == std::vector<std::string>{R"({"Action":{"ToggleOverview":{}}})" "\n"});
}

TEST_CASE("niri clears casts on loss and keeps them stale until the next generation receives them", "[integration]") {
    const auto malformed = GENERATE(false, true);
    Fixture f;
    f.requireBind();
    f.fake.onStream = [&](int fd) {
        f.fake.initial(fd);
        if (f.fake.subscriptions == 1) {
            // One event per line: the stream is newline-delimited JSON.
            f.fake.send(fd, R"({"CastsChanged":{"casts":[{"stream_id":1,"session_id":2,)"
                            R"("kind":"PipeWire","target":{"Nothing":{}},)"
                            R"("is_dynamic_target":false,"is_active":true}]}})" "\n");
        }
    };
    f.start(f.options());
    bool sawCast = false, sawLoss = false, sawCastInvalidation = false;
    const auto subscription = f.adapter->state().subscribe([&](const auto& rev) {
        if (!rev.value) {
            sawLoss |= sawCast && rev.availability == Availability::Unavailable;
        } else if (rev.value->generation > 1) {
            f.loop->stop();
        } else if (!sawCast && !rev.value->casts.empty() && !rev.value->castsStale) {
            sawCast = true;
            if (malformed) {
                f.fake.send(f.fake.stream, R"({"CastStopped":{"stream_id":"invalid"}})" "\n");
            } else {
                f.fake.closeStream();
            }
        } else if (sawCast && rev.value->castsStale) {
            sawCastInvalidation = rev.value->casts.empty() && !rev.value->workspacesStale &&
                !rev.value->windowsStale && !rev.value->keyboardLayoutsStale;
        }
    });
    REQUIRE(subscription);
    f.run();
    CHECK(sawCast);
    CHECK(sawLoss);
    CHECK(sawCastInvalidation == malformed);
    const auto snapshot = f.adapter->state().snapshot().value;
    REQUIRE(snapshot);
    CHECK(snapshot->generation == 2);
    CHECK(snapshot->casts.empty());
    CHECK(snapshot->castsStale);
    CHECK(snapshot->overviewStale);
    const auto expected = malformed ? ErrorCode::NIRI_002 : ErrorCode::NIRI_001;
    CHECK(std::ranges::contains(f.reports, expected));
}

TEST_CASE("niri adapter re-arms a suspended retry schedule", "[integration]") {
    const bool manual = GENERATE(true, false);
    Fixture f;
    f.requireBind();
    f.fake.closeSocket();
    auto options = f.options();
    options.retryWindow = 30ms;
    options.degradedAfter = 2;
    f.start(std::move(options));
    bool suspended = false;
    bool stoppedRetrying = false;
    bool manualAttempt = false;
    int bindError = 0;
    const auto subscription = f.adapter->status().subscribe([&](const auto& rev) {
        if (rev.value->retriesSuspended && !suspended) {
            suspended = true;
            const auto failures = rev.value->consecutiveFailures;
            f.after(30ms, [&, failures] {
                stoppedRetrying = f.adapter->status().snapshot().value->consecutiveFailures == failures;
                if (manual) {
                    f.adapter->reconnectNow();
                } else {
                    bindError = f.fake.bindSocket();
                }
            });
        }
        if (manual && stoppedRetrying && !rev.value->retriesSuspended &&
            rev.value->consecutiveFailures == 1) {
            manualAttempt = true;
            f.loop->stop();
        } else if (rev.value->link == CompositorLink::Ready) {
            f.loop->stop();
        }
    });
    REQUIRE(subscription);
    f.run();
    CHECK(suspended);
    CHECK(stoppedRetrying);
    CHECK(bindError == 0);
    CHECK(manualAttempt == manual);
    CHECK(f.fake.subscriptions == (manual ? 0 : 1));
    CHECK_FALSE(f.adapter->status().snapshot().value->retriesSuspended);
}

TEST_CASE("niri adapter makes only one slow retry after exhaustion", "[integration]") {
    Fixture f;
    auto options = f.options();
    options.retryWindow = 30ms;
    options.slowRetryDelay = 80ms;
    std::optional<MonoTime> exhaustedAt;
    unsigned slowFailures = 0;
    unsigned exhaustions = 0;
    options.recovery = [&](ErrorCode code, unsigned, core::RecoveryOutcome result) {
        if (code == ErrorCode::RECOVERY_001) {
            ++exhaustions;
            CHECK(result == core::RecoveryOutcome::Deferred);
            exhaustedAt = core::monoNow();
        } else if (exhaustedAt && result == core::RecoveryOutcome::Failed) {
            ++slowFailures;
            CHECK(core::monoNow() - *exhaustedAt >= 80ms);
        }
    };
    f.start(std::move(options));
    f.after(250ms, [&] { f.loop->stop(); });
    f.run();
    CHECK(exhaustions == 1);
    CHECK(slowFailures == 1);
    const auto report = f.adapter->status().snapshot().value;
    REQUIRE(report);
    CHECK(report->retriesSuspended);
    CHECK(report->recovery == core::RecoveryOutcome::Failed);
    CHECK(f.adapter->state().snapshot().availability == Availability::Unavailable);
}

TEST_CASE("niri adapter recovers when the socket directory is replaced after retries stop", "[integration]") {
    Fixture f;
    f.requireBind();
    f.fake.closeSocket();
    auto options = f.options();
    options.retryWindow = 30ms;
    f.start(std::move(options));
    bool replaced = false;
    int bindError = 0;
    const auto subscription = f.adapter->status().subscribe([&](const auto& rev) {
        if (rev.value->retriesSuspended && !replaced) {
            replaced = true;
            f.after(10ms, [&] {
                namespace fs = std::filesystem;
                const auto directory = f.fake.path.parent_path();
                auto moved = directory;
                moved += "-moved";
                fs::rename(directory, moved);
                REQUIRE(fs::remove(moved));
                REQUIRE(fs::create_directory(directory));
                bindError = f.fake.bindSocket();
            });
        } else if (rev.value->link == CompositorLink::Ready) {
            f.loop->stop();
        }
    });
    REQUIRE(subscription);
    f.run();
    CHECK(replaced);
    CHECK(bindError == 0);
    CHECK(f.fake.subscriptions == 1);
}

TEST_CASE("niri adapter rejects a subscription reply dispatched after its deadline", "[integration]") {
    Fixture f;
    f.requireBind();
    bool replyQueued = false;
    bool delayed = false;
    bool expired = false;
    auto options = f.options();
    f.fake.onStream = [&](int fd) {
        f.fake.initial(fd);
        replyQueued = true;
    };
    const auto timeout = options.requestTimeout;
    f.start(std::move(options));
    const auto subscription = f.adapter->status().subscribe([&](const auto& rev) {
        if (rev.value->lastError == ErrorCode::NIRI_001 ||
            rev.value->link == CompositorLink::Ready) {
            expired = rev.value->lastError == ErrorCode::NIRI_001;
            f.loop->stop();
        }
    });
    REQUIRE(subscription);
    auto unused = f.loop->reserveControl([] {});
    REQUIRE(unused);
    f.after(3s, [&] { f.loop->stop(); });
    REQUIRE(f.loop->run({
        unused->watch, []() -> Result<void> { return {}; },
        [&](ReadyMask) -> Result<void> {
            if (replyQueued && !delayed) {
                delayed = true;
                // The socket is already ready in this epoll batch. Its timer
                // becomes ready before the loop dispatches the batch.
                std::this_thread::sleep_for(timeout);
            }
            return {};
        }
    }));
    CHECK(delayed);
    CHECK(expired);
    CHECK(f.adapter->state().snapshot().availability == Availability::Unavailable);
}

TEST_CASE("niri adapter refreshes outputs and discards replies from old topology", "[integration]") {
    Fixture f;
    f.requireBind();
    int outputRequests = 0;
    f.fake.onOutputs = [&](int fd) {
        ++outputRequests;
        if (outputRequests == 1) {
            f.adapter->outputsChanged();
            f.fake.send(fd, R"({"Ok":{"Outputs":{"old":{"name":"old","make":"A","model":"B","modes":[],"current_mode":null,"logical":null}}}})" "\n");
        } else {
            f.fake.send(fd, R"({"Ok":{"Outputs":{"new":{"name":"new","make":"A","model":"B","modes":[],"current_mode":null,"logical":null}}}})" "\n");
        }
    };
    f.start(f.options());
    bool sawOld = false;
    bool sawNew = false;
    bool sawVersion = false;
    const auto stateSubscription = f.adapter->state().subscribe([&](const auto& rev) {
        if (rev.value && !rev.value->outputs.empty()) {
            sawOld |= rev.value->outputs.front().name == "old";
            sawNew |= rev.value->outputs.front().name == "new";
            if (sawNew && sawVersion) {
                f.loop->stop();
            }
        }
    });
    const auto statusSubscription = f.adapter->status().subscribe([&](const auto& rev) {
        sawVersion |= rev.value->compositorVersion == "26.04";
        if (sawNew && sawVersion) {
            f.loop->stop();
        }
    });
    REQUIRE(stateSubscription);
    REQUIRE(statusSubscription);
    f.run();
    CHECK(outputRequests == 2);
    CHECK_FALSE(sawOld);
    CHECK(sawNew);
    CHECK(sawVersion);
}

TEST_CASE("niri adapter retries failed Outputs and refreshes a mode and scale for the same output", "[integration]") {
    Fixture f;
    f.requireBind();
    int outputRequests = 0;
    f.fake.onOutputs = [&](int fd) {
        ++outputRequests;
        if (outputRequests == 1) {
            f.fake.send(fd, "{\"Err\":\"metadata unavailable\"}\n");
        } else if (outputRequests == 2) {
            f.fake.send(fd, R"({"Ok":{"Outputs":{"HDMI-A-1":{"name":"HDMI-A-1","make":"A","model":"B","modes":[{"width":1280,"height":720,"refresh_rate":60000,"is_preferred":true}],"current_mode":0,"logical":{"x":0,"y":0,"width":1280,"height":720,"scale":1.0}}}}})" "\n");
        } else {
            f.fake.send(fd, R"({"Ok":{"Outputs":{"HDMI-A-1":{"name":"HDMI-A-1","make":"A","model":"B","modes":[{"width":1920,"height":1080,"refresh_rate":60000,"is_preferred":true}],"current_mode":0,"logical":{"x":0,"y":0,"width":1280,"height":720,"scale":1.5}}}}})" "\n");
        }
    };
    f.start(f.options());
    bool sawInitial = false;
    bool sawUpdate = false;
    const auto subscription = f.adapter->state().subscribe([&](const auto& rev) {
        if (!rev.value || rev.value->outputs.empty()) {
            return;
        }
        const auto& output = rev.value->outputs.front();
        CHECK(output.name == "HDMI-A-1");
        if (!std::exchange(sawInitial, true)) {
            CHECK(output.pixelWidth == 1280);
            CHECK(output.scale == 1.0);
            f.adapter->outputsChanged();
        } else if (output.pixelWidth == 1920 && output.scale == 1.5) {
            sawUpdate = true;
            f.loop->stop();
        }
    });
    REQUIRE(subscription);
    f.run();
    CHECK(sawInitial);
    CHECK(sawUpdate);
    CHECK(outputRequests == 3);
    CHECK(f.fake.subscriptions == 2);
}

TEST_CASE("A persistent niri Outputs failure exhausts the reconnect window", "[integration]") {
    Fixture f;
    f.requireBind();
    auto options = f.options();
    options.retryWindow = 75ms;
    int outputRequests = 0;
    f.fake.onOutputs = [&](int fd) {
        ++outputRequests;
        f.fake.send(fd, "{\"Err\":\"metadata unavailable\"}\n");
    };
    f.start(std::move(options));
    bool suspended = false;
    const auto subscription = f.adapter->status().subscribe([&](const auto& rev) {
        if (rev.value->retriesSuspended) {
            suspended = true;
            f.loop->stop();
        }
    });
    REQUIRE(subscription);
    f.run();
    CHECK(suspended);
    CHECK(outputRequests > 1);
    CHECK(outputRequests <= 8);
}
