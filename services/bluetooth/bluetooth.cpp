#include "bluetooth_values.hpp"
#include "../dbus/service_state.hpp"

#include <algorithm>
#include <cstring>
#include <set>

namespace jgt::services {
namespace {

namespace wire = dbus::detail;
using namespace bluetooth_detail;
using core::Availability;
using core::LifecycleOperation;

constexpr const char* bluez = "org.bluez";
constexpr const char* manager = "org.freedesktop.DBus.ObjectManager";

const dbus::PropertySchema* schema(std::string_view interface) {
    if (interface == adapterInterface) return &adapterSchema;
    if (interface == deviceInterface) return &deviceSchema;
    if (interface == batteryInterface) return &batterySchema;
    return nullptr;
}

Result<void> readObject(sd_bus_message* msg, const std::string& path, Managed& snapshot,
                        std::vector<std::string>* invalid = nullptr) {
    if (sd_bus_message_enter_container(msg, 'a', "{sa{sv}}") <= 0) return invalidData();
    std::set<std::string, std::less<>> seen;
    std::optional<BluetoothDevice> deviceModel;
    std::optional<std::uint8_t> charge;
    unsigned budget = 2048;
    int entry;
    while ((entry = sd_bus_message_enter_container(msg, 'e', "sa{sv}")) > 0) {
        auto interface = wire::readString(msg);
        if (!interface || seen.size() == 32 || !seen.emplace(*interface).second) return invalidData();
        if (const auto* expected = schema(*interface)) {
            bool malformed = false;
            auto properties = wire::readProperties(msg, *expected, &malformed);
            if (!properties) return invalidData();
            if (!malformed && *interface == adapterInterface) {
                auto value = adapter(path, *properties);
                if (value && snapshot.model.adapters.size() < maxAdapters) {
                    snapshot.model.adapters.push_back(std::move(*value));
                } else malformed = true;
            } else if (!malformed && *interface == deviceInterface) {
                auto value = device(path, *properties);
                if (value) deviceModel = std::move(*value);
                else malformed = true;
            } else if (!malformed) {
                auto value = battery(*properties);
                if (value) charge = *value;
                else malformed = true;
            }
            if (malformed) {
                snapshot.error = ErrorCode::DBUS_003;
                if (invalid) invalid->emplace_back(*interface);
            }
        } else if (!wire::skipBounded(msg, budget)) return invalidData();
        if (sd_bus_message_exit_container(msg) < 0) return invalidData();
    }
    if (entry < 0 || sd_bus_message_exit_container(msg) < 0) return invalidData();
    if (deviceModel) {
        deviceModel->batteryPercentage = charge;
        if (snapshot.model.devices.size() < maxDevices) snapshot.model.devices.push_back(std::move(*deviceModel));
        else snapshot.error = ErrorCode::DBUS_003;
    }
    return {};
}

} // namespace

Result<Managed> bluetooth_detail::readManaged(sd_bus_message* msg) {
    if (!wire::hasSignature(msg, "a{oa{sa{sv}}}") ||
        sd_bus_message_enter_container(msg, 'a', "{oa{sa{sv}}}") <= 0) return invalidData();
    Managed snapshot;
    std::set<std::string, std::less<>> seen;
    int entry;
    while ((entry = sd_bus_message_enter_container(msg, 'e', "oa{sa{sv}}")) > 0) {
        auto path = wire::readPath(msg);
        if (!path || seen.size() == 512 || !seen.insert(path->value).second ||
            !readObject(msg, path->value, snapshot) ||
            sd_bus_message_exit_container(msg) < 0) return invalidData();
    }
    if (entry < 0 || sd_bus_message_exit_container(msg) < 0) return invalidData();
    std::ranges::sort(snapshot.model.adapters, {}, &BluetoothAdapter::path);
    std::ranges::sort(snapshot.model.devices, {}, &BluetoothDevice::path);
    snapshot.model.availability = Availability::Available;
    return snapshot;
}

struct BluetoothService::State : wire::Daemon<State, BluetoothState, ErrorCode::BT_001> {
    explicit State(dbus::BusConnection& connection) : Daemon(connection, bluez) {}

    void reset() noexcept {
        clearDiscovery();
        discoveryCleanup.cancel();
        discoveryError.reset();
        resetTopology();
        error.reset();
    }

    void resetTopology() noexcept {
        read.cancel();
        dirty = false;
        model = {};
    }

    std::optional<ErrorCode> fault() const noexcept { return error ? error : discoveryError; }

    void applyOptionalHealth(core::HealthReport& report) const noexcept {
        if (ownerKnown) {
            applyAdapterHealth(report, model, !owner.empty());
        }
    }

    void bind() {
        match("/", manager, "InterfacesAdded", fenced([](State& self, auto* msg) { self.added(msg); }));
        match("/", manager, "InterfacesRemoved", fenced([](State& self, auto* msg) { self.removed(msg); }));
        match(nullptr, wire::properties, "PropertiesChanged",
              fenced([](State& self, auto* msg) { self.propertiesChanged(msg); }));
        if (providerError) publish();
    }

    void initialRead() { refresh(); }

    void refresh() {
        if (!active || owner.empty() || providerError) return;
        if (read) {
            dirty = true;
            return;
        }
        auto request = wire::Wire::call(bus, {owner, "/", manager}, "GetManagedObjects",
            core::deadlineAfter(wire::readTimeout), {}, wire::Wire::decode(readManaged,
                fenced([](State& self, Result<Managed> snapshot) {
                    self.read.cancel();
                    if (std::exchange(self.dirty, false)) return self.refresh();
                    if (!snapshot) return self.badTopology(snapshot.error().code);
                    self.error = snapshot->error;
                    self.model = std::move(snapshot->model);
                    self.publish();
                })));
        if (request) read = std::move(*request);
        else badTopology(request.error().code);
    }

    void badTopology(ErrorCode code) {
        resetTopology();
        error = code;
        publish();
    }

    bool signalsReady() const noexcept { return !outstandingMatches && !providerError; }

    void erase(std::string_view interface, std::string_view path) {
        if (interface == adapterInterface) {
            std::erase_if(model.adapters, [path](const auto& row) { return row.path == path; });
        } else if (interface == deviceInterface) {
            std::erase_if(model.devices, [path](const auto& row) { return row.path == path; });
        } else if (interface == batteryInterface) {
            auto device = std::ranges::find(model.devices, path, &BluetoothDevice::path);
            if (device != model.devices.end()) device->batteryPercentage.reset();
        }
    }

    void added(sd_bus_message* msg) {
        if (!signalsReady()) return;
        if (!wire::hasSignature(msg, "oa{sa{sv}}")) return badTopology(ErrorCode::DBUS_003);
        auto path = wire::readPath(msg);
        if (!path) return badTopology(ErrorCode::DBUS_003);
        Managed value;
        std::vector<std::string> invalid;
        if (!readObject(msg, path->value, value, &invalid)) return badTopology(ErrorCode::DBUS_003);
        if (value.error) {
            read.cancel();
            dirty = false;
            for (const auto& interface : invalid) erase(interface, path->value);
            error = value.error;
            publish();
        } else refresh();
    }

    void removed(sd_bus_message* msg) {
        if (!signalsReady()) return;
        if (!wire::hasSignature(msg, "oas")) return badTopology(ErrorCode::DBUS_003);
        auto path = wire::readPath(msg);
        if (!path || sd_bus_message_enter_container(msg, 'a', "s") <= 0) {
            return badTopology(ErrorCode::DBUS_003);
        }
        std::set<std::string, std::less<>> interfaces;
        int end;
        while ((end = sd_bus_message_at_end(msg, 0)) == 0) {
            auto interface = wire::readString(msg);
            if (!interface || interfaces.size() == 32 || !interfaces.emplace(*interface).second) {
                return badTopology(ErrorCode::DBUS_003);
            }
        }
        if (end < 0 || sd_bus_message_exit_container(msg) < 0) return badTopology(ErrorCode::DBUS_003);
        for (const auto& interface : interfaces) erase(interface, path->value);
        refresh();
        publish();
    }

    void propertiesChanged(sd_bus_message* msg) {
        if (!signalsReady()) return;
        auto interface = wire::readString(msg);
        const auto* path = sd_bus_message_get_path(msg);
        if (!interface || !path || strnlen(path, wire::maxString + 1) > wire::maxString) return;
        const auto* expected = schema(*interface);
        if (!expected || sd_bus_message_rewind(msg, true) < 0) return;
        auto changes = wire::readChanges(msg, *interface, *expected);
        if (!changes) {
            read.cancel();
            dirty = false;
            erase(*interface, path);
            error = changes.error().code;
            publish();
        } else if (*changes && (!(**changes).changed.empty() || !(**changes).invalidated.empty())) refresh();
    }

    Result<void> power(std::string_view path, bool enabled, core::MonoTime deadline, Completion completion) {
        if (!canAct(deadline, completion) || read) return rejected();
        auto adapter = std::ranges::find(model.adapters, path, &BluetoothAdapter::path);
        if (adapter == model.adapters.end()) return rejected();
        return submit(bus.set({owner, adapter->path, adapterInterface}, "Powered", enabled,
                              deadline, actionReply()), std::move(completion));
    }

    Result<void> discovery(std::string_view path, bool start, core::MonoTime deadline, Completion completion) {
        if (!canAct(deadline, completion) || read) return rejected();
        auto adapter = std::ranges::find(model.adapters, path, &BluetoothAdapter::path);
        if (adapter == model.adapters.end() || !adapter->powered || discoveryCleanup) return rejected();

        dbus::Endpoint endpoint{owner, adapter->path, adapterInterface};
        if (start) {
            if (discoveryLease) return rejected();
            auto timer = wire::Wire::at(bus, deadline, fenced([](State& self) { self.expireDiscovery(); }));
            if (!timer) return std::unexpected(timer.error());
            auto result = invoke(endpoint, "StartDiscovery", deadline, std::move(completion));
            if (result) {
                discoveryLease.emplace(std::move(endpoint));
                discoveryTimer = std::move(*timer);
            }
            return result;
        }
        if (!discoveryLease || discoveryLease->path != adapter->path) return rejected();
        return invoke(std::move(endpoint), "StopDiscovery", deadline,
            [weak = weak_from_this(), completion = std::move(completion)](Result<void> result) mutable {
                if (auto self = weak.lock(); self && result) {
                    self->clearDiscovery();
                    self->discoveryError.reset();
                }
                wire::complete(std::move(completion), std::move(result));
            });
    }

    void clearDiscovery() noexcept {
        discoveryTimer.cancel();
        discoveryLease.reset();
    }

    Result<core::Subscription> stopDiscoveryRequest(const dbus::Endpoint& endpoint, Completion callback) {
        return wire::Wire::call(bus, endpoint, "StopDiscovery", core::deadlineAfter(wire::readTimeout), {},
                                wire::Wire::decode(emptyReply, std::move(callback)));
    }

    void expireDiscovery() {
        auto endpoint = std::exchange(discoveryLease, {});
        discoveryTimer.cancel();
        if (!endpoint) return;
        auto request = stopDiscoveryRequest(*endpoint, fenced([](State& self, Result<void> result) {
            self.discoveryCleanup.cancel();
            if (!result) self.discoveryError = result.error().code;
            else self.discoveryError.reset();
            self.publish();
        }));
        if (request) discoveryCleanup = std::move(*request);
        else {
            discoveryError = request.error().code;
            publish();
        }
    }

    void deactivate(LifecycleOperation operation) noexcept {
        if (discoveryLease) {
            try {
                // Release this client's discovery session before canceling local reply delivery.
                (void)stopDiscoveryRequest(*discoveryLease, [](auto) {});
            } catch (const std::bad_alloc&) {}
        }
        Daemon::deactivate(operation);
    }

    Result<void> connection(std::string_view path, bool connect, core::MonoTime deadline, Completion completion) {
        if (!canAct(deadline, completion) || read) return rejected();
        auto device = std::ranges::find(model.devices, path, &BluetoothDevice::path);
        if (device == model.devices.end() || !device->paired || device->connected == connect) return rejected();
        auto adapter = std::ranges::find(model.adapters, device->adapter, &BluetoothAdapter::path);
        if (adapter == model.adapters.end() || !adapter->powered) return rejected();
        return invoke({owner, device->path, deviceInterface}, connect ? "Connect" : "Disconnect",
                      deadline, std::move(completion));
    }

    Result<void> invoke(dbus::Endpoint endpoint, const char* method, core::MonoTime deadline,
                        Completion completion) {
        return submit(wire::Wire::call(bus, endpoint, method, deadline, {},
                      wire::Wire::decode(emptyReply, actionReply())), std::move(completion));
    }

    core::Subscription read, discoveryCleanup;
    core::TimerHandle discoveryTimer;
    std::optional<dbus::Endpoint> discoveryLease;
    std::optional<ErrorCode> error, discoveryError;
    bool dirty = false;
};

BluetoothService::BluetoothService(dbus::BusConnection& bus) : state_(std::make_shared<State>(bus)) {}
BluetoothService::~BluetoothService() { shutdown(); }
core::ModuleDescriptor BluetoothService::descriptor() const {
    return {"bluetooth", "1", {}, {}, {}, {}, {}, {"dbus-subscriptions"}};
}
Result<void> BluetoothService::initialize() { return state_->initialize(); }
Result<void> BluetoothService::activate() { auto self = state_; return self->activate(); }
void BluetoothService::deactivate() noexcept { auto self = state_; self->deactivate(LifecycleOperation::Deactivate); }
void BluetoothService::shutdown() noexcept {
    auto self = state_;
    self->closed = true;
    self->deactivate(LifecycleOperation::Shutdown);
}
const core::Observable<core::HealthReport>& BluetoothService::health() const noexcept {
    return state_->healthUpdates.observable();
}
core::ResourceUsage BluetoothService::resources() const noexcept { return state_->resources(); }
const core::Observable<BluetoothState>& BluetoothService::state() const noexcept { return state_->updates.observable(); }
Result<void> BluetoothService::setPowered(std::string_view path, bool on, core::MonoTime deadline, Completion done) {
    auto self = state_;
    return wire::submitAction([&] { return self->power(path, on, deadline, std::move(done)); });
}
Result<void> BluetoothService::startDiscovery(std::string_view path, core::MonoTime deadline, Completion done) {
    auto self = state_;
    return wire::submitAction([&] { return self->discovery(path, true, deadline, std::move(done)); });
}
Result<void> BluetoothService::stopDiscovery(std::string_view path, core::MonoTime deadline, Completion done) {
    auto self = state_;
    return wire::submitAction([&] { return self->discovery(path, false, deadline, std::move(done)); });
}
Result<void> BluetoothService::connect(std::string_view path, core::MonoTime deadline, Completion done) {
    auto self = state_;
    return wire::submitAction([&] { return self->connection(path, true, deadline, std::move(done)); });
}
Result<void> BluetoothService::disconnect(std::string_view path, core::MonoTime deadline, Completion done) {
    auto self = state_;
    return wire::submitAction([&] { return self->connection(path, false, deadline, std::move(done)); });
}

} // namespace jgt::services
