#include <array>
#include <functional>
#include <iostream>

#include <jgt/os/event_loop.hpp>
#include <jgt/services/power.hpp>

namespace {

using namespace std::chrono_literals;
using namespace jgt;
using core::Availability;
using core::LifecycleState;
using namespace services;

const dbus::Endpoint control{"org.jgt.Test.Power", "/org/jgt/Test/Power", "org.jgt.Test.Power"};
const dbus::Endpoint daemon{"org.freedesktop.DBus", "/org/freedesktop/DBus", "org.freedesktop.DBus"};
constexpr const char* incumbent = "org.jgt.Test.Incumbent";

class Scenario {
public:
    Scenario(os::EventLoop& eventLoop, const std::string& address)
        : loop(eventLoop), system(eventLoop, {dbus::BusKind::System, address}),
          session(eventLoop, {dbus::BusKind::Session, address}), power(system) {}

    int run() {
        if (!power.initialize() || !power.activate() || !system.start() || !session.start()) {
            std::cerr << "Could not start private-bus test clients\n";
            return 1;
        }

        add("initial UPower sync with profiles absent", [&] {
            const auto value = power.state().snapshot().value;
            const auto status = session.status().snapshot().value;
            return status && status->ready && batteryIs(true, 42.5) &&
                   value->profilesAvailability == Availability::Unavailable && value->profiles.empty();
        }, [&] {
            check(healthy(), "UPower alone should make the module Ready");
            const auto resources = power.resources();
            check(resources.fds == 1 && resources.subscriptions >= 3, "Missing resource counts");
            const dbus::Endpoint endpoint{"org.freedesktop.UPower", "/org/freedesktop/UPower",
                                          "org.freedesktop.UPower"};
            waitFor(system.get(endpoint, "OnBattery", dbus::PropertyType::Boolean,
                core::deadlineAfter(2s), [&](auto result) {
                    replyReceived();
                    check(result && std::get_if<bool>(&*result) && std::get<bool>(*result),
                          "Typed Properties.Get returned the wrong value");
                }));
        });
        add("trigger battery update and OnBattery invalidation", [&] { stage("update"); });
        add("PropertiesChanged update and invalidation resync", [&] { return batteryIs(false, 57.0); },
            [&] { stage("bad-percentage"); });
        add("malformed PropertiesChanged rejects the affected reading", [&] {
            const auto value = power.state().snapshot().value;
            const auto health = power.health().snapshot().value;
            return value && value->onBattery == false && !value->battery &&
                   health && health->reason == ErrorCode::DBUS_003;
        }, [&] { stage("restore-percentage"); });
        add("valid signal restores fresh display data", [&] { return batteryIs(false, 58.0); },
            [&] { stage("start-legacy"); });
        add("previously absent profiles provider appears", [&] {
            return profileIs("power-saver", {"power-saver", "balanced"});
        }, [&] { stage("start-modern"); });
        add("modern provider takes precedence", [&] {
            return profileIs("balanced", {"balanced", "performance"});
        }, [&] {
            auto invalid = power.setProfile("unknown", [&](auto) { failTest("Invalid action called back"); });
            check(!invalid && invalid.error().code == ErrorCode::DBUS_004, "Invalid profile was admitted");
            if (failed) return;
            waiting = true;
            auto valid = power.setProfile("performance", [&](auto result) {
                waiting = false;
                check(result.has_value(), "Advertised profile action failed");
            });
            check(valid.has_value(), "Advertised profile action was rejected");
        });
        add("one Set and updated active profile", [&] {
            return profileIs("performance", {"balanced", "performance"});
        }, [&] {
            const std::array types{dbus::BasicType::UInt32};
            call(control, "SetCount", {}, types, [&](auto result) {
                check(result && std::get<std::uint32_t>((*result)[0]) == 1,
                      "Provider received an incorrect number of Set calls");
            });
        });
        add("drop UPower owner", [&] { stage("stop-upower"); });
        add("owner loss clears UPower data and preserves profile state", [&] {
            const auto value = power.state().snapshot().value;
            return value && value->upowerAvailability == Availability::Unavailable &&
                   !value->onBattery && !value->battery &&
                   profileIs("performance", {"balanced", "performance"});
        }, [&] {
            check(healthy(), "Profiles alone should make the module Ready");
            stage("restart-upower");
        });
        add("returning owner fully resyncs UPower", [&] { return batteryIs(true, 75.0); },
            [&] { stage("stop-modern"); });
        add("loss of modern provider restores fallback", [&] {
            return profileIs("power-saver", {"power-saver", "balanced"});
        }, [&] { stage("stop-legacy"); });
        add("loss of all profiles providers clears profile state", [&] {
            const auto value = power.state().snapshot().value;
            return batteryIs(true, 75.0) && value->profilesAvailability == Availability::Unavailable &&
                   value->profiles.empty() && !value->activeProfile;
        }, [&] {
            const std::array types{dbus::BasicType::String};
            auto hold = session.call(control, "Hold", {}, types, core::deadlineAfter(2s),
                [&](auto) { failTest("Canceled delayed call delivered a callback"); });
            if (hold) delayed = std::move(*hold);
            else failTest("Could not submit delayed call");
        });
        add("cancel call and release the reply", [&] {
            delayed.cancel();
            call(control, "ReleaseDelayed", {}, {}, [&](auto result) {
                check(result.has_value(), "Mock never sent the delayed reply");
            });
        });
        add("already-owned name is rejected", [&] {
            waitFor(session.acquireName(incumbent, core::deadlineAfter(2s), [&](auto result) {
                replyReceived();
                check(!result && result.error().code == ErrorCode::DBUS_002,
                      "Name request should report JGT-DBUS-002");
            }));
        });
        add("incumbent remains the owner", [&] {
            const std::array arguments{dbus::BasicValue(std::string(incumbent))};
            const std::array types{dbus::BasicType::String};
            call(daemon, "GetNameOwner", arguments, types, [&](auto result) {
                if (!result) {
                    failTest("Could not verify the incumbent");
                    return;
                }
                incumbentOwner = std::get<std::string>((*result)[0]);
            });
        });
        add("release original owner", [&] { stage("release-incumbent"); });
        add("failed acquisition never queued", [&] {
            const std::array arguments{dbus::BasicValue(std::string(incumbent))};
            const std::array types{dbus::BasicType::Boolean};
            call(daemon, "NameHasOwner", arguments, types, [&](auto result) {
                check(!incumbentOwner.empty() && result && !std::get<bool>((*result)[0]),
                      "Contender replaced the owner or acquired the name after release");
            });
        });
        add("deactivation drops service subscriptions", [&] {
            power.deactivate();
            const auto resources = power.resources();
            check(resources.fds == 0 && resources.subscriptions == 0, "Power module retained resources");
        });
        schedule();
        auto limit = loop.after(18s, [&] {
            failTest(current < steps.size() ? steps[current].name : "Outstanding completion timed out");
        });
        if (!limit || !loop.run()) return 1;
        return failed || current != steps.size() ? 1 : 0;
    }

private:
    struct Step {
        const char* name;
        std::function<bool()> ready;
        std::function<void()> perform;
    };

    void add(const char* name, std::function<void()> perform) {
        add(name, [] { return true; }, std::move(perform));
    }

    void add(const char* name, std::function<bool()> ready, std::function<void()> perform) {
        steps.push_back({name, std::move(ready), std::move(perform)});
    }

    void schedule() {
        auto next = loop.after(5ms, [&] {
            if (!waiting && current < steps.size() && steps[current].ready()) {
                steps[current].perform();
                ++current;
            }
            if (failed || (!waiting && current == steps.size())) loop.stop();
            else schedule();
        });
        if (next) tick = std::move(*next);
        else failTest("Could not schedule next integration check");
    }

    void waitFor(Result<core::Subscription> request) {
        if (!request) {
            failTest("Could not submit a private D-Bus request");
            return;
        }
        pending = std::move(*request);
        waiting = true;
    }

    void replyReceived() {
        pending.cancel();
        waiting = false;
    }

    void call(const dbus::Endpoint& endpoint, const char* method, std::span<const dbus::BasicValue> args,
              std::span<const dbus::BasicType> types, dbus::BusConnection::Reply callback) {
        waitFor(session.call(endpoint, method, args, types, core::deadlineAfter(2s),
            [this, callback = std::move(callback)](auto result) mutable {
                replyReceived();
                callback(std::move(result));
            }));
    }

    void stage(const char* name) {
        const std::array arguments{dbus::BasicValue(std::string(name))};
        call(control, "Stage", arguments, {}, [this, name](auto result) { check(result.has_value(), name); });
    }

    bool batteryIs(bool onBattery, double percentage) const {
        const auto value = power.state().snapshot().value;
        return value && value->upowerAvailability == Availability::Available &&
               value->onBattery == onBattery && value->battery &&
               value->battery->percentage == percentage && value->battery->type == 2 &&
               value->battery->state == ChargeState::Discharging && value->battery->timeToEmpty == 1200s &&
               !value->battery->timeToFull;
    }

    bool profileIs(std::string_view active, const std::vector<std::string>& profiles) const {
        const auto value = power.state().snapshot().value;
        return value && value->profilesAvailability == Availability::Available &&
               value->activeProfile == active && value->profiles == profiles;
    }

    bool healthy() const {
        const auto health = power.health().snapshot().value;
        return health && health->state == LifecycleState::Ready;
    }

    void check(bool valid, const char* description) { if (!valid) failTest(description); }

    void failTest(const char* description) {
        std::cerr << "Private D-Bus integration failed at " << description << '\n';
        failed = true;
        loop.stop();
    }

    os::EventLoop& loop;
    dbus::BusConnection system;
    dbus::BusConnection session;
    PowerService power;
    core::Subscription tick;
    core::Subscription pending;
    core::Subscription delayed;
    std::string incumbentOwner;
    std::vector<Step> steps;
    std::size_t current = 0;
    bool waiting = false;
    bool failed = false;
};

} // namespace

int main(int argc, char** argv) {
    if (argc != 2 || !std::string_view(argv[1]).starts_with("unix:")) return 1;
    auto loop = os::EventLoop::create();
    if (!loop) return 1;
    return Scenario(**loop, argv[1]).run();
}
