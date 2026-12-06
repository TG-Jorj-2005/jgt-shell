#include <array>
#include <chrono>
#include <limits>
#include <unistd.h>

#include <catch2/catch_test_macros.hpp>
#include <jgt/os/unique_fd.hpp>

#include "foreign_endian.hpp"
#include "notifications/wire.hpp"

using namespace jgt;
using namespace jgt::services;
using namespace jgt::services::notifications;
using namespace std::chrono_literals;

namespace {

// Compose sealed sd-bus messages for decoding without a socket or broker.
struct TestMessage {
    std::unique_ptr<sd_bus, decltype(&sd_bus_close_unref)> bus{nullptr, sd_bus_close_unref};
    std::unique_ptr<sd_bus_message, decltype(&sd_bus_message_unref)> message{nullptr, sd_bus_message_unref};

    TestMessage() {
        int descriptors[2];
        REQUIRE(pipe(descriptors) == 0);
        jgt::os::UniqueFd input(descriptors[0]);
        jgt::os::UniqueFd output(descriptors[1]);
        sd_bus* rawBus{};
        REQUIRE(sd_bus_new(&rawBus) == 0);
        bus.reset(rawBus);
        REQUIRE(sd_bus_set_fd(rawBus, input.get(), output.get()) >= 0);
        (void)input.release();
        (void)output.release();
        REQUIRE(dbus::detail::startWithoutFds(rawBus) >= 0);
        sd_bus_message* raw{};
        REQUIRE(sd_bus_message_new_signal(rawBus, &raw, "/test", "org.jgt.Test", "Payload") >= 0);
        message.reset(raw);
    }

    void seal() const {
        REQUIRE(sd_bus_message_seal(message.get(), 1, 0) >= 0);
        REQUIRE(sd_bus_message_rewind(message.get(), true) > 0);
    }
};

} // namespace

TEST_CASE("Notification bodies strip tags and decode entities as text", "[unit][notifications]") {
    CHECK(plainBody("1 < 3 and <b>safe</b> <!-- ignored --> <img src='x>y'/>") == "1 < 3 and safe  ");
    CHECK(plainBody("&lt;i&gt; &amp; &quot; &apos;") == "<i> & \" '");
    CHECK(plainBody(std::string(5000, 'x')) == std::string(4096, 'x'));
    CHECK(plainBody("<b>" + std::string(4095, 'x') + "\xC3\xA9</b>") == std::string(4095, 'x'));
    CHECK_FALSE(plainBody(std::string(maxWireBodyBytes + 1, 'x')));
    CHECK_FALSE(plainBody("bad \xed\xa0\x80"));
    CHECK_FALSE(plainBody("bad <b<em>"));
    CHECK_FALSE(plainBody("bad <a href='unclosed"));
    CHECK_FALSE(plainBody(std::string_view("a\0b", 3)));
}

TEST_CASE("Notification image data validates stride, dimensions and bytes", "[unit][notifications]") {
    std::array<std::uint8_t, 7> pixels{1, 2, 3, 0, 4, 5, 6};
    ImageData input{1, 2, 4, false, 8, 3, pixels};
    auto image = decodeImage(input);
    REQUIRE(image);
    CHECK((*image)->width == 1);
    CHECK((*image)->height == 2);
    CHECK((*image)->rgba == std::vector<std::uint8_t>{1, 2, 3, 255, 4, 5, 6, 255});
    SECTION("too many rows") { input.height = 513; }
    SECTION("short stride") { input.rowstride = 2; }
    SECTION("huge stride") { input.rowstride = std::numeric_limits<std::int32_t>::max(); }
    SECTION("alpha and channels disagree") { input.alpha = true; }
    SECTION("unsupported bit depth") { input.bitsPerSample = 16; }
    SECTION("truncated pixels") { input.bytes = input.bytes.first(6); }
    CHECK_FALSE(decodeImage(input));
}

TEST_CASE("Notification hint decoder rejects only malformed requests", "[unit][notifications]") {
    TestMessage fixture;
    auto* raw = fixture.message.get();
    REQUIRE(sd_bus_message_open_container(raw, 'a', "{sv}") >= 0);
    REQUIRE(sd_bus_message_append(raw, "{sv}", "resident", "b", 1) >= 0);
    REQUIRE(sd_bus_message_append(raw, "{sv}", "transient", "b", 1) >= 0);
    REQUIRE(sd_bus_message_append(raw, "{sv}", "urgency", "y", 2) >= 0);
    bool valid = true;
    bool expectImage = false;
    bool timed = false;
    SECTION("unknown bounded hint") {
        REQUIRE(sd_bus_message_append(raw, "{sv}", "vendor", "as", 1, "tag") >= 0);
    }
    SECTION("large ignored hint arrays are skipped without being retained") {
        std::array<std::uint8_t, 512> bytes{};
        REQUIRE(sd_bus_message_open_container(raw, 'e', "sv") >= 0);
        REQUIRE(sd_bus_message_append(raw, "s", "vendor") >= 0);
        REQUIRE(sd_bus_message_open_container(raw, 'v', "ay") >= 0);
        REQUIRE(sd_bus_message_append_array(raw, 'y', bytes.data(), bytes.size()) >= 0);
        REQUIRE(sd_bus_message_close_container(raw) >= 0);
        REQUIRE(sd_bus_message_close_container(raw) >= 0);
    }
    SECTION("a fixed-size hint array is consumed in one step, not per element") {
        // 16 MiB walked element by element takes far longer than the bound below, even unsanitized.
        timed = true;
        const std::vector<std::uint8_t> bytes(16 * 1024 * 1024, 0x5a);
        REQUIRE(sd_bus_message_open_container(raw, 'e', "sv") >= 0);
        REQUIRE(sd_bus_message_append(raw, "s", "vendor-blob") >= 0);
        REQUIRE(sd_bus_message_open_container(raw, 'v', "ay") >= 0);
        REQUIRE(sd_bus_message_append_array(raw, 'y', bytes.data(), bytes.size()) >= 0);
        REQUIRE(sd_bus_message_close_container(raw) >= 0);
        REQUIRE(sd_bus_message_close_container(raw) >= 0);
    }
    SECTION("valid RGBA image variant") {
        expectImage = true;
        constexpr std::array<std::uint8_t, 4> pixels{1, 2, 3, 4};
        REQUIRE(sd_bus_message_open_container(raw, 'e', "sv") >= 0);
        REQUIRE(sd_bus_message_append(raw, "s", "image-data") >= 0);
        REQUIRE(sd_bus_message_open_container(raw, 'v', "(iiibiiay)") >= 0);
        REQUIRE(sd_bus_message_open_container(raw, 'r', "iiibiiay") >= 0);
        REQUIRE(sd_bus_message_append(raw, "iiibii", 1, 1, 4, 1, 8, 4) >= 0);
        REQUIRE(sd_bus_message_append_array(raw, 'y', pixels.data(), pixels.size()) >= 0);
        REQUIRE(sd_bus_message_close_container(raw) >= 0);
        REQUIRE(sd_bus_message_close_container(raw) >= 0);
        REQUIRE(sd_bus_message_close_container(raw) >= 0);
    }
    SECTION("invalid image variant") {
        valid = false;
        REQUIRE(sd_bus_message_append(raw, "{sv}", "image-data", "s", "bogus") >= 0);
    }
    SECTION("duplicate hint") {
        valid = false;
        REQUIRE(sd_bus_message_append(raw, "{sv}", "resident", "b", 0) >= 0);
    }
    SECTION("too many hints") {
        valid = false;
        for (int i = 0; i < 30; ++i) {
            REQUIRE(sd_bus_message_append(raw, "{sv}", std::to_string(i).c_str(), "s", "tag") >= 0);
        }
    }
    REQUIRE(sd_bus_message_close_container(raw) >= 0);
    fixture.seal();
    Notification notification;
    const auto started = std::chrono::steady_clock::now();
    auto parsed = readHints(raw, notification);
    if (timed) CHECK(std::chrono::steady_clock::now() - started < std::chrono::milliseconds(100));
    if (valid) {
        REQUIRE(parsed);
        CHECK(notification.resident);
        CHECK(notification.transient);
        CHECK(notification.urgency == NotificationUrgency::Critical);
        REQUIRE(static_cast<bool>(notification.image) == expectImage);
        if (expectImage) CHECK(notification.image->rgba == std::vector<std::uint8_t>{1, 2, 3, 4});
    } else {
        REQUIRE_FALSE(parsed);
        CHECK(parsed.error().code == ErrorCode::DBUS_003);
    }
}

TEST_CASE("Notification hints from a foreign-endian sender walk numeric arrays within the budget", "[unit][notifications]") {
    // sd-bus cannot point into a byte-swapped array of multi-byte elements, so these are walked
    // one budget unit per element instead of rejecting the notification.
    std::size_t count = 16;
    bool valid = true;
    SECTION("small unknown array is accepted") {}
    SECTION("an array past the hint budget is rejected") {
        count = 4096;
        valid = false;
    }
    jgt::test::ForeignWriter body;
    const auto hints = body.beginArray(8);
    const auto entry = [&](std::string_view key, std::string_view signature) {
        body.align(8);
        body.string(key);
        body.signature(signature);
    };
    entry("resident", "b");
    body.put(std::uint32_t{1});
    entry("transient", "b");
    body.put(std::uint32_t{1});
    entry("urgency", "y");
    body.byte(2);
    entry("vendor", "an");
    const auto values = body.beginArray(2);
    for (std::size_t i = 0; i < count; ++i) body.put(static_cast<std::int16_t>(i));
    body.endArray(values);
    body.endArray(hints);
    jgt::test::ForeignMessage message("a{sv}", body.bytes);

    Notification notification;
    auto parsed = readHints(message.message.get(), notification);
    if (valid) {
        REQUIRE(parsed);
        CHECK(notification.resident);
        CHECK(notification.transient);
        CHECK(notification.urgency == NotificationUrgency::Critical);
    } else {
        REQUIRE_FALSE(parsed);
        CHECK(parsed.error().code == ErrorCode::DBUS_003);
    }
}

TEST_CASE("Notification requests bound text and action pairs", "[unit][notifications]") {
    TestMessage fixture;
    auto* raw = fixture.message.get();
    std::string app(128, 'a');
    std::string summary(512, 's');
    auto pairs = maxActions;
    bool oddActions = false;
    bool valid = false;
    SECTION("exact limits") { valid = true; }
    SECTION("oversized app name and summary are truncated") {
        valid = true;
        app += "\xC3\xA9";
        summary += "\xC3\xA9";
    }
    SECTION("too many action pairs") { ++pairs; }
    SECTION("missing action label") { oddActions = true; }

    REQUIRE(sd_bus_message_append(raw, "susss", app.c_str(), std::uint32_t{0}, "", summary.c_str(),
                                  "<i>text</i>") >= 0);
    REQUIRE(sd_bus_message_open_container(raw, 'a', "s") >= 0);
    for (std::size_t i = 0; i < pairs; ++i) {
        REQUIRE(sd_bus_message_append(raw, "s", std::to_string(i).c_str()) >= 0);
        if (!oddActions || i + 1 < pairs) REQUIRE(sd_bus_message_append(raw, "s", "Label") >= 0);
    }
    REQUIRE(sd_bus_message_close_container(raw) >= 0);
    REQUIRE(sd_bus_message_append(raw, "a{sv}i", 0, std::int32_t{-1}) >= 0);
    fixture.seal();
    auto request = readNotify(raw);
    if (valid) {
        REQUIRE(request);
        CHECK(request->value.actions.size() == maxActions);
        CHECK(request->value.body == "text");
        CHECK(request->value.appName == std::string(128, 'a'));
        CHECK(request->value.summary == std::string(512, 's'));
    } else {
        REQUIRE_FALSE(request);
        CHECK(request.error().code == ErrorCode::DBUS_003);
    }
}

TEST_CASE("Notification replacement uses the originating sender and invalidates stale actions",
          "[unit][notifications]") {
    Model model(core::monoNow);
    auto first = model.notify(":1.1", 0, {}, 0);
    REQUIRE(first);
    auto state = model.snapshot(NotificationMode::Server, true);
    auto old = state.notifications.front().target;
    auto foreign = model.notify(":1.2", first->id, {}, 0);
    REQUIRE(foreign);
    CHECK(foreign->id != first->id);
    CHECK_FALSE(model.close(first->id, ":1.2"));
    auto replaced = model.notify(":1.1", first->id, {}, 0);
    REQUIRE(replaced);
    CHECK(replaced->id == first->id);
    CHECK(model.find(old) == nullptr);
    CHECK(model.snapshot(NotificationMode::Server, true).unreadCount == 2);
    REQUIRE(model.close(first->id, ":1.1"));
    CHECK(model.snapshot(NotificationMode::Server, true).unreadCount == 1);
}

TEST_CASE("Notification expiry uses the clock and DND preserves critical toasts", "[unit][notifications]") {
    core::MonoTime now{};
    Model model([&] noexcept { return now; });
    model.dnd = true;
    Notification critical;
    critical.urgency = NotificationUrgency::Critical;
    REQUIRE(model.notify(":1.1", 0, {}, 10));
    REQUIRE(model.notify(":1.1", 0, critical, -1));
    REQUIRE(model.notify(":1.1", 0, {}, 0));
    REQUIRE(model.notify(":1.1", 0, {}, -1));
    auto snapshot = model.snapshot(NotificationMode::Server, true);
    CHECK_FALSE(snapshot.notifications[0].showToast);
    CHECK(snapshot.notifications[1].showToast);
    CHECK(model.nextExpiry() == now + 10ms);
    now += 9ms;
    CHECK(model.expire().empty());
    now += 1ms;
    CHECK(model.expire().size() == 1);
    now += 5s;
    CHECK(model.expire().size() == 1);
    CHECK_FALSE(model.nextExpiry());
    snapshot = model.snapshot(NotificationMode::Server, true);
    CHECK(snapshot.notifications.size() == 2);
    REQUIRE(snapshot.history.size() == 2);
    CHECK(snapshot.unreadCount == 4);
    CHECK(snapshot.history.front().expired);
    CHECK_FALSE(snapshot.history.front().showToast);
    CHECK(model.markRead());
    CHECK(model.snapshot(NotificationMode::Server, true).unreadCount == 0);
    CHECK(model.dismissExpired(snapshot.history.front().target));
    CHECK(model.snapshot(NotificationMode::Server, true).history.size() == 1);
}

TEST_CASE("Notification sender credit and the notification list stay bounded", "[unit][notifications]") {
    core::MonoTime now{};
    Model model([&] noexcept { return now; });
    for (int i = 0; i < 12; ++i) CHECK(model.admit(":1.1"));
    CHECK_FALSE(model.admit(":1.1"));
    CHECK(model.admit(":1.2"));
    now += 499ms;
    CHECK_FALSE(model.admit(":1.1"));
    now += 1ms;
    CHECK(model.admit(":1.1"));
    CHECK_FALSE(model.admit(":1.1"));
    for (std::size_t i = 0; i < maxNotifications; ++i) REQUIRE(model.notify(":1.1", 0, {}, 0));
    auto extra = model.notify(":1.1", 0, {}, 0);
    REQUIRE(extra);
    REQUIRE(extra->evicted);
    CHECK(extra->evicted->notification.target.id == 1);
    CHECK(model.snapshot(NotificationMode::Server, true).notifications.size() == maxNotifications);
}

TEST_CASE("Notification admission credit survives sender churn", "[unit][notifications]") {
    core::MonoTime now{};
    Model model([&] noexcept { return now; });
    for (int i = 0; i < admissionBurst; ++i) {
        const auto sender = ":1." + std::to_string(i);
        REQUIRE(model.admit(sender));
        model.senderDisconnected(sender);
    }
    CHECK_FALSE(model.admit(":2.1"));
    now += admissionRefill;
    CHECK(model.admit(":2.1"));
    CHECK_FALSE(model.admit(":2.2"));
}

TEST_CASE("Notification disconnect releases a full admission table slot", "[unit][notifications]") {
    core::MonoTime now{};
    Model model([&] noexcept { return now; });
    for (std::size_t i = 0; i < maxNotifications; ++i) {
        REQUIRE(model.admit(":1." + std::to_string(i)));
        now += admissionRefill;
    }
    CHECK_FALSE(model.admit(":2.1"));
    model.senderDisconnected(":1.0");
    CHECK(model.admit(":2.1"));
    CHECK_FALSE(model.admit(":2.2"));
}

TEST_CASE("Notification sender over its own budget leaves the global budget intact", "[unit][notifications]") {
    core::MonoTime now{};
    Model model([&] noexcept { return now; });
    int accepted = 0;
    for (int i = 0; i < 4 * admissionBurst; ++i) accepted += model.admit(":1.1");
    CHECK(accepted == 12);
    for (int i = 0; i < admissionBurst - 12; ++i) REQUIRE(model.admit(":2." + std::to_string(i)));
    CHECK_FALSE(model.admit(":3.1"));
}

TEST_CASE("Notification global budget bounds the work of all senders together", "[unit][notifications]") {
    core::MonoTime now{};
    Model model([&] noexcept { return now; });
    int accepted = 0;
    for (int sender = 0; sender < 8; ++sender) {
        for (int i = 0; i < 12; ++i) accepted += model.admit(":1." + std::to_string(sender));
    }
    CHECK(accepted == admissionBurst);
    now += admissionRefill;
    CHECK(model.admit(":1.7"));
    CHECK_FALSE(model.admit(":1.7"));
}
