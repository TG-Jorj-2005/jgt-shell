#include "power_values.hpp"

#include <array>

namespace jgt::services {
namespace {

using namespace std::chrono_literals;
using core::Availability;
using core::LifecycleOperation;
using core::LifecycleState;
using dbus::PropertyType;

constexpr auto callTimeout = 3s;
constexpr const char* upower = "org.freedesktop.UPower";
constexpr const char* device = "org.freedesktop.UPower.Device";
constexpr const char* modern = "org.freedesktop.UPower.PowerProfiles";
constexpr const char* legacy = "net.hadess.PowerProfiles";

const dbus::PropertySchema upowerSchema{{"OnBattery", PropertyType::Boolean}};
const dbus::PropertySchema batterySchema{
    {"IsPresent", PropertyType::Boolean}, {"Type", PropertyType::UInt32},
    {"State", PropertyType::UInt32}, {"Percentage", PropertyType::Double},
    {"TimeToEmpty", PropertyType::Int64}, {"TimeToFull", PropertyType::Int64},
};
const dbus::PropertySchema profilesSchema{
    {"ActiveProfile", PropertyType::String}, {"Profiles", PropertyType::Profiles},
};

auto unavailable() noexcept {
    return fail(ErrorCode::DBUS_004, "Power provider unavailable");
}

void complete(PowerService::Completion completion, Result<void> result) noexcept {
    if (!completion) return;
    try {
        completion(std::move(result));
    } catch (...) {
        // Action observers cannot unwind through module or bus callbacks.
    }
}

} // namespace

struct PowerService::State : std::enable_shared_from_this<State> {
    enum Field { UPower, Battery, Profiles };
    enum Provider { UPowerProvider, ModernProvider, LegacyProvider };

    struct Object {
        explicit Object(const dbus::PropertySchema& properties) : schema(properties) {}

        void reset() noexcept {
            ++generation;
            match.cancel();
            read.cancel();
            endpoint = {};
            values.clear();
            error.reset();
            synced = installed = pending = dirty = false;
        }

        const dbus::PropertySchema& schema;
        dbus::Endpoint endpoint;
        dbus::PropertyMap values;
        std::optional<ErrorCode> error;
        core::Subscription match;
        core::Subscription read;
        std::uint64_t generation = 0;
        bool installed = false;
        bool pending = false;
        bool dirty = false;
        bool synced = false;
    };

    struct Owner {
        std::optional<std::string> name;
        std::optional<ErrorCode> error;
        core::Subscription subscription;
    };

    explicit State(dbus::BusConnection& systemBus) : bus(systemBus) {}

    PowerState snapshot() const {
        PowerState model;
        if (objects[UPower].synced) {
            model.onBattery = *detail::property<bool>(objects[UPower].values, "OnBattery");
            model.upowerAvailability = Availability::Available;
        }
        if (objects[Battery].synced) {
            model.battery = *detail::battery(objects[Battery].values);
            model.upowerAvailability = Availability::Available;
        }
        if (objects[Profiles].synced) {
            const auto& values = objects[Profiles].values;
            model.profiles = *detail::property<std::vector<std::string>>(values, "Profiles");
            const auto& activeProfile = *detail::property<std::string>(values, "ActiveProfile");
            if (!activeProfile.empty()) model.activeProfile = activeProfile;
            model.profilesAvailability = Availability::Available;
        }
        return model;
    }

    void publish(LifecycleOperation operation = LifecycleOperation::Run) noexcept {
        const auto revision = ++publication;
        try {
            auto model = snapshot();
            const auto previous = modelUpdates.observable().snapshot().value;
            const bool available = model.upowerAvailability == Availability::Available ||
                                   model.profilesAvailability == Availability::Available;
            if (!previous || model != *previous) (void)modelUpdates.publish(std::move(model));
            if (publication != revision) return;

            core::HealthReport report;
            report.operation = operation;
            report.state = LifecycleState::Unavailable;
            if (active && !connected) {
                const auto busStatus = bus.status().snapshot().value;
                if (busStatus) {
                    report.reason = busStatus->reason;
                    report.recoveryAttempt = busStatus->failures;
                    if (busStatus->failures) report.recovery = busStatus->retrying
                        ? core::RecoveryOutcome::Deferred : core::RecoveryOutcome::Failed;
                }
            } else if (active) {
                for (const auto& owner : owners) {
                    if (owner.error) report.reason = owner.error;
                }
                for (const auto& object : objects) {
                    if (object.error) report.reason = object.error;
                }
                if (available) report.state = LifecycleState::Ready;
                else if (report.reason) report.state = LifecycleState::Degraded;
            }
            const auto old = healthUpdates.observable().snapshot().value;
            if (!old || old->state != report.state || old->operation != report.operation ||
                old->reason != report.reason || old->recovery != report.recovery ||
                old->recoveryAttempt != report.recoveryAttempt) {
                (void)healthUpdates.publish(report);
            }
        } catch (const std::bad_alloc&) {
            (void)healthUpdates.publish({LifecycleState::Degraded, ErrorCode::CORE_003, operation});
        }
    }

    Completion resetProviders() noexcept {
        for (auto& owner : owners) owner = {};
        for (auto& object : objects) object.reset();
        selected.reset();
        action.cancel();
        return std::exchange(actionCompletion, {});
    }

    void linkChanged(bool ready) {
        if (!active) return;
        if (!ready || !connected) {
            connected = ready;
            const auto campaign = ++generation;
            auto canceled = resetProviders();
            publish();
            complete(std::move(canceled), fail(ErrorCode::DBUS_001, "D-Bus connection unavailable"));
            if (!active || !connected || campaign != generation) return;

            const std::array names{upower, modern, legacy};
            for (std::size_t i = 0; i < names.size(); ++i) {
                auto subscription = bus.watchOwner(names[i], core::deadlineAfter(callTimeout),
                    [weak = weak_from_this(), campaign, provider = static_cast<Provider>(i)](auto result) {
                        if (auto self = weak.lock(); self && campaign == self->generation) {
                            self->ownerChanged(provider, std::move(result));
                        }
                    });
                if (subscription) owners[i].subscription = std::move(*subscription);
                else owners[i].error = subscription.error().code;
            }
            publish();
        }
    }

    void ownerChanged(Provider provider, Result<std::string> owner) {
        auto& current = owners[provider];
        if (!owner) {
            current.error = owner.error().code;
            publish();
            return;
        }
        current.error.reset();
        current.name = std::move(*owner);
        const auto campaign = generation;

        if (provider == UPowerProvider) {
            objects[UPower].reset();
            objects[Battery].reset();
            publish();
            if (campaign != generation || current.name->empty()) return;
            bind(UPower, {*current.name, "/org/freedesktop/UPower", upower});
            bind(Battery, {*current.name, "/org/freedesktop/UPower/devices/DisplayDevice", device});
        } else {
            auto next = preferredProvider();
            if (selected == next && (!next || objects[Profiles].endpoint.destination == *owners[*next].name)) {
                publish();
                return;
            }
            selected = next;
            objects[Profiles].reset();
            action.cancel();
            auto canceled = std::exchange(actionCompletion, {});
            publish();
            complete(std::move(canceled), unavailable());
            if (campaign != generation || !next) return;
            const bool preferred = *next == ModernProvider;
            bind(Profiles, {*owners[*next].name, preferred ? "/org/freedesktop/UPower/PowerProfiles"
                                                           : "/net/hadess/PowerProfiles",
                            preferred ? modern : legacy});
        }
        publish();
    }

    std::optional<Provider> preferredProvider() const noexcept {
        const auto& preferred = owners[ModernProvider].name;
        const auto& fallback = owners[LegacyProvider].name;
        if (preferred && !preferred->empty()) return ModernProvider;
        if (preferred && fallback && !fallback->empty()) return LegacyProvider;
        return {};
    }

    void bind(Field field, dbus::Endpoint endpoint) {
        auto& object = objects[field];
        object.endpoint = std::move(endpoint);
        const auto epoch = object.generation;
        auto match = bus.watchProperties(object.endpoint, object.schema,
            [weak = weak_from_this(), field, epoch](auto changes) {
                if (auto self = weak.lock(); self && self->objects[field].generation == epoch) {
                    self->changed(field, std::move(changes));
                }
            },
            [weak = weak_from_this(), field, epoch](auto installed) {
                if (auto self = weak.lock(); self && self->objects[field].generation == epoch) {
                    auto& watched = self->objects[field];
                    if (installed) {
                        watched.installed = true;
                        self->refresh(field);
                    } else {
                        watched.match.cancel();
                        watched.error = installed.error().code;
                        self->publish();
                    }
                }
            });
        if (match) object.match = std::move(*match);
        else object.error = match.error().code;
    }

    void refresh(Field field) {
        auto& object = objects[field];
        if (!object.installed) return;
        if (object.pending) {
            object.dirty = true;
            return;
        }
        const auto epoch = object.generation;
        auto request = bus.getAll(object.endpoint, object.schema, core::deadlineAfter(callTimeout),
            [weak = weak_from_this(), field, epoch](auto values) {
                if (auto self = weak.lock(); self && self->objects[field].generation == epoch) {
                    auto& read = self->objects[field];
                    read.read.cancel();
                    read.pending = false;
                    if (std::exchange(read.dirty, false)) {
                        self->refresh(field);
                        return;
                    }
                    if (values) {
                        read.values = std::move(*values);
                        self->validate(field);
                    } else {
                        read.error = values.error().code;
                        read.synced = false;
                    }
                    self->publish();
                }
            });
        if (request) {
            object.pending = true;
            object.read = std::move(*request);
        } else {
            object.error = request.error().code;
            object.synced = false;
            publish();
        }
    }

    void validate(Field field) noexcept {
        auto& object = objects[field];
        switch (field) {
        case UPower: object.synced = detail::property<bool>(object.values, "OnBattery"); break;
        case Battery: object.synced = detail::battery(object.values).has_value(); break;
        case Profiles: object.synced = detail::validProfileState(object.values); break;
        }
        if (object.synced) object.error.reset();
        else object.error = ErrorCode::DBUS_003;
    }

    void changed(Field field, Result<dbus::PropertyChanges> changes) {
        auto& object = objects[field];
        if (!changes) {
            object.read.cancel();
            object.pending = object.dirty = false;
            object.values.clear();
            object.error = changes.error().code;
            object.synced = false;
            publish();
            return;
        }
        if (changes->changed.empty() && changes->invalidated.empty()) return;
        if (object.pending) object.dirty = true;
        // Transfer map nodes, so applying a validated update cannot allocate partway.
        while (!changes->changed.empty()) {
            auto update = changes->changed.extract(changes->changed.begin());
            object.values.erase(update.key());
            object.values.insert(std::move(update));
        }
        for (const auto& key : changes->invalidated) object.values.erase(key);
        if (!object.pending && (!object.synced || !changes->invalidated.empty())) {
            object.synced = false;
            refresh(field);
        } else if (!object.values.empty() || !changes->invalidated.empty()) {
            validate(field);
        }
        publish();
    }

    Result<void> activate() {
        if (active) return {};
        if (!initialized || closed) return unavailable();

        try {
            auto subscription = bus.status().subscribe([weak = weak_from_this()](const auto& status) {
                if (auto self = weak.lock()) self->linkChanged(status.value && status.value->ready);
            });
            if (!subscription) return std::unexpected(subscription.error());
            link = std::move(*subscription);
            active = true;
            const auto current = bus.status().snapshot().value;
            linkChanged(current && current->ready);
            return {};
        } catch (const std::bad_alloc&) {
            deactivate(LifecycleOperation::Deactivate);
            return fail(ErrorCode::CORE_003, "Could not activate power service");
        }
    }

    void deactivate(LifecycleOperation operation) noexcept {
        if (!active) return;
        ++generation;
        active = connected = false;
        link.cancel();
        auto canceled = resetProviders();
        publish(operation);
        complete(std::move(canceled), unavailable());
    }

    Result<void> setProfile(std::string_view name, Completion completion) {
        const auto& profiles = objects[Profiles];
        if (!active || !profiles.synced) return unavailable();
        if (!completion) return fail(ErrorCode::DBUS_004, "Missing power action completion");
        if (actionCompletion) return fail(ErrorCode::DBUS_004, "A power action is pending");
        if (!dbus::detail::hasProfile(*detail::property<std::vector<std::string>>(profiles.values, "Profiles"), name)) {
            return fail(ErrorCode::DBUS_004, "Power profile is not advertised", {}, ErrorOutcome::NotApplied);
        }

        try {
            auto pending = bus.set(profiles.endpoint, "ActiveProfile", std::string(name),
                core::deadlineAfter(callTimeout), [weak = weak_from_this(), epoch = profiles.generation](auto outcome) {
                    if (auto self = weak.lock(); self && self->objects[Profiles].generation == epoch) {
                        self->action.cancel();
                        auto observer = std::exchange(self->actionCompletion, {});
                        if (outcome) self->refresh(Profiles);
                        complete(std::move(observer), std::move(outcome));
                    }
                });
            if (!pending) return std::unexpected(pending.error());
            action = std::move(*pending);
            actionCompletion = std::move(completion);
            return {};
        } catch (const std::bad_alloc&) {
            return fail(ErrorCode::CORE_003, "Could not submit power action");
        }
    }

    dbus::BusConnection& bus;
    core::Publisher<PowerState> modelUpdates;
    core::Publisher<core::HealthReport> healthUpdates;
    core::Subscription link;
    std::array<Owner, 3> owners;
    std::array<Object, 3> objects{Object(upowerSchema), Object(batterySchema), Object(profilesSchema)};
    std::optional<Provider> selected;
    core::Subscription action;
    Completion actionCompletion;
    std::uint64_t generation = 0;
    std::uint64_t publication = 0;
    bool initialized = false;
    bool closed = false;
    bool active = false;
    bool connected = false;
};

PowerService::PowerService(dbus::BusConnection& bus) : state_(std::make_shared<State>(bus)) {}

PowerService::~PowerService() { shutdown(); }

core::ModuleDescriptor PowerService::descriptor() const {
    return {.id = "power", .version = "1", .configSchemaId = {},
            .requiredDependencies = {}, .optionalDependencies = {}, .requiredCapabilities = {},
            .optionalCapabilities = {}, .ownedResourceClasses = {"dbus-subscriptions"}};
}

Result<void> PowerService::initialize() {
    if (state_->closed) return unavailable();
    state_->initialized = true;
    return {};
}

Result<void> PowerService::activate() { auto self = state_; return self->activate(); }

void PowerService::deactivate() noexcept { auto self = state_; self->deactivate(LifecycleOperation::Deactivate); }

void PowerService::shutdown() noexcept {
    auto self = state_;
    self->closed = true;
    self->deactivate(LifecycleOperation::Shutdown);
}

const core::Observable<core::HealthReport>& PowerService::health() const noexcept {
    return state_->healthUpdates.observable();
}

core::ResourceUsage PowerService::resources() const noexcept {
    std::uint64_t count = state_->link ? 1 : 0;
    for (const auto& owner : state_->owners) if (owner.subscription) ++count;
    for (const auto& object : state_->objects) if (object.match) ++count;
    return {.fds = state_->active ? state_->bus.fdCount() : 0, .subscriptions = count};
}

const core::Observable<PowerState>& PowerService::state() const noexcept {
    return state_->modelUpdates.observable();
}

Result<void> PowerService::setProfile(std::string_view name, Completion completion) {
    auto self = state_;
    return self->setProfile(name, std::move(completion));
}

} // namespace jgt::services
