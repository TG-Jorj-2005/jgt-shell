#include <iostream>
#include <optional>

#include <jgt/os/event_loop.hpp>
#include <jgt/services/notifications.hpp>

using namespace std::chrono_literals;
using namespace jgt;
using namespace jgt::services;

int main(int argc, char** argv) {
    if (argc != 3 || !std::string_view(argv[1]).starts_with("unix:")) return 1;
    const std::string_view scenario(argv[2]);
    auto loop = os::EventLoop::create();
    if (!loop) return 1;
    NotificationService service(**loop,
        scenario == "bridge" ? NotificationMode::Bridge : NotificationMode::Server, argv[1]);
    bool ready = false;
    bool sawIncumbent = false;
    std::optional<NotificationTarget> original;
    bool invokedResident = false;
    bool invokedNonresident = false;
    bool done = false;
    auto health = service.health().subscribe([&](const auto& rev) {
        if (!sawIncumbent && rev.value && rev.value->state == core::LifecycleState::Unavailable &&
            rev.value->reason == ErrorCode::DBUS_002) {
            sawIncumbent = true;
            std::cout << "occupied" << std::endl;
        }
    });
    auto state = service.state().subscribe([&](const auto& rev) {
        if (!rev.value || rev.value->availability != core::Availability::Available) return;
        const auto& value = *rev.value;
        if (scenario == "bridge") {
            if (value.hasLocalModel || !value.notifications.empty()) {
                (*loop)->stop();
                return;
            }
            if (!ready) {
                ready = true;
                if (!service.toggleDoNotDisturb(core::deadlineAfter(2s))) (*loop)->stop();
            } else if (done) {
                (*loop)->stop();
            } else if (value.doNotDisturb) {
                done = service.dismissAll(core::deadlineAfter(2s)).has_value();
                if (done) std::cout << "bridge-complete" << std::endl;
                else (*loop)->stop();
            }
            return;
        }
        if (!ready) {
            ready = true;
            std::cout << "ready" << std::endl;
        }
        for (const auto& item : value.notifications) {
            if (item.summary == "malformed") {
                (*loop)->stop();
                return;
            }
            if (item.summary == "original") original = item.target;
            if (item.summary == "resident" && !invokedResident) {
                invokedResident = true;
                if (!original || original->id != item.target.id || *original == item.target ||
                    !item.image || item.image->rgba != std::vector<std::uint8_t>{1, 2, 3, 4} ||
                    !item.resident || !item.transient || item.urgency != NotificationUrgency::Critical ||
                    item.body != "A & B") {
                    (*loop)->stop();
                    return;
                }
                const auto target = item.target;
                auto task = (*loop)->post([&, target] {
                    const auto deadline = core::deadlineAfter(2s);
                    if (service.dismiss(*original, deadline) || !service.toggleDoNotDisturb(deadline) ||
                        !service.invokeAction(target, "open", deadline)) {
                        (*loop)->stop();
                        return;
                    }
                    const auto current = service.state().snapshot().value;
                    if (!current || current->notifications.size() != 1 || current->unreadCount != 0 ||
                        !current->notifications.front().showToast) (*loop)->stop();
                });
                if (!task) (*loop)->stop();
            } else if (item.summary == "invoke" && !invokedNonresident) {
                invokedNonresident = true;
                const auto target = item.target;
                auto task = (*loop)->post([&, target] {
                    const auto deadline = core::deadlineAfter(2s);
                    if (service.invokeAction(target, "open", core::monoNow()) ||
                        service.invokeAction(target, "unknown", deadline) ||
                        !service.invokeAction(target, "open", deadline)) (*loop)->stop();
                });
                if (!task) (*loop)->stop();
            } else if (item.summary == "dismiss") {
                auto task = (*loop)->post([&, target = item.target] {
                    if (!service.dismiss(target, core::deadlineAfter(2s))) (*loop)->stop();
                });
                if (!task) (*loop)->stop();
            } else if (item.summary == "dismiss-all") {
                auto task = (*loop)->post([&] {
                    if (!service.dismissAll(core::deadlineAfter(2s))) (*loop)->stop();
                });
                if (!task) (*loop)->stop();
            } else if (item.summary == "finish") {
                if (scenario == "incumbent") done = sawIncumbent;
                // The timed "expiring" card moved to the center history and stays
                // unread there until the center is opened, alongside "finish".
                else done = invokedResident && invokedNonresident && value.doNotDisturb &&
                            !item.showToast && value.unreadCount == 2 && value.notifications.size() == 1 &&
                            value.history.size() == 1 && value.history.front().summary == "expiring" &&
                            value.history.front().expired && value.history.front().unread &&
                            value.history.front().actions.empty();
                (*loop)->stop();
            }
        }
    });
    auto limit = (*loop)->after(10s, [&] { (*loop)->stop(); });
    if (!health || !state || !limit || !service.initialize() || !service.activate() || !(*loop)->run()) return 1;
    service.deactivate();
    if (!done || service.resources().fds != 0 || service.resources().subscriptions != 0) {
        std::cerr << "Notification integration did not reach its expected state\n";
        return 1;
    }
    return 0;
}
