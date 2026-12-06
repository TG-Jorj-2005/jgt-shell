#include "media_wire.hpp"

#include <bitset>
#include <set>

#include <jgt/core/subscription_hub.hpp>

namespace jgt::services {
namespace {

using namespace std::chrono_literals;
using namespace media_detail;
using core::Availability;
using core::LifecycleOperation;
using core::LifecycleState;

constexpr auto callTimeout = 3s;
constexpr auto pollInterval = 1s;
constexpr std::size_t maxBusNames = 4096;
constexpr std::size_t maxAliases = 32;
using Fields = std::bitset<static_cast<std::size_t>(Field::Count)>;

auto unavailable() noexcept {
    return fail(ErrorCode::MPRIS_001, "Media player unavailable");
}

auto refused() noexcept {
    return fail(ErrorCode::MPRIS_002, "Media action refused", {}, ErrorOutcome::NotApplied);
}

void complete(MediaService::Completion callback, Result<void> result) noexcept {
    if (!callback) return;
    try {
        callback(std::move(result));
    } catch (...) {
        // Action observers must not unwind through the service.
    }
}

template<class T>
std::optional<T> take(Value& value) {
    if (auto* typed = std::get_if<T>(&value)) return std::move(*typed);
    return {};
}

void setField(MediaPlayer& model, Field field, Value& value) {
    switch (field) {
    case Field::Identity: model.identity = take<std::string>(value); break;
    case Field::DesktopEntry: model.desktopEntry = take<std::string>(value); break;
    case Field::Playback: model.playback = take<PlaybackStatus>(value).value_or(PlaybackStatus::Unknown); break;
    case Field::Loop: model.loop = take<LoopStatus>(value); break;
    case Field::Shuffle: model.shuffle = take<bool>(value); break;
    case Field::Volume:
        model.volume = take<double>(value).transform([](double v) { return std::clamp(v, 0.0, 1.0); });
        break;
    case Field::Rate: model.rate = take<double>(value).value_or(1.0); break;
    case Field::CanPlay: model.canPlay = take<bool>(value).value_or(false); break;
    case Field::CanPause: model.canPause = take<bool>(value).value_or(false); break;
    case Field::CanNext: model.canGoNext = take<bool>(value).value_or(false); break;
    case Field::CanPrevious: model.canGoPrevious = take<bool>(value).value_or(false); break;
    case Field::CanSeek: model.canSeek = take<bool>(value).value_or(false); break;
    case Field::CanControl: model.canControl = take<bool>(value).value_or(false); break;
    case Field::Metadata: model.metadata = take<TrackMetadata>(value); break;
    case Field::Count: break;
    }
}

const std::optional<std::string>& trackId(const MediaPlayer& model) noexcept {
    static const std::optional<std::string> empty;
    return model.metadata ? model.metadata->trackId : empty;
}

const char* transportMethod(const MediaPlayer& model, MediaTransport action) noexcept {
    switch (action) {
    case MediaTransport::PlayPause:
        if (model.playback == PlaybackStatus::Playing) return model.canPause ? "PlayPause" : nullptr;
        return model.playback != PlaybackStatus::Unknown && model.canPlay ? "PlayPause" : nullptr;
    case MediaTransport::Play: return model.canPlay ? "Play" : nullptr;
    case MediaTransport::Pause: return model.canPause ? "Pause" : nullptr;
    case MediaTransport::Next: return model.canGoNext ? "Next" : nullptr;
    case MediaTransport::Previous: return model.canGoPrevious ? "Previous" : nullptr;
    }
    return nullptr;
}

Result<std::vector<std::string>> readNames(sd_bus_message* message) {
    if (!signature(message, "as") || sd_bus_message_enter_container(message, 'a', "s") <= 0) {
        return invalidData();
    }
    std::vector<std::string> names;
    std::size_t count = 0;
    int end;
    while ((end = sd_bus_message_at_end(message, 0)) == 0) {
        if (++count > maxBusNames) return invalidData();
        auto text = readText(message);
        if (!text || text->size() > 255) return invalidData();
        if (!text->starts_with(playerPrefix)) continue;
        std::string name(*text);
        if (validName(name)) names.push_back(std::move(name));
    }
    if (end < 0 || sd_bus_message_exit_container(message) < 0) return invalidData();
    std::ranges::sort(names, std::greater{});
    names.erase(std::unique(names.begin(), names.end()), names.end());
    return names;
}

} // namespace

std::optional<std::chrono::microseconds> MediaPlayer::positionAt(core::MonoTime now) const noexcept {
    return extrapolate(*this, now);
}

struct MediaService::State : std::enable_shared_from_this<State> {
    struct Sync {
        core::Subscription read;
        std::optional<ErrorCode> error;
        Fields changedDuringRead;
        bool refreshPending = false;
    };

    struct Record {
        explicit Record(std::string owner, std::uint64_t id) : instance(id), changed(id) {
            model.owner = std::move(owner);
        }

        Sync& sync(Domain domain) noexcept { return domains[static_cast<std::size_t>(domain)]; }
        SelectionRank rank() const noexcept { return {model.owner, model.playback, playingSince, changed}; }

        MediaPlayer model;
        std::set<std::string, std::less<>> aliases;
        std::array<Sync, 2> domains;
        Fields malformed;
        std::optional<core::MonoTime> lastPositionRead;
        std::optional<ErrorCode> positionError;
        std::uint64_t instance;
        std::uint64_t changed;
        std::uint64_t playingSince = 0;
    };

    using PositionTopic = std::pair<std::string, std::uint64_t>;
    using PositionHub = core::SubscriptionHub<PositionTopic, PositionUpdate>;

    struct Demand {
        std::shared_ptr<PositionHub::Emit> emit;
        core::Subscription timer;
        core::Subscription read;
    };

    explicit State(core::EventLoop& eventLoop, dbus::BusConnection& sessionBus)
        : loop(eventLoop), bus(sessionBus),
          positions([this](const PositionTopic& topic, PositionHub::Emit emit) {
              return startPosition(topic, std::move(emit));
          }) {}

    void publish(LifecycleOperation operation = LifecycleOperation::Run) noexcept {
        const auto revision = ++publication;
        try {
            MediaState state;
            const Record* selected = nullptr;
            core::HealthReport health{LifecycleState::Unavailable, discoveryError, operation};
            state.players.reserve(players.size());
            for (const auto& [owner, record] : players) {
                state.players.push_back(record.model);
                if (!selected || preferred(record.rank(), selected->rank())) selected = &record;
                for (const auto& domain : record.domains) {
                    if (domain.error) health.reason = domain.error;
                }
                if (record.positionError) health.reason = record.positionError;
            }
            if (std::ranges::any_of(players, [](const auto& item) { return item.second.malformed.any(); })) {
                health.reason = ErrorCode::DBUS_003;
            }
            if (selected) {
                state.availability = Availability::Available;
                state.activeOwner = selected->model.owner;
                health.state = health.reason ? LifecycleState::Degraded : LifecycleState::Ready;
            } else if (active && !connected) {
                const auto status = bus.status().snapshot().value;
                if (status) {
                    health.reason = status->reason;
                    health.recoveryAttempt = status->failures;
                    if (status->retrying) health.recovery = core::RecoveryOutcome::Deferred;
                }
            }

            const auto prior = modelUpdates.observable().snapshot().value;
            if (!prior || *prior != state) (void)modelUpdates.publish(std::move(state));
            if (publication != revision) return;
            const auto oldHealth = healthUpdates.observable().snapshot().value;
            if (!oldHealth || oldHealth->state != health.state || oldHealth->reason != health.reason ||
                oldHealth->operation != health.operation || oldHealth->recovery != health.recovery ||
                oldHealth->recoveryAttempt != health.recoveryAttempt) {
                (void)healthUpdates.publish(health);
            }
        } catch (const std::bad_alloc&) {
            (void)healthUpdates.publish({LifecycleState::Degraded, ErrorCode::CORE_003, operation});
        }
    }

    Result<void> activate() {
        if (active) return {};
        if (!initialized || closed) return unavailable();
        try {
            auto result = bus.status().subscribe([weak = weak_from_this()](const auto& status) {
                if (auto self = weak.lock()) self->linkChanged(status.value && status.value->ready);
            });
            if (!result) return std::unexpected(result.error());
            link = std::move(*result);
            active = true;
            const auto status = bus.status().snapshot().value;
            linkChanged(status && status->ready);
            return {};
        } catch (const std::bad_alloc&) {
            deactivate(LifecycleOperation::Deactivate);
            return fail(ErrorCode::CORE_003, "Could not activate media service");
        }
    }

    void reset(LifecycleOperation operation) noexcept {
        ++generation;
        installed = 0;
        for (auto& match : matches) match.cancel();
        discovery.cancel();
        lookupName.clear();
        names.clear();
        overflow = false;
        discoveryError.reset();
        players.clear();
        auto oldDemands = std::exchange(demands, {});
        auto canceled = takeAction();
        publish(operation);
        for (auto& [topic, demand] : oldDemands) notify(demand.emit, {});
        complete(std::move(canceled), unavailable());
    }

    void deactivate(LifecycleOperation operation) noexcept {
        if (!active) return;
        active = connected = false;
        link.cancel();
        reset(operation);
    }

    template<class Receive>
    void install(std::size_t index, const dbus::Endpoint& endpoint, const char* member, Receive receive) {
        auto result = bus.watchSignal(endpoint, member,
            [weak = weak_from_this(), epoch = generation, receive](auto message) {
                if (auto self = weak.lock(); self && self->generation == epoch && self->installed == 3 && message) {
                    (self.get()->*receive)(*message);
                }
            }, [weak = weak_from_this(), epoch = generation](auto outcome) {
                if (auto self = weak.lock(); self && self->generation == epoch) {
                    if (!outcome) {
                        self->discoveryError = outcome.error().code;
                        self->publish();
                    } else if (++self->installed == 3) {
                        self->scan();
                    }
                }
            });
        if (result) matches[index] = std::move(*result);
        else discoveryError = result.error().code;
    }

    void linkChanged(bool ready) {
        if (!active) return;
        if (connected == ready) {
            if (!ready) publish();
            return;
        }
        connected = ready;
        const auto nextGeneration = generation + 1;
        reset(LifecycleOperation::Run);
        if (!active || !connected || generation != nextGeneration) return;
        install(0, daemon, "NameOwnerChanged", &State::ownerChanged);
        install(1, {"", playerPath, properties}, "PropertiesChanged", &State::propertiesChanged);
        install(2, {"", playerPath, player}, "Seeked", &State::seeked);
        if (discoveryError) publish();
    }

    void scan() {
        if (discovery || installed != 3) return;
        overflow = false;
        auto request = bus.callMessage(daemon, "ListNames", {}, core::deadlineAfter(callTimeout),
            [weak = weak_from_this(), epoch = generation](auto result) {
                auto self = weak.lock();
                if (!self || self->generation != epoch) return;
                self->discovery.cancel();
                auto listed = result ? readNames(*result) : Result<std::vector<std::string>>(
                    std::unexpected(result.error()));
                if (!listed) {
                    self->discoveryError = listed.error().code;
                    self->publish();
                    return;
                }
                self->discoveryError.reset();
                self->names = std::move(*listed);
                self->lookupNext();
            });
        if (request) discovery = std::move(*request);
        else {
            discoveryError = request.error().code;
            publish();
        }
    }

    void lookupNext() {
        while (!names.empty()) {
            auto name = std::move(names.back());
            names.pop_back();
            if (std::ranges::any_of(players, [&](const auto& item) { return item.second.aliases.contains(name); })) {
                continue;
            }
            const std::array args{dbus::BasicValue(name)};
            const std::array types{dbus::BasicType::String};
            auto request = bus.call(daemon, "GetNameOwner", args, types, core::deadlineAfter(callTimeout),
                [weak = weak_from_this(), epoch = generation, name](auto result) {
                    auto self = weak.lock();
                    if (!self || self->generation != epoch) return;
                    self->discovery.cancel();
                    self->lookupName.clear();
                    if (result) {
                        auto owner = std::get<std::string>(std::move(result->front()));
                        if (validOwner(owner)) self->addPlayer(name, owner);
                        else self->discoveryError = ErrorCode::DBUS_003;
                    } else if (result.error().systemError != ESRCH && result.error().systemError != ENXIO) {
                        self->discoveryError = result.error().code;
                    }
                    if (self->generation == epoch) self->lookupNext();
                });
            if (request) {
                lookupName = std::move(name);
                discovery = std::move(*request);
                return;
            }
            discoveryError = request.error().code;
            break;
        }
        if (names.empty() && overflow && players.size() < maxPlayers) {
            scan();
            return;
        }
        publish();
    }

    void addPlayer(const std::string& name, const std::string& owner) {
        if (auto existing = players.find(owner); existing != players.end()) {
            if (existing->second.aliases.size() < maxAliases) existing->second.aliases.insert(name);
            return;
        }
        if (players.size() == maxPlayers) {
            overflow = true;
            return;
        }
        auto& record = players.try_emplace(owner, owner, ++sequence).first->second;
        record.aliases.insert(name);
        refresh(record, Domain::Root);
        refresh(record, Domain::Player);
    }

    void ownerChanged(sd_bus_message* message) {
        auto badSignal = [&] {
            discoveryError = ErrorCode::DBUS_003;
            publish();
        };
        if (!signature(message, "sss")) return badSignal();
        const auto nameText = readText(message);
        if (!nameText) return badSignal();
        if (!nameText->starts_with(playerPrefix)) return;
        const std::string name(*nameText);
        if (!validName(name)) return;
        const auto oldText = readText(message);
        const auto nextText = readText(message);
        if (!oldText || !nextText) return badSignal();
        const std::string previous(*oldText);
        const std::string next(*nextText);
        if ((!previous.empty() && !validOwner(previous)) || (!next.empty() && !validOwner(next))) {
            return badSignal();
        }

        const bool interrupted = name == lookupName;
        if (interrupted) {
            discovery.cancel();
            lookupName.clear();
        }
        bool removed = false;
        std::shared_ptr<PositionHub::Emit> emit;
        Completion canceled;
        if (auto old = players.find(previous); old != players.end()) {
            if (old->second.aliases.erase(name) != 0 && old->second.aliases.empty()) {
                auto removedDemand = demands.extract(PositionTopic{previous, old->second.instance});
                if (!removedDemand.empty()) emit = std::move(removedDemand.mapped().emit);
                players.erase(old);
                removed = true;
                if (previous == actionOwner) canceled = takeAction();
            }
        }
        if (!next.empty()) addPlayer(name, next);
        if (interrupted || (removed && !names.empty() && !discovery)) lookupNext();
        else if (removed && overflow && !discovery && players.size() < maxPlayers) scan();
        publish();
        notify(std::move(emit), {});
        complete(std::move(canceled), unavailable());
    }

    static const char* interfaceFor(Domain domain) noexcept {
        return domain == Domain::Root ? root : player;
    }

    void refresh(Record& record, Domain domain) {
        auto& sync = record.sync(domain);
        if (sync.read) {
            sync.refreshPending = true;
            return;
        }
        auto request = bus.callMessage({record.model.owner, playerPath, properties}, "GetAll",
            [iface = interfaceFor(domain)](auto* message) { return sd_bus_message_append(message, "s", iface); },
            core::deadlineAfter(callTimeout),
            [weak = weak_from_this(), topic = topicFor(record), domain](auto result) {
                auto self = weak.lock();
                if (!self) return;
                auto* current = self->find(topic);
                if (!current) return;
                auto& currentSync = current->sync(domain);
                currentSync.read.cancel();
                const auto changed = std::exchange(currentSync.changedDuringRead, {});
                const auto refreshPending = std::exchange(currentSync.refreshPending, false);
                auto patch = [&]() -> Result<Patch> {
                    if (!result) return std::unexpected(result.error());
                    if (!signature(*result, "a{sv}")) return invalidData();
                    return readProperties(*result, domain);
                }();
                self->apply(topic, domain, std::move(patch), true, refreshPending, changed);
            });
        if (request) sync.read = std::move(*request);
        else sync.error = request.error().code;
    }

    void propertiesChanged(sd_bus_message* message) {
        auto located = players.find(sd_bus_message_get_sender(message));
        if (located == players.end()) return;
        auto& record = located->second;
        const auto topic = topicFor(record);
        const bool validSignature = signature(message, "sa{sv}as");
        // An unreadable interface cannot safely be attributed to either domain.
        const auto iface = readText(message);
        if (!iface) {
            discoveryError = ErrorCode::DBUS_003;
            publish();
            return;
        }
        if (*iface != root && *iface != player) return;
        const auto domain = *iface == root ? Domain::Root : Domain::Player;
        auto& sync = record.sync(domain);
        if (!validSignature) {
            apply(topic, domain, invalidData(), true, false);
            return;
        }

        auto patch = readProperties(message, domain);
        if (!patch) {
            apply(topic, domain, std::move(patch), true, false);
            return;
        }
        auto invalidated = readInvalidated(message, domain, *patch);
        if (!invalidated) {
            apply(topic, domain, invalidData(), true, false);
            return;
        }
        if (patch->empty()) return;
        if (sync.read) {
            for (const auto& [field, value] : *patch) sync.changedDuringRead.set(static_cast<std::size_t>(field));
        }
        apply(topic, domain, std::move(patch), false, *invalidated);
    }

    void apply(const PositionTopic& topic, Domain domain, Result<Patch> patch, bool full, bool refreshNeeded,
               Fields changedDuringRead = {}) {
        auto* record = find(topic);
        if (!record) return;
        auto& model = record->model;
        auto& sync = record->sync(domain);
        const auto before = model;
        if (!patch) {
            sync.read.cancel();
            sync.changedDuringRead.reset();
            sync.refreshPending = false;
            sync.error = patch.error().code;
        } else if (full) {
            sync.error.reset();
        }

        for (const auto& property : fields) {
            const auto field = static_cast<std::size_t>(property.field);
            // A signal received during GetAll takes precedence for the fields it changed.
            if (property.domain != domain || changedDuringRead.test(field)) continue;
            auto item = patch ? patch->find(property.field) : Patch::iterator{};
            const bool found = patch && item != patch->end();
            if (!found && !full) continue;
            auto change = found ? std::move(item->second) : Change{};
            setField(model, property.field, change.value);
            record->malformed.set(field, change.malformed);
        }

        if (before != model) record->changed = ++sequence;
        if (before.playback != model.playback && model.playback == PlaybackStatus::Playing) {
            record->playingSince = record->changed;
        }
        const bool trackChanged = trackId(before) != trackId(model) ||
                                  (!trackId(model) && before.metadata != model.metadata);
        if (trackChanged || model.playback == PlaybackStatus::Unknown ||
            (model.playback == PlaybackStatus::Stopped && before.playback != model.playback)) {
            model.position.reset();
        } else if (before.playback != model.playback || before.rate != model.rate) {
            const auto now = core::monoNow();
            if (const auto value = before.positionAt(now)) model.position = MediaPosition{*value, now};
        }
        const bool positionContextChanged = trackChanged || before.playback != model.playback ||
                                            before.rate != model.rate;
        if (positionContextChanged) {
            if (auto demand = demands.find(topic); demand != demands.end()) demand->second.read.cancel();
        }
        if (refreshNeeded) refresh(*record, domain);
        const auto position = model.position;
        const auto emit = before.position != position ? emitter(topic) : nullptr;
        publish();
        if (emit && emitter(topic) == emit) notify(emit, position);
    }

    PositionTopic topicFor(const Record& record) const { return {record.model.owner, record.instance}; }

    Record* find(const PositionTopic& topic) noexcept {
        auto found = players.find(topic.first);
        return found != players.end() && found->second.instance == topic.second ? &found->second : nullptr;
    }

    std::shared_ptr<PositionHub::Emit> emitter(const PositionTopic& topic) const {
        auto found = demands.find(topic);
        return found == demands.end() ? nullptr : found->second.emit;
    }

    static void notify(std::shared_ptr<PositionHub::Emit> emit, PositionUpdate value) noexcept {
        if (emit) (void)(*emit)(value);
    }

    Result<core::Subscription> startPosition(const PositionTopic& topic, PositionHub::Emit emit) {
        auto* record = find(topic);
        if (!record) return unavailable();
        core::Subscription handle([weak = weak_from_this(), topic]() noexcept {
            if (auto self = weak.lock()) self->demands.erase(topic);
        });
        auto observer = std::make_shared<PositionHub::Emit>(std::move(emit));
        demands.try_emplace(topic, Demand{observer, {}, {}});
        auto result = armPosition(topic, *record);
        if (!result) return std::unexpected(result.error());
        notify(std::move(observer), record->model.position);
        return handle;
    }

    Result<void> armPosition(const PositionTopic& topic, const Record& record) {
        auto& demand = demands.at(topic);
        const auto when = record.lastPositionRead ? *record.lastPositionRead + pollInterval : core::monoNow();
        auto timer = loop.at(when, [weak = weak_from_this(), topic] {
            if (auto self = weak.lock()) self->pollPosition(topic);
        });
        if (!timer) return std::unexpected(timer.error());
        demand.timer = std::move(*timer);
        return {};
    }

    void pollPosition(const PositionTopic& topic) {
        auto* record = find(topic);
        auto demand = demands.find(topic);
        if (!record || demand == demands.end()) return;
        demand->second.timer.cancel();
        record->lastPositionRead = core::monoNow();
        if (!demand->second.read) {
            auto request = bus.get({topic.first, playerPath, player}, "Position", dbus::PropertyType::Int64,
                core::deadlineAfter(callTimeout), [weak = weak_from_this(), topic](auto result) {
                    auto self = weak.lock();
                    if (!self) return;
                    auto pending = self->demands.find(topic);
                    if (pending == self->demands.end()) return;
                    pending->second.read.cancel();
                    if (!result) self->setPosition(topic, std::unexpected(result.error()), false);
                    else self->setPosition(topic, std::get<std::int64_t>(*result), false);
                });
            if (request) demand->second.read = std::move(*request);
            else record->positionError = request.error().code;
        }
        if (auto timer = armPosition(topic, *record); !timer) record->positionError = timer.error().code;
        if (record->positionError) publish();
    }

    void seeked(sd_bus_message* message) {
        auto located = players.find(sd_bus_message_get_sender(message));
        if (located == players.end()) return;
        const auto topic = topicFor(located->second);
        std::int64_t position{};
        if (!signature(message, "x") || sd_bus_message_read_basic(message, 'x', &position) <= 0) {
            setPosition(topic, invalidData(), true);
        } else {
            setPosition(topic, position, true);
        }
    }

    void setPosition(const PositionTopic& topic, Result<std::int64_t> position, bool fromSignal) {
        auto* record = find(topic);
        if (!record) return;
        if (fromSignal) {
            if (auto demand = demands.find(topic); demand != demands.end()) demand->second.read.cancel();
        }
        if (position && *position >= 0) {
            auto value = std::chrono::microseconds(*position);
            if (record->model.metadata && record->model.metadata->length) {
                value = std::min(value, *record->model.metadata->length);
            }
            record->model.position = MediaPosition{value, core::monoNow()};
            record->positionError.reset();
            if (fromSignal) record->changed = ++sequence;
        } else {
            record->model.position.reset();
            record->positionError = position ? ErrorCode::DBUS_003 : position.error().code;
        }
        const auto value = record->model.position;
        const auto emit = emitter(topic);
        publish();
        if (emit && emitter(topic) == emit) notify(emit, value);
    }

    Completion takeAction() noexcept {
        action.cancel();
        actionOwner.clear();
        return std::exchange(actionCompletion, {});
    }

    Result<void> dispatch(std::string_view owner, const MediaAction& command,
                          core::MonoTime deadline, Completion completion) {
        const auto current = players.find(owner);
        if (!active || !connected || current == players.end()) return unavailable();
        const auto& model = current->second.model;
        if (!completion || actionCompletion || deadline <= core::monoNow() || !model.canControl) return refused();

        const dbus::Endpoint endpoint{model.owner, playerPath, player};
        std::string destination(model.owner);
        auto onComplete = [weak = weak_from_this()](Result<void> result) {
            if (auto self = weak.lock()) complete(self->takeAction(), std::move(result));
        };

        Result<core::Subscription> request = refused();
        if (const auto* volume = std::get_if<MediaSetVolume>(&command)) {
            if (!model.volume || !std::isfinite(volume->volume)) return refused();
            request = bus.set(endpoint, "Volume", std::clamp(volume->volume, 0.0, 1.0),
                              deadline, std::move(onComplete));
        } else {
            const char* method = nullptr;
            dbus::BusConnection::Encode encode;
            if (const auto* transport = std::get_if<MediaTransport>(&command)) {
                method = transportMethod(model, *transport);
            } else if (const auto* seek = std::get_if<MediaSeek>(&command); seek && model.canSeek) {
                method = "Seek";
                encode = [offset = seek->offset.count()](auto* message) {
                    return sd_bus_message_append(message, "x", static_cast<std::int64_t>(offset));
                };
            } else if (const auto* position = std::get_if<MediaSetPosition>(&command); position && model.canSeek) {
                if (!trackId(model) || position->trackId.size() > maxText ||
                    position->trackId != *trackId(model) ||
                    position->trackId == "/org/mpris/MediaPlayer2/TrackList/NoTrack" ||
                    position->position < 0us ||
                    (model.metadata->length && position->position >= *model.metadata->length)) return refused();
                method = "SetPosition";
                encode = [position](auto* message) {
                    return sd_bus_message_append(message, "ox", position->trackId.c_str(),
                                                 static_cast<std::int64_t>(position->position.count()));
                };
            }
            if (!method) return refused();
            request = bus.callMessage(endpoint, method, std::move(encode), deadline,
                [onComplete = std::move(onComplete)](auto result) mutable {
                    if (!result) onComplete(std::unexpected(result.error()));
                    else if (!signature(*result, "")) onComplete(invalidData());
                    else onComplete({});
                });
        }

        if (!request) return std::unexpected(request.error());
        action = std::move(*request);
        actionOwner = std::move(destination);
        actionCompletion = std::move(completion);
        return {};
    }

    core::EventLoop& loop;
    dbus::BusConnection& bus;
    core::Publisher<MediaState> modelUpdates;
    core::Publisher<core::HealthReport> healthUpdates;
    std::map<std::string, Record, std::less<>> players;
    std::map<PositionTopic, Demand> demands;
    PositionHub positions;
    core::Subscription link;
    std::array<core::Subscription, 3> matches;
    core::Subscription discovery;
    std::vector<std::string> names;
    std::string lookupName;
    std::optional<ErrorCode> discoveryError;
    core::Subscription action;
    std::string actionOwner;
    Completion actionCompletion;
    std::uint64_t generation = 0;
    std::uint64_t publication = 0;
    std::uint64_t sequence = 0;
    unsigned installed = 0;
    bool initialized = false;
    bool closed = false;
    bool active = false;
    bool connected = false;
    bool overflow = false;
};

MediaService::MediaService(core::EventLoop& loop, dbus::BusConnection& bus)
    : state_(std::make_shared<State>(loop, bus)) {}

MediaService::~MediaService() { shutdown(); }

core::ModuleDescriptor MediaService::descriptor() const {
    return {.id = "media", .version = "1", .configSchemaId = {},
            .requiredDependencies = {}, .optionalDependencies = {}, .requiredCapabilities = {},
            .optionalCapabilities = {}, .ownedResourceClasses = {"dbus-subscriptions", "timers"}};
}

Result<void> MediaService::initialize() {
    if (state_->closed) return unavailable();
    state_->initialized = true;
    return {};
}

Result<void> MediaService::activate() { auto self = state_; return self->activate(); }

void MediaService::deactivate() noexcept {
    auto self = state_;
    self->deactivate(LifecycleOperation::Deactivate);
}

void MediaService::shutdown() noexcept {
    auto self = state_;
    self->closed = true;
    self->deactivate(LifecycleOperation::Shutdown);
}

const core::Observable<core::HealthReport>& MediaService::health() const noexcept {
    return state_->healthUpdates.observable();
}

core::ResourceUsage MediaService::resources() const noexcept {
    std::uint64_t count = state_->link ? 1 : 0;
    for (const auto& match : state_->matches) if (match) ++count;
    if (state_->discovery) ++count;
    if (state_->action) ++count;
    for (const auto& [owner, record] : state_->players) {
        for (const auto& domain : record.domains) if (domain.read) ++count;
    }
    for (const auto& [topic, demand] : state_->demands) {
        if (demand.timer) ++count;
        if (demand.read) ++count;
    }
    return {.fds = state_->active ? state_->bus.fdCount() : 0, .subscriptions = count};
}

const core::Observable<MediaState>& MediaService::state() const noexcept {
    return state_->modelUpdates.observable();
}

Result<core::Subscription> MediaService::subscribePosition(std::string_view owner,
    core::Observable<PositionUpdate>::Callback callback) {
    auto self = state_;
    const auto found = self->players.find(owner);
    if (found == self->players.end()) return unavailable();
    try {
        const auto topic = self->topicFor(found->second);
        return self->positions.subscribe(topic, std::move(callback));
    } catch (const std::bad_alloc&) {
        return fail(ErrorCode::CORE_003, "Could not subscribe to media position");
    }
}

Result<void> MediaService::dispatch(std::string_view owner, const MediaAction& action,
                                   core::MonoTime deadline, Completion completion) {
    auto self = state_;
    try {
        return self->dispatch(owner, action, deadline, std::move(completion));
    } catch (const std::bad_alloc&) {
        return fail(ErrorCode::CORE_003, "Could not submit media action");
    }
}

} // namespace jgt::services
