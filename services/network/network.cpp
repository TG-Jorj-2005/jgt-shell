#include "network_values.hpp"
#include "../dbus/service_state.hpp"

#include <algorithm>
#include <array>
#include <cstring>

namespace jgt::services {
namespace wire = dbus::detail;

Result<std::optional<std::string>> network_detail::readWifiProfile(sd_bus_message* message) {
    if (!wire::hasSignature(message, "a{sa{sv}}") ||
        sd_bus_message_enter_container(message, 'a', "{sa{sv}}") <= 0) return invalidData();
    // A WPA profile with IPv4, IPv6 and proxy groups uses a few hundred units.
    unsigned budget = 2048;
    int entered = 0;
    std::optional<std::string> profile;
    bool seenConnection = false;
    while ((entered = sd_bus_message_enter_container(message, 'e', "sa{sv}")) > 0) {
        if (budget == 0) return invalidData();
        --budget;
        const auto key = wire::readString(message);
        if (!key) return invalidData();
        if (*key == "connection") {
            if (std::exchange(seenConnection, true)) return invalidData();
            static const dbus::PropertySchema schema{{"id", P::String}, {"type", P::String}};
            const auto properties = wire::readProperties(message, schema);
            if (!properties) return invalidData();
            const auto* name = textField(*properties, "id");
            const auto* type = textField(*properties, "type");
            if (!name || name->empty() || !type) return invalidData();
            if (*type == "802-11-wireless") profile = *name;
        } else if (!wire::skipBounded(message, budget)) {
            return invalidData();
        }
        if (sd_bus_message_exit_container(message) < 0) return invalidData();
    }
    if (entered < 0 || !seenConnection || sd_bus_message_exit_container(message) < 0) return invalidData();
    return profile;
}

namespace {

using namespace network_detail;
using core::Availability;
using core::LifecycleOperation;

constexpr const char* nm = "org.freedesktop.NetworkManager";
constexpr const char* root = "/org/freedesktop/NetworkManager";
constexpr const char* settings = "org.freedesktop.NetworkManager.Settings";
constexpr const char* settingsConnection = "org.freedesktop.NetworkManager.Settings.Connection";
constexpr const char* settingsPath = "/org/freedesktop/NetworkManager/Settings";
constexpr const char* deviceInterface = "org.freedesktop.NetworkManager.Device";
constexpr const char* wireless = "org.freedesktop.NetworkManager.Device.Wireless";
constexpr const char* activeInterface = "org.freedesktop.NetworkManager.Connection.Active";
constexpr const char* apInterface = "org.freedesktop.NetworkManager.AccessPoint";
const dbus::PropertySchema primarySchema{{"PrimaryConnection", P::Path}};
const dbus::PropertySchema activeSchema{{"ActiveConnections", P::Paths}};

enum Domain : std::size_t { Manager, Primary, Devices, AccessPoints, Saved, Active, DomainCount };

struct Refresh {
    core::Subscription request;
    std::optional<ErrorCode> error;
    bool dirty = false;
};

} // namespace

struct NetworkService::State : wire::Daemon<State, NetworkState, ErrorCode::NET_001> {
    explicit State(dbus::BusConnection& connection) : Daemon(connection, nm) {}

    void reset() noexcept {
        reads = {};
        activeProfiles.clear();
        model = {};
    }

    std::optional<ErrorCode> fault() const noexcept {
        for (const auto& read : reads) if (read.error) return read.error;
        return {};
    }

    void bind() {
        match(nullptr, wire::properties, "PropertiesChanged",
              fenced([](State& self, auto* msg) { self.propertiesChanged(msg); }));
        topology(Devices, root, nm, "DeviceAdded");
        topology(Devices, root, nm, "DeviceRemoved");
        topology(AccessPoints, nullptr, wireless, "AccessPointAdded");
        topology(AccessPoints, nullptr, wireless, "AccessPointRemoved");
        topology(Saved, settingsPath, settings, "NewConnection");
        topology(Saved, settingsPath, settings, "ConnectionRemoved");
        match(nullptr, settingsConnection, "Updated", fenced([](State& self, auto* msg) {
            const char* path = sd_bus_message_get_path(msg);
            if (self.outstandingMatches || self.providerError || !path ||
                strnlen(path, wire::maxString + 1) > wire::maxString ||
                !std::ranges::contains(self.model.savedConnections, path, &dbus::ObjectPath::value)) return;
            self.refresh(Saved);
        }));
        if (providerError) publish();
    }

    void topology(Domain domain, const char* path, const char* interface, const char* signal) {
        match(path, interface, signal, fenced([domain](State& self, auto* msg) {
            if (self.outstandingMatches || self.providerError) return;
            if (domain == AccessPoints && (!self.model.wirelessDevice ||
                !sd_bus_message_get_path(msg) ||
                *self.model.wirelessDevice != sd_bus_message_get_path(msg))) return;
            if (wire::pathSignal(msg)) self.refresh(domain);
            else self.invalidate(domain, ErrorCode::DBUS_003);
        }));
    }

    void initialRead() {
        for (auto domain : {Manager, Primary, Devices, Saved, Active}) refresh(domain);
    }

    void propertiesChanged(sd_bus_message* msg) {
        if (outstandingMatches || providerError) return;
        // A signal's first argument identifies the domain, even if a later argument is malformed.
        auto interface = wire::readString(msg);
        const char* path = sd_bus_message_get_path(msg);
        if (!interface || !path || strnlen(path, wire::maxString + 1) > wire::maxString) return;
        struct Target {
            Domain domain;
            std::string_view interface;
            const dbus::PropertySchema& schema;
            const char* path = nullptr;
        };
        const std::array targets{
            Target{Manager, nm, managerSchema, root}, Target{Primary, nm, primarySchema, root},
            Target{Active, nm, activeSchema, root}, Target{Primary, activeInterface, connectionSchema},
            Target{Devices, deviceInterface, deviceSchema}, Target{AccessPoints, apInterface, apSchema}};
        const auto epoch = generation;
        for (const auto& target : targets) {
            if (epoch != generation) break;
            if (*interface != target.interface || (target.path && std::string_view(path) != target.path)) continue;
            if (!target.path && target.domain == Devices &&
                std::ranges::find(model.devices, path, &NetworkDevice::path) == model.devices.end() &&
                !reads[Devices].request && !reads[Devices].error) continue;
            if (!target.path && target.domain == AccessPoints &&
                std::ranges::find(model.accessPoints, path, &WifiAccessPoint::path) == model.accessPoints.end() &&
                !reads[AccessPoints].request && !reads[AccessPoints].error) continue;
            if (!target.path && target.domain == Primary && model.primary && model.primary->path != path) continue;
            if (sd_bus_message_rewind(msg, true) < 0) return;
            auto changes = wire::readChanges(msg, target.interface, target.schema);
            if (!changes) invalidate(target.domain, changes.error().code, target.path ? nullptr : path);
            else if (*changes && (!(**changes).changed.empty() || !(**changes).invalidated.empty())) {
                refresh(target.domain);
            }
        }
    }

    void invalidate(Domain domain, ErrorCode reason, const char* object = nullptr) {
        reads[domain] = {};
        reads[domain].error = reason;
        switch (domain) {
        case Manager: model.manager.reset(); break;
        case Primary: model.primary.reset(); break;
        case Devices:
            if (object) std::erase_if(model.devices, [&](const auto& item) { return item.path == object; });
            else model.devices.clear();
            selectWireless();
            break;
        case AccessPoints:
            if (object) std::erase_if(model.accessPoints, [&](const auto& item) { return item.path == object; });
            else model.accessPoints.clear();
            break;
        case Saved:
            model.savedConnections.clear();
            model.wifiProfiles.clear();
            break;
        case Active:
            model.activeConnections.clear();
            model.wifiProfileActivityKnown = false;
            activeProfiles.clear();
            correlateProfiles();
            break;
        case DomainCount: break;
        }
        publish();
    }

    void selectWireless() {
        const auto activeWifi = std::ranges::find_if(model.devices, [](const auto& item) {
            return item.type == wifiType && item.state == activated;
        });
        auto preferred = activeWifi != model.devices.end() ? activeWifi
            : std::ranges::find(model.devices, wifiType, &NetworkDevice::type);
        std::optional<std::string> path;
        if (preferred != model.devices.end()) path = preferred->path;
        if (model.wirelessDevice == path) return;
        model.wirelessDevice = std::move(path);
        reads[AccessPoints] = {};
        model.accessPoints.clear();
        if (model.wirelessDevice) refresh(AccessPoints);
    }

    void track(Domain domain, Result<core::Subscription> request) {
        if (request) reads[domain].request = std::move(*request);
        else invalidate(domain, request.error().code);
    }

    bool beginReply(Domain domain) {
        auto& read = reads[domain];
        read.request.cancel();
        if (!std::exchange(read.dirty, false)) return true;
        refresh(domain);
        return false;
    }

    void refresh(Domain domain) {
        if (!active || owner.empty() || providerError) return;
        if (reads[domain].request) {
            reads[domain].dirty = true;
            return;
        }
        const auto deadline = core::deadlineAfter(wire::readTimeout);
        switch (domain) {
        case Manager:
            track(domain, bus.getAll({owner, root, nm}, managerSchema, deadline,
                fenced([](State& self, Result<dbus::PropertyMap> properties) {
                    if (!self.beginReply(Manager)) return;
                    auto mapped = properties.and_then(manager);
                    if (!mapped) return self.invalidate(Manager, mapped.error().code);
                    self.model.manager = *mapped;
                    self.model.availability = Availability::Available;
                    self.reads[Manager].error.reset();
                    self.publish();
                })));
            break;
        case Primary:
            track(domain, bus.get({owner, root, nm}, "PrimaryConnection", P::Path, deadline,
                fenced([deadline](State& self, Result<dbus::PropertyValue> value) {
                    if (!self.beginReply(Primary)) return;
                    if (!value) return self.invalidate(Primary, value.error().code);
                    auto path = std::get<dbus::ObjectPath>(std::move(*value)).value;
                    if (path == "/") {
                        self.model.primary.reset();
                        self.reads[Primary].error.reset();
                        self.publish();
                        return;
                    }
                    auto endpoint = dbus::Endpoint{self.owner, path, activeInterface};
                    self.track(Primary, self.bus.getAll(endpoint, connectionSchema, deadline,
                        self.fenced([path = std::move(path)](State& service, auto props) {
                            if (!service.beginReply(Primary)) return;
                            auto mapped = props.and_then([&](const auto& map) { return connection(path, map); });
                            if (!mapped) return service.invalidate(Primary, mapped.error().code);
                            service.model.primary = std::move(*mapped);
                            service.reads[Primary].error.reset();
                            service.publish();
                        })));
                })));
            break;
        case Devices:
            fetchPaths(domain, {owner, root, nm}, "GetDevices", maxDevices, deadline);
            break;
        case AccessPoints:
            if (model.wirelessDevice) {
                fetchPaths(domain, {owner, *model.wirelessDevice, wireless}, "GetAllAccessPoints",
                           maxConnections, deadline);
            }
            break;
        case Saved:
            fetchPaths(domain, {owner, settingsPath, settings}, "ListConnections", maxConnections, deadline);
            break;
        case Active:
            model.wifiProfileActivityKnown = false;
            track(Active, bus.get({owner, root, nm}, "ActiveConnections", P::Paths, deadline,
                fenced([deadline](State& self, Result<dbus::PropertyValue> value) {
                    if (!self.beginReply(Active)) return;
                    if (!value) return self.invalidate(Active, value.error().code);
                    self.model.activeConnections = std::get<dbus::ObjectPaths>(std::move(*value));
                    self.activeProfiles.clear();
                    self.reads[Active].error.reset();
                    self.fetchActiveProfiles(0, deadline, true);
                })));
            publish();
            break;
        case DomainCount: break;
        }
    }

    void fetchPaths(Domain domain, dbus::Endpoint endpoint, const char* method, std::size_t limit,
                    core::MonoTime deadline) {
        track(domain, wire::Wire::call(bus, endpoint, method, deadline, {},
            wire::Wire::decode([limit](auto* msg) -> Result<dbus::ObjectPaths> {
                if (!wire::hasSignature(msg, "ao")) return invalidData();
                return wire::readPaths(msg, limit);
            }, fenced([domain, deadline](State& self, Result<dbus::ObjectPaths> paths) {
                if (!self.beginReply(domain)) return;
                if (!paths) return self.invalidate(domain, paths.error().code);
                switch (domain) {
                case Devices:
                    self.fetchRows<Devices>(std::move(*paths), deadline, {});
                    break;
                case AccessPoints:
                    if (paths->size() > maxAccessPoints) paths->resize(maxAccessPoints);
                    self.fetchRows<AccessPoints>(std::move(*paths), deadline, {});
                    break;
                case Saved:
                    self.model.savedConnections = std::move(*paths);
                    self.model.wifiProfiles.clear();
                    self.reads[Saved].error.reset();
                    self.fetchWifiProfiles(0, deadline);
                    self.publish();
                    break;
                default: break;
                }
            }))));
    }

    void correlateProfiles() {
        for (auto& profile : model.wifiProfiles) {
            const auto activeProfile = activeProfiles.find(profile.path);
            profile.activePath = activeProfile == activeProfiles.end() ? std::nullopt :
                std::optional<std::string>(activeProfile->second);
        }
    }

    void fetchWifiProfiles(std::size_t index, core::MonoTime deadline) {
        if (index >= model.savedConnections.size() || core::monoNow() >= deadline) {
            correlateProfiles();
            publish();
            return;
        }
        const auto path = model.savedConnections[index].value;
        track(Saved, wire::Wire::call(bus, {owner, path, settingsConnection}, "GetSettings", deadline, {},
            wire::Wire::decode(readWifiProfile, fenced([index, deadline, path](State& self, auto profile) {
                if (!self.beginReply(Saved)) return;
                if (profile && *profile) self.model.wifiProfiles.push_back({path, std::move(**profile), {}});
                self.fetchWifiProfiles(index + 1, deadline);
            }))));
    }

    void fetchActiveProfiles(std::size_t index, core::MonoTime deadline, bool complete) {
        if (index >= model.activeConnections.size() || core::monoNow() >= deadline) {
            model.wifiProfileActivityKnown = complete && index == model.activeConnections.size();
            correlateProfiles();
            publish();
            return;
        }
        const auto path = model.activeConnections[index].value;
        track(Active, bus.get({owner, path, activeInterface}, "Connection", P::Path, deadline,
            fenced([index, deadline, path, complete](State& self, Result<dbus::PropertyValue> profile) {
                if (!self.beginReply(Active)) return;
                auto saved = profile ? std::get<dbus::ObjectPath>(std::move(*profile)).value : "/";
                const bool resolved = saved != "/";
                if (resolved) {
                    self.activeProfiles.try_emplace(std::move(saved), path);
                }
                self.fetchActiveProfiles(index + 1, deadline, complete && resolved);
            })));
    }

    template<Domain domain>
    using Row = std::conditional_t<domain == Devices, NetworkDevice, WifiAccessPoint>;

    template<Domain domain>
    struct Batch {
        std::vector<Row<domain>> rows;
        std::size_t index = 0;
        std::optional<ErrorCode> error;
    };

    template<Domain domain>
    void fetchRows(dbus::ObjectPaths paths, core::MonoTime deadline, Batch<domain> batch) {
        constexpr bool devices = domain == Devices;
        if (batch.index == paths.size()) {
            reads[domain].error = batch.error;
            if constexpr (devices) {
                model.devices = std::move(batch.rows);
                selectWireless();
            } else model.accessPoints = std::move(batch.rows);
            publish();
            return;
        }

        const auto endpoint = dbus::Endpoint{owner, paths[batch.index].value,
                                            devices ? deviceInterface : apInterface};
        track(domain, bus.getAll(endpoint, devices ? deviceSchema : apSchema, deadline,
            fenced([paths = std::move(paths), deadline, batch = std::move(batch)](State& self, auto props) mutable {
                if (!self.beginReply(domain)) return;
                auto row = props.and_then([&](const auto& map) {
                    if constexpr (devices) return device(paths[batch.index].value, map);
                    else return accessPoint(paths[batch.index].value, map);
                });
                if (row) batch.rows.push_back(std::move(*row));
                else batch.error = row.error().code;
                ++batch.index;
                self.fetchRows<domain>(std::move(paths), deadline, std::move(batch));
            })));
    }

    Result<void> setWireless(bool enabled, core::MonoTime deadline, Completion completion) {
        if (!canAct(deadline, completion) || !model.manager || reads[Manager].request ||
            (enabled && (!model.manager->wirelessHardwareEnabled || !model.manager->networkingEnabled))) {
            return rejected();
        }
        return submit(bus.set({owner, root, nm}, "WirelessEnabled", enabled, deadline, actionReply()),
                      std::move(completion));
    }

    Result<void> activateSaved(std::string_view saved, std::string_view devicePath,
                               core::MonoTime deadline, Completion completion) {
        if (!canAct(deadline, completion) || !model.manager || !model.manager->networkingEnabled ||
            reads[Saved].request || reads[Devices].request || reads[Manager].request) return rejected();
        auto connection = std::ranges::find(model.savedConnections, saved, &dbus::ObjectPath::value);
        auto device = std::ranges::find(model.devices, devicePath, &NetworkDevice::path);
        if (connection == model.savedConnections.end() || device == model.devices.end() ||
            connection->value == "/" || device->path == "/") return rejected();
        auto request = wire::Wire::call(bus, {owner, root, nm}, "ActivateConnection", deadline,
            [&](auto* msg) {
                return sd_bus_message_append(msg, "ooo", connection->value.c_str(), device->path.c_str(), "/");
            }, wire::Wire::decode([](auto* msg) -> Result<void> {
                if (!wire::hasSignature(msg, "o")) return invalidData();
                auto path = wire::readPath(msg);
                if (!path || path->value == "/") return invalidData();
                return {};
            }, actionReply()));
        return submit(std::move(request), std::move(completion));
    }

    Result<void> deactivateActive(std::string_view activePath, core::MonoTime deadline, Completion completion) {
        if (!canAct(deadline, completion) || reads[Active].request) return rejected();
        auto connection = std::ranges::find(model.activeConnections, activePath, &dbus::ObjectPath::value);
        if (connection == model.activeConnections.end() || connection->value == "/") return rejected();
        auto request = wire::Wire::call(bus, {owner, root, nm}, "DeactivateConnection", deadline,
            [&](auto* msg) { return sd_bus_message_append(msg, "o", connection->value.c_str()); },
            wire::Wire::decode(emptyReply, actionReply()));
        return submit(std::move(request), std::move(completion));
    }

    Result<void> scan(core::MonoTime deadline, Completion completion) {
        if (!canAct(deadline, completion) || !model.manager || !model.manager->networkingEnabled ||
            !model.manager->wirelessEnabled || !model.manager->wirelessHardwareEnabled ||
            !model.wirelessDevice || reads[Manager].request || reads[Devices].request) return rejected();
        auto request = wire::Wire::call(bus, {owner, *model.wirelessDevice, wireless}, "RequestScan", deadline,
            [](auto* msg) { return sd_bus_message_append(msg, "a{sv}", 0); },
            wire::Wire::decode(emptyReply, actionReply()));
        return submit(std::move(request), std::move(completion));
    }

    std::array<Refresh, DomainCount> reads;
    std::map<std::string, std::string, std::less<>> activeProfiles;
};

NetworkService::NetworkService(dbus::BusConnection& bus) : state_(std::make_shared<State>(bus)) {}
NetworkService::~NetworkService() { shutdown(); }
core::ModuleDescriptor NetworkService::descriptor() const {
    return {"network", "1", {}, {}, {}, {}, {}, {"dbus-subscriptions"}};
}
Result<void> NetworkService::initialize() { return state_->initialize(); }
Result<void> NetworkService::activate() { auto self = state_; return self->activate(); }
void NetworkService::deactivate() noexcept { auto self = state_; self->deactivate(LifecycleOperation::Deactivate); }
void NetworkService::shutdown() noexcept {
    auto self = state_;
    self->closed = true;
    self->deactivate(LifecycleOperation::Shutdown);
}
const core::Observable<core::HealthReport>& NetworkService::health() const noexcept {
    return state_->healthUpdates.observable();
}
core::ResourceUsage NetworkService::resources() const noexcept { return state_->resources(); }
const core::Observable<NetworkState>& NetworkService::state() const noexcept { return state_->updates.observable(); }
Result<void> NetworkService::setWirelessEnabled(bool enabled, core::MonoTime deadline, Completion completion) {
    auto self = state_;
    return wire::submitAction([&] { return self->setWireless(enabled, deadline, std::move(completion)); });
}
Result<void> NetworkService::activateConnection(std::string_view saved, std::string_view devicePath,
                                               core::MonoTime deadline, Completion completion) {
    auto self = state_;
    return wire::submitAction([&] { return self->activateSaved(saved, devicePath, deadline, std::move(completion)); });
}
Result<void> NetworkService::deactivateConnection(std::string_view active, core::MonoTime deadline,
                                                 Completion completion) {
    auto self = state_;
    return wire::submitAction([&] { return self->deactivateActive(active, deadline, std::move(completion)); });
}
Result<void> NetworkService::requestScan(core::MonoTime deadline, Completion completion) {
    auto self = state_;
    return wire::submitAction([&] { return self->scan(deadline, std::move(completion)); });
}

} // namespace jgt::services
