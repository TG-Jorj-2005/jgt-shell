#include <algorithm>
#include <array>
#include <cstdlib>
#include <iostream>
#include <systemd/sd-bus.h>

#include <jgt/os/event_loop.hpp>
#include <jgt/services/dbus.hpp>
#include <jgt/services/tray.hpp>

namespace {

using namespace std::chrono_literals;
using namespace jgt;
using namespace jgt::services;

const dbus::Endpoint control{"org.jgt.Test.Tray", "/org/jgt/Test/Tray", "org.jgt.Test.Tray"};

class Scenario {
public:
    Scenario(os::EventLoop& eventLoop, const char* address)
        : loop(eventLoop), bus(loop, {dbus::BusKind::Session, {}}),
          systemBus(loop, {dbus::BusKind::System, {}}), explicitBus(loop, {dbus::BusKind::Session, address}),
          tray(loop, {.allowEmbeddedWatcher = true, .address = {}}) {}

    int run() {
        if (!tray.initialize() || !tray.activate() || !bus.start() || !systemBus.start() || !explicitBus.start()) return 1;
        add("attach to incumbent and read initial list", [this] {
            auto first = entry("first");
            return first && first->item->pixmaps.size() == 1 &&
                first->item->pixmaps.front().rgba == std::vector<std::uint8_t>{1, 2, 3, 255} &&
                first->item->iconName == "mock-icon" && first->item->attentionIconName == "mock-attention" &&
                first->item->iconThemePath == "/mock/theme" && first->item->tooltip &&
                first->item->tooltip->title == "PRIVATE_TRAY_TOOLTIP" &&
                available(false) && bus.status().snapshot().value && bus.status().snapshot().value->ready;
        }, [this] { checkNoFds(bus); });
        add("reject FD-bearing call on an explicit-address connection", [this] { return ready(explicitBus); },
            [this] { checkNoFds(explicitBus); });
        add("reject FD-bearing call on the default system connection", [this] { return ready(systemBus); },
            [this] { checkNoFds(systemBus); });
        add("cap incumbent registrations by the resolved owner", [this] {
            const auto snapshot = tray.state().snapshot().value;
            const auto health = tray.health().snapshot().value;
            return snapshot && health && health->reason == ErrorCode::SNI_002 &&
                std::ranges::count_if(snapshot->entries, [](const auto& value) {
                    return value.item && value.item->id == "crowded";
                }) == 8;
        }, [this] { stage("close-crowded-owner"); });
        add("register second mock item", [this] { stage("register"); });
        add("accept a registration signal", [this] { return entry("second").has_value(); },
            [this] { stage("title"); });
        add("coalesce title change", [this] {
            const auto first = entry("first");
            return first && first->item->title == "PRIVATE_TRAY_UPDATE";
        }, [this] {
            itemToken = entry("first")->item->token;
            const auto expired = tray.invoke(itemToken, TrayGesture::Activate, 12, -9, core::monoNow(), reply());
            if (expired || expired.error().code != ErrorCode::DBUS_004) {
                failTest("expired action was accepted");
                return;
            }
            submit(tray.invoke(itemToken, TrayGesture::Activate, 12, -9, deadline(), reply()));
        });
        add("secondary activate", [this] {
            submit(tray.invoke(itemToken, TrayGesture::SecondaryActivate, 12, -9, deadline(), reply()));
        });
        add("context menu", [this] {
            submit(tray.invoke(itemToken, TrayGesture::ContextMenu, 12, -9, deadline(), reply()));
        });
        add("scroll", [this] {
            submit(tray.scroll(itemToken, -120, TrayScroll::Vertical, deadline(), reply()));
        });
        add("read menu layout", [this] { submit(tray.loadMenu(itemToken, deadline(), reply())); });
        add("click menu leaf", [this] {
            auto first = entry("first");
            if (!first || !first->menu || first->menu->revision != 12 ||
                first->menu->root.children.size() != 2 || !first->menu->root.children[1].separator ||
                first->menu->root.children[0].children.size() != 1 ||
                first->menu->root.children[0].children[0].toggleState != 1) {
                failTest("menu layout fields");
                return;
            }
            menuToken = first->menu->token;
            submit(tray.click(itemToken, menuToken, 7, 15, deadline(), reply()));
        });
        add("verify the mock recorded gestures and menu click", [this] {
            controlCall("CheckActions", {}, [this](auto result) {
                if (!result) failTest("action sequence or refresh count");
            });
        });
        add("send unregistered signal", [this] { stage("unregister"); });
        add("drop unregistered item", [this] { return !entry("second"); }, [this] { stage("register"); });
        add("send oversized pixmap", [this] { return entry("second").has_value(); },
            [this] { stage("oversized"); });
        add("bad pixmap affects only its item", [this] {
            const auto current = tray.state().snapshot().value;
            const auto first = entry("first");
            return first && first->menu && !entry("second") && available(false) &&
                std::ranges::any_of(current->entries, [](const auto& item) {
                    return item.itemError == ErrorCode::DBUS_003;
                });
        }, [this] { stage("invalidate-menu"); });
        add("reject stale menu click", [this] {
            const auto first = entry("first");
            return first && !first->menu;
        }, [this] {
            auto result = tray.click(itemToken, menuToken, 7, 15, deadline(), reply());
            if (result || result.error().code != ErrorCode::SNI_001) {
                failTest("stale click was accepted");
                return;
            }
            submit(tray.loadMenu(itemToken, deadline(), reply(ErrorCode::SNI_001)));
        });
        add("make revised layout available", [this] { stage("update-menu"); });
        add("refetch current layout", [this] { submit(tray.loadMenu(itemToken, deadline(), reply())); });
        add("publish current layout with a fresh token", [this] {
            const auto first = entry("first");
            if (!first || !first->menu || first->menu->revision != 13 || first->menu->token == menuToken) {
                failTest("current layout fields");
                return;
            }
            stage("vanish");
        });
        add("drop vanished item without unregistered signal", [this] {
            const auto current = tray.state().snapshot().value;
            return current && current->entries.size() == 1 && entry("first");
        }, [this] { stage("release"); });
        add("acquire newly available watcher and validate both registration forms",
            [this] { return available(true); }, [this] { stage("embedded-register"); });
        add("publish embedded watcher items", [this] {
            return entry("first").has_value() && entry("second").has_value();
        }, [this] { stage("owner-limit"); });
        add("publish eight items from one owner", [this] {
            for (int i = 0; i < 7; ++i) if (!entry("extra" + std::to_string(i))) return false;
            return entry("first").has_value();
        }, [this] { stage("refresh-flood"); });
        add("refresh another owner while the first owner floods its items", [this] {
            const auto snapshot = tray.state().snapshot().value;
            if (snapshot) {
                sawRateLimit |= std::ranges::any_of(snapshot->entries, [](const auto& value) {
                    return value.item && value.item->id.starts_with("extra") && !value.itemError &&
                        value.refreshState == TrayRefreshState::RateLimited;
                });
            }
            const auto other = entry("second");
            return other && other->item->title == "PRIVATE_TRAY_FLOOD_DONE" &&
                other->refreshState == TrayRefreshState::Normal;
        }, [this] {
            if (!sawRateLimit) { failTest("typed owner refresh limit"); return; }
            controlCall("CheckRefreshLimit", {}, [this](auto result) { if (!result) failTest("owner refresh budget"); });
        });
        add("register pixmap budget fixtures", [this] { stage("large-items"); });
        add("seven distinct owners each retain both large pixmap arrays", [this] {
            for (int i = 0; i < 7; ++i) {
                const auto large = entry("large" + std::to_string(i));
                if (!large || large->item->pixmaps.size() != 4 || !large->item->tooltip ||
                    large->item->tooltip->pixmaps.size() != 4) return false;
            }
            return true;
        }, [this] { stage("pixel-overflow"); });
        add("isolate owner and aggregate pixmap overflow", [this] {
            return entry("owner-overflow").has_value() && entry("global-overflow").has_value();
        }, [this] {
            for (auto id : {"owner-overflow", "global-overflow"}) {
                const auto item = entry(id)->item;
                if (!item->pixmapsDegraded || !item->pixmaps.empty() || !item->tooltip ||
                    !item->tooltip->pixmaps.empty() || item->iconName != "mock-icon" ||
                    item->tooltip->title != "PRIVATE_TRAY_TOOLTIP") failTest("pixmap budget fallback");
            }
            const auto first = entry("first");
            const auto large = entry("large0");
            if (!first || first->item->pixmaps.size() != 1 || !large || large->item->pixmaps.size() != 4) {
                failTest("another item lost its existing pixmaps");
            }
            stage("release-pixels");
        });
        add("drop a disconnected owner's pixels", [this] { return !entry("large0"); },
            [this] { stage("refill-pixels"); });
        add("reuse freed space at the next refresh", [this] {
            const auto probe = entry("global-overflow");
            return probe && !probe->item->pixmapsDegraded && probe->item->pixmaps.size() == 4;
        }, [this] {
            auto result = tray.invoke(itemToken, TrayGesture::Activate, 12, -9, deadline(), reply());
            if (result || result.error().code != ErrorCode::SNI_001) failTest("old item token was accepted");
            tray.deactivate();
            const auto resources = tray.resources();
            if (resources.fds || resources.subscriptions) failTest("tray resources after deactivation");
        });
        schedule();
        auto limit = loop.after(18s, [this] { failTest("scenario timeout"); });
        if (!limit || !loop.run()) return 1;
        return failed || currentStep != steps.size() ? 1 : 0;
    }

private:
    struct Step {
        const char* name;
        std::function<bool()> ready;
        std::function<void()> perform;
    };

    static core::MonoTime deadline() { return core::deadlineAfter(2s); }

    static bool ready(const dbus::BusConnection& connection) {
        const auto status = connection.status().snapshot().value;
        return status && status->ready;
    }

    void checkNoFds(dbus::BusConnection& connection) {
        std::string unique;
        if (!connection.withNative([&](sd_bus* native) {
                const char* name{};
                const int result = sd_bus_get_unique_name(native, &name);
                if (result >= 0 && name && sd_bus_can_send(native, 'h') == 0) unique = name;
                return result;
            }) || unique.empty()) {
            failTest("check private bus identity and FD capability");
            return;
        }
        const std::array args{dbus::BasicValue(std::move(unique))};
        controlCall("CheckNoFds", args, [this](auto result) { if (!result) failTest("FD-bearing call"); });
    }

    bool available(bool embedded) const {
        const auto current = tray.state().snapshot().value;
        return current && current->availability == core::Availability::Available &&
            current->embeddedWatcher == embedded;
    }

    std::optional<TrayEntry> entry(std::string_view id) const {
        const auto current = tray.state().snapshot().value;
        if (!current) return {};
        for (const auto& value : current->entries) if (value.item && value.item->id == id) return value;
        return {};
    }

    void add(const char* name, std::function<void()> action) {
        add(name, [] { return true; }, std::move(action));
    }

    void add(const char* name, std::function<bool()> ready, std::function<void()> action) {
        steps.push_back({name, std::move(ready), std::move(action)});
    }

    void schedule() {
        auto timer = loop.after(5ms, [this] {
            if (!waiting && currentStep < steps.size() && steps[currentStep].ready()) {
                steps[currentStep].perform();
                ++currentStep;
            }
            if (failed || (!waiting && currentStep == steps.size())) loop.stop();
            else schedule();
        });
        if (timer) tick = std::move(*timer);
        else failTest("schedule");
    }

    void failTest(const char* label) {
        std::cerr << "Tray test failed at " << label;
        if (currentStep < steps.size()) std::cerr << " (" << steps[currentStep].name << ')';
        std::cerr << '\n';
        failed = true;
        loop.stop();
    }

    TrayService::Completion reply(std::optional<ErrorCode> expectedError = {}) {
        return [this, expectedError](auto outcome) {
            waiting = false;
            const auto error = outcome ? std::optional<ErrorCode>{} : outcome.error().code;
            if (error != expectedError) failTest("tray action reply");
        };
    }

    void submit(Result<void> result) {
        if (!result) failTest("submit tray action");
        else waiting = true;
    }

    void stage(const char* name) {
        const std::array args{dbus::BasicValue(std::string(name))};
        controlCall("Stage", args, [this, name](auto result) { if (!result) failTest(name); });
    }

    void controlCall(const char* method, std::span<const dbus::BasicValue> args, dbus::BusConnection::Reply callback) {
        auto next = bus.call(control, method, args, {}, deadline(), [this, callback = std::move(callback)](auto result) mutable {
            pending.cancel();
            waiting = false;
            callback(std::move(result));
        });
        if (!next) failTest(method);
        else {
            pending = std::move(*next);
            waiting = true;
        }
    }

    os::EventLoop& loop;
    dbus::BusConnection bus, systemBus, explicitBus;
    TrayService tray;
    core::Subscription tick, pending;
    std::vector<Step> steps;
    std::size_t currentStep = 0;
    std::uint64_t itemToken = 0, menuToken = 0;
    bool waiting = false, failed = false, sawRateLimit = false;
};

} // namespace

int main(int argc, char** argv) {
    if (argc != 2 || !std::string_view(argv[1]).starts_with("unix:")) return 1;
    // Both default connection kinds resolve to the fixture's isolated daemon.
    if (setenv("DBUS_SESSION_BUS_ADDRESS", argv[1], 1) != 0 ||
        setenv("DBUS_SYSTEM_BUS_ADDRESS", argv[1], 1) != 0) return 1;
    auto loop = os::EventLoop::create();
    return loop ? Scenario(**loop, argv[1]).run() : 1;
}
