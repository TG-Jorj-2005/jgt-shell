#include <jgt/diagnostics/health.hpp>

namespace jgt::diagnostics {
namespace {

HealthReport reportFrom(const core::Revision<HealthReport>& revision) {
    if (revision.value) {
        return *revision.value;
    }
    HealthReport report;
    if (revision.availability == core::Availability::Unavailable) {
        report.state = HealthState::Unavailable;
    }
    return report;
}

} // namespace

struct HealthRegistry::State {
    HealthSnapshot snapshot;
    core::Publisher<HealthSnapshot> publisher;

    Result<void> publish() {
        try {
            return publisher.publish(snapshot);
        } catch (const std::bad_alloc&) {
            return fail(ErrorCode::CORE_003, "Could not publish health snapshot");
        }
    }
};

HealthRegistry::HealthRegistry() : state_(std::make_shared<State>()) {
    (void)state_->publish();
}

Result<core::Subscription> HealthRegistry::track(
    ModuleId module, const core::Observable<HealthReport>& source) {
    auto state = state_;
    if (module >= ModuleId::Count || state->snapshot.contains(module)) {
        return fail(ErrorCode::CORE_003, "Invalid or duplicate tracked module");
    }
    try {
        auto weak = std::weak_ptr(state);
        auto tracked = source.subscribe([weak, module](const core::Revision<HealthReport>& revision) {
            if (auto owner = weak.lock()) {
                if (auto entry = owner->snapshot.find(module); entry != owner->snapshot.end()) {
                    entry->second = reportFrom(revision);
                    (void)owner->publish();
                }
            }
        });
        if (!tracked) {
            return std::unexpected(tracked.error());
        }
        auto inserted = std::make_shared<bool>(false);
        core::Subscription tracking(
            [weak, module, inserted, subscription = std::move(*tracked)]() mutable noexcept {
                subscription.cancel();
                if (auto owner = weak.lock(); owner && *inserted) {
                    owner->snapshot.erase(module);
                    (void)owner->publish();
                }
            });
        state->snapshot.emplace(module, reportFrom(source.snapshot()));
        *inserted = true;
        if (auto result = state->publish(); !result) {
            return std::unexpected(result.error());
        }
        return tracking;
    } catch (const std::bad_alloc&) {
        return fail(ErrorCode::CORE_003, "Could not track module health");
    }
}

const core::Observable<HealthSnapshot>& HealthRegistry::changes() const noexcept {
    return state_->publisher.observable();
}

} // namespace jgt::diagnostics
