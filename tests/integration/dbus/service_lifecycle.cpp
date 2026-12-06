#include <array>
#include <cerrno>
#include <iostream>
#include <optional>
#include <type_traits>

#include <jgt/os/event_loop.hpp>
#include <jgt/services/bluetooth.hpp>
#include <jgt/services/network.hpp>

namespace {

using namespace jgt;
using namespace jgt::services;
using namespace std::chrono_literals;

constexpr const char* root = "/org/freedesktop/NetworkManager";
constexpr const char* saved = "/org/freedesktop/NetworkManager/Settings/1";
constexpr const char* wlan = "/org/freedesktop/NetworkManager/Devices/1";
constexpr const char* activated = "/org/freedesktop/NetworkManager/ActiveConnection/2";
constexpr const char* hci = "/org/bluez/hci0";
constexpr const char* headset = "/org/bluez/hci0/dev_00_00_00_00_00_01";

template<class Service>
class Scenario {
public:
    Scenario(os::EventLoop& eventLoop, const char* address)
        : loop(eventLoop), bus(loop, {dbus::BusKind::System, address}), service(bus) {}

    int run() {
        if (!service.initialize() || !service.activate() || !bus.start()) return 1;
        if (!schedule() || !loop.run()) return 1;
        service.shutdown();
        return finished ? 0 : 1;
    }

private:
    bool schedule() {
        auto timer = loop.after(5ms, [this] { tick(); });
        if (!timer) return false;
        timerHandle = std::move(*timer);
        return true;
    }

    void tick() {
        if (core::monoNow() >= end || !schedule()) return failStage();
        if (stage == 13 && waiting) ++ticksWhileWaiting;
        if (waiting) return;
        auto model = service.state().snapshot().value;
        if (!model) return;
        switch (stage) {
        case 0:
            if (initial(*model) && healthy()) command("change");
            break;
        case 1:
            if (changed(*model)) command("add");
            break;
        case 2:
            if (count(*model) == 2) command("remove");
            break;
        case 3:
            if (count(*model) == 1) act();
            break;
        case 4:
            if (applied(*model)) followUp();
            break;
        case 5:
            if constexpr (std::is_same_v<Service, NetworkService>) {
                if (model->activeConnections.size() == 1 && model->wifiProfileActivityKnown &&
                    model->wifiProfiles.size() == 1 &&
                    !model->wifiProfiles.front().activePath) {
                    waiting = true;
                    if (!service.requestScan(core::deadlineAfter(2s), completion())) failStage();
                }
            } else if (model->adapters.size() == 1 && model->adapters.front().discovering) ++stage;
            break;
        case 6:
            if constexpr (std::is_same_v<Service, NetworkService>) {
                if (model->accessPoints.size() == 2) command("remove-ap");
            } else if (model->adapters.size() == 1 && !model->adapters.front().discovering) ++stage;
            break;
        case 7:
            if constexpr (std::is_same_v<Service, NetworkService>) {
                if (model->accessPoints.size() != 1) break;
            }
            if (radio(*model) == true) setRadio(false);
            break;
        case 8:
            // The property write must reach the daemon with the requested value.
            if (radio(*model) == false) setRadio(true);
            break;
        case 9:
            if (radio(*model) == true && healthy()) command("malformed");
            break;
        case 10: {
            const auto health = service.health().snapshot().value;
            if (health && health->reason == ErrorCode::DBUS_003 && degraded(*model)) command("drop");
            break;
        }
        case 11: {
            const auto health = service.health().snapshot().value;
            if (health && health->state == core::LifecycleState::Unavailable && !health->reason &&
                model->availability == core::Availability::Unavailable && count(*model) == 0) command("rebind");
            break;
        }
        case 12:
            if (initial(*model) && healthy()) {
                if constexpr (std::is_same_v<Service, NetworkService>) command("delay-scan");
                else finish();
            }
            break;
        case 13:
            if constexpr (std::is_same_v<Service, NetworkService>) {
                waiting = true;
                scanStarted = core::monoNow();
                if (!service.requestScan(core::deadlineAfter(200ms), [this](Result<void> result) {
                    if (stage != 13 || result || result.error().code != ErrorCode::DBUS_004 ||
                        result.error().systemError != ETIMEDOUT || ticksWhileWaiting < 5 ||
                        core::monoNow() >= scanStarted + 700ms) return failStage();
                    waiting = false;
                    ++stage;
                })) failStage();
            }
            break;
        case 14:
            if constexpr (std::is_same_v<Service, NetworkService>) {
                if (core::monoNow() >= scanStarted + 1s) command("check-late-reply");
            }
            break;
        case 15:
            if constexpr (std::is_same_v<Service, NetworkService>) {
                if (!initial(*model) || !healthy()) return failStage();
                waiting = true;
                if (!service.requestScan(core::deadlineAfter(2s), completion())) failStage();
            }
            break;
        case 16:
            if constexpr (std::is_same_v<Service, NetworkService>) {
                if (model->accessPoints.size() == 2 && healthy()) finish();
            }
            break;
        }
    }

    static bool initial(const NetworkState& state) {
        return state.availability == core::Availability::Available &&
               state.manager && state.manager->wirelessEnabled && state.manager->connectivity == 4 &&
               state.primary &&
               state.primary->id == "fixture" && state.devices.size() == 1 &&
               state.wirelessDevice == wlan && state.accessPoints.size() == 1 &&
               state.accessPoints.front().displaySsid == "0xff78" && state.savedConnections.size() == 1 &&
               state.activeConnections.size() == 1 && state.wifiProfileActivityKnown && state.wifiProfiles.size() == 1 &&
               state.wifiProfiles.front().path == saved && state.wifiProfiles.front().name == "fixture Wi-Fi" &&
               !state.wifiProfiles.front().activePath;
    }

    static bool initial(const BluetoothState& state) {
        return state.availability == core::Availability::Available &&
               state.adapters.size() == 1 && state.adapters.front().powered && state.devices.size() == 1 &&
               state.devices.front().paired && !state.devices.front().connected &&
               state.devices.front().batteryPercentage == 55;
    }

    static bool changed(const NetworkState& state) { return state.manager && state.manager->connectivity == 3; }
    static bool changed(const BluetoothState& state) {
        return state.devices.size() == 1 && state.devices.front().batteryPercentage == 60;
    }
    static bool applied(const NetworkState& state) {
        return state.activeConnections.size() == 2 && state.wifiProfileActivityKnown && state.wifiProfiles.size() == 1 &&
               state.wifiProfiles.front().activePath == activated;
    }
    static bool applied(const BluetoothState& state) {
        return state.devices.size() == 1 && state.devices.front().connected;
    }
    static bool degraded(const NetworkState& state) { return !state.manager && state.primary && count(state) == 1; }
    static bool degraded(const BluetoothState& state) {
        return state.adapters.size() == 1 && count(state) == 1 && !state.devices.front().batteryPercentage;
    }
    static std::size_t count(const auto& state) { return state.devices.size(); }
    static std::optional<bool> radio(const NetworkState& state) {
        return state.manager ? std::optional(state.manager->wirelessEnabled) : std::nullopt;
    }
    static std::optional<bool> radio(const BluetoothState& state) {
        return state.adapters.size() == 1 ? std::optional(state.adapters.front().powered) : std::nullopt;
    }

    void setRadio(bool on) {
        const auto deadline = core::deadlineAfter(2s);
        waiting = true;
        if constexpr (std::is_same_v<Service, NetworkService>) {
            if (!service.setWirelessEnabled(on, deadline, completion())) failStage();
        } else if (!service.setPowered(hci, on, deadline, completion())) failStage();
    }

    bool healthy() const {
        const auto health = service.health().snapshot().value;
        return health && health->state == core::LifecycleState::Ready;
    }

    typename Service::Completion completion() {
        return [this](Result<void> result) { done(std::move(result)); };
    }

    void act() {
        const auto deadline = core::deadlineAfter(2s);
        waiting = true;
        if constexpr (std::is_same_v<Service, NetworkService>) {
            auto rejected = service.activateConnection(root, wlan, deadline, [this](auto) { failStage(); });
            if (rejected || rejected.error().code != ErrorCode::NET_001) return failStage();
            if (!service.activateConnection(saved, wlan, deadline, completion())) failStage();
        } else if (!service.connect(headset, deadline, completion())) failStage();
    }

    void followUp() {
        const auto deadline = core::deadlineAfter(2s);
        waiting = true;
        if constexpr (std::is_same_v<Service, NetworkService>) {
            if (!service.deactivateConnection(activated, deadline, completion())) failStage();
        } else if (!service.startDiscovery(hci, deadline, completion())) failStage();
    }

    void command(const char* step) {
        waiting = true;
        const dbus::Endpoint control{"org.jgt.Test.Service", "/org/jgt/Test/Service", "org.jgt.Test.Service"};
        const std::array args{dbus::BasicValue{std::string(step)}};
        auto request = bus.call(control, "Step", args, {}, core::deadlineAfter(2s), [this](auto result) {
            done(result ? Result<void>{} : Result<void>{std::unexpected(result.error())});
        });
        if (request) controlRequest = std::move(*request);
        else failStage();
    }

    void done(Result<void> result) {
        if (!result) return failStage();
        waiting = false;
        ++stage;
    }

    void failStage() {
        std::cerr << "Private D-Bus service integration failed at stage " << stage << '\n';
        loop.stop();
    }

    void finish() {
        finished = true;
        loop.stop();
    }

    os::EventLoop& loop;
    dbus::BusConnection bus;
    Service service;
    core::Subscription timerHandle, controlRequest;
    const core::MonoTime end = core::deadlineAfter(12s);
    unsigned stage = 0;
    unsigned ticksWhileWaiting = 0;
    core::MonoTime scanStarted{};
    bool waiting = false, finished = false;
};

} // namespace

int main(int argc, char** argv) {
    if (argc != 3 || !std::string_view(argv[1]).starts_with("unix:")) return 1;
    auto loop = jgt::os::EventLoop::create();
    if (!loop) return 1;
    if (std::string_view(argv[2]) == "network") return Scenario<NetworkService>(**loop, argv[1]).run();
    if (std::string_view(argv[2]) == "bluetooth") return Scenario<BluetoothService>(**loop, argv[1]).run();
    return 1;
}
