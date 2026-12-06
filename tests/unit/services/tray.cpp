#include <catch2/catch_test_macros.hpp>
#include <jgt/os/unique_fd.hpp>
#include <unistd.h>

#include "tray/tray_values.hpp"

using namespace jgt;
using namespace jgt::services;
using namespace std::chrono_literals;

namespace {

// Use sd-bus as a message codec on an anonymous pipe. Nothing is sent or processed.
struct WireMessage {
    WireMessage() {
        int fds[2]{};
        REQUIRE(pipe(fds) == 0);
        sd_bus* raw{};
        REQUIRE(sd_bus_new(&raw) >= 0);
        bus.reset(raw);
        REQUIRE(sd_bus_set_fd(bus.get(), fds[0], fds[1]) >= 0);
        REQUIRE(dbus::detail::startWithoutFds(bus.get()) >= 0);
        sd_bus_message* msg{};
        REQUIRE(sd_bus_message_new(bus.get(), &msg, SD_BUS_MESSAGE_METHOD_RETURN) >= 0);
        message.reset(msg);
    }

    sd_bus_message* seal() {
        REQUIRE(sd_bus_message_seal(message.get(), 1, 0) >= 0);
        REQUIRE(sd_bus_message_rewind(message.get(), 1) >= 0);
        return message.get();
    }

    std::unique_ptr<sd_bus, decltype([](sd_bus* p) { sd_bus_close_unref(p); })> bus;
    std::unique_ptr<sd_bus_message, decltype([](sd_bus_message* p) { sd_bus_message_unref(p); })> message;
};

void node(sd_bus_message* msg, int id, int depth, int siblings, const std::string& label,
          bool duplicate = false, bool wrongType = false) {
    constexpr auto shape = "ia{sv}av";
    if (id != 0) REQUIRE(sd_bus_message_open_container(msg, 'v', "(ia{sv}av)") >= 0);
    REQUIRE(sd_bus_message_open_container(msg, 'r', shape) >= 0);
    REQUIRE(sd_bus_message_append(msg, "i", id) > 0);
    REQUIRE(sd_bus_message_open_container(msg, 'a', "{sv}") >= 0);
    if (wrongType) {
        REQUIRE(sd_bus_message_append(msg, "{sv}", "label", "i", 1) >= 0);
    } else {
        REQUIRE(sd_bus_message_append(msg, "{sv}", "label", "s", label.c_str()) >= 0);
    }
    REQUIRE(sd_bus_message_close_container(msg) >= 0);
    REQUIRE(sd_bus_message_open_container(msg, 'a', "v") >= 0);
    if (depth > 0) node(msg, id + 1, depth - 1, 0, label);
    for (int i = 0; i < siblings; ++i) node(msg, duplicate ? 1 : i + 1, 0, 0, label);
    REQUIRE(sd_bus_message_close_container(msg) >= 0);
    REQUIRE(sd_bus_message_close_container(msg) >= 0);
    if (id != 0) REQUIRE(sd_bus_message_close_container(msg) >= 0);
}

} // namespace

TEST_CASE("Tray registration keys distinguish watcher entries and method arguments", "[tray]") {
    using tray::itemKey;
    using tray::KeySource;
    const auto service = itemKey("org.test.Item", KeySource::Registration, ":1.2");
    REQUIRE(service);
    CHECK(service->name == "org.test.Item");
    CHECK(service->path == "/StatusNotifierItem");
    const auto path = itemKey("/Custom", KeySource::Registration, ":1.2");
    REQUIRE(path);
    CHECK(path->name == ":1.2");
    CHECK(path->path == "/Custom");
    const auto advertised = itemKey(":1.2/Custom");
    REQUIRE(advertised);
    CHECK(*advertised == *path);
    CHECK_FALSE(itemKey("/Custom"));
    CHECK_FALSE(itemKey("/Custom", KeySource::Registration, "org.test.Item"));
    CHECK_FALSE(itemKey("org.test.Item/Custom", KeySource::Registration, ":1.2"));
    CHECK_FALSE(itemKey("org.test.Item/bad-path"));
    CHECK_FALSE(itemKey("invalid"));
    CHECK_FALSE(itemKey("org.test.Item/" + std::string(256, 'x')));
    CHECK(tray::validText("✔"));
    CHECK_FALSE(tray::validText("\xed\xa0\x80"));
    CHECK_FALSE(tray::validText("\xf4\x90\x80\x80"));
}

TEST_CASE("Tray pixmaps require exact sizes and convert network ARGB to RGBA", "[tray]") {
    tray::PixmapBudget budget;
    const std::array<std::uint8_t, 8> bytes{0x55, 0x11, 0x22, 0x33, 0xff, 0x44, 0x66, 0x77};
    auto decoded = tray::pixmap(2, 1, bytes, budget);
    REQUIRE(decoded);
    const auto& image = *decoded;
    REQUIRE(image);
    CHECK(image->width == 2);
    CHECK(image->height == 1);
    CHECK(image->rgba == std::vector<std::uint8_t>{0x11, 0x22, 0x33, 0x55, 0x44, 0x66, 0x77, 0xff});
    CHECK_FALSE(tray::pixmap(1, 1, bytes, budget));
    CHECK_FALSE(tray::pixmap(2, 2, bytes, budget));
    CHECK_FALSE(tray::pixmap(257, 1, bytes, budget));
    CHECK_FALSE(tray::pixmap(-1, 1, bytes, budget));
    CHECK_FALSE(tray::pixmap(0, 0, {}, budget));

    WireMessage wire;
    auto* msg = wire.message.get();
    REQUIRE(sd_bus_message_open_container(msg, 'a', "(iiay)") >= 0);
    for (int i = 0; i < 5; ++i) {
        REQUIRE(sd_bus_message_open_container(msg, 'r', "iiay") >= 0);
        REQUIRE(sd_bus_message_append(msg, "ii", 2, 1) >= 0);
        REQUIRE(sd_bus_message_append_array(msg, 'y', bytes.data(), bytes.size()) >= 0);
        REQUIRE(sd_bus_message_close_container(msg) >= 0);
    }
    REQUIRE(sd_bus_message_close_container(msg) >= 0);
    tray::PixmapBudget depleted{0};
    CHECK_FALSE(tray::pixmaps(wire.seal(), depleted));
}

TEST_CASE("Tray icon and tooltip share the decoded pixel allowance", "[tray]") {
    WireMessage wire;
    auto* msg = wire.message.get();
    int tooltipWidth = 1;
    std::size_t limit = 8;
    SECTION("exact fit") {}
    SECTION("a valid item falls back to names and text") { limit = 7; }
    SECTION("a malformed pixmap stays invalid when the budget is exhausted") { tooltipWidth = 2; limit = 0; }
    REQUIRE(sd_bus_message_open_container(msg, 'a', "{sv}") >= 0);
    REQUIRE(sd_bus_message_append(msg, "{sv}{sv}{sv}", "IconName", "s", "main-icon",
                                  "IconPixmap", "a(iiay)", 1, 1, 1, 4, 255, 1, 2, 3,
                                  "ToolTip", "(sa(iiay)ss)", "tooltip-icon", 1, tooltipWidth, 1,
                                  4, 255, 1, 2, 3, "title", "description") > 0);
    REQUIRE(sd_bus_message_close_container(msg) >= 0);
    const auto item = tray::parseItem(wire.seal(), 1, limit);
    if (tooltipWidth == 2) {
        REQUIRE_FALSE(item);
        CHECK(item.error().code == ErrorCode::DBUS_003);
        return;
    }
    REQUIRE(item);
    REQUIRE(item->tooltip);
    CHECK(item->iconName == "main-icon");
    CHECK(item->tooltip->iconName == "tooltip-icon");
    CHECK(item->tooltip->title == "title");
    CHECK(item->pixmapsDegraded == (limit < 8));
    CHECK(tray::pixmapBytes(*item) == (limit < 8 ? 0u : 8u));
}

TEST_CASE("Tray owners have independent refresh bursts and refill intervals", "[tray]") {
    const core::MonoTime now{};
    tray::OwnerRefreshRate first(now), second(now);
    for (int i = 0; i < tray::refreshBurst; ++i) REQUIRE(first.tryConsume(now));
    CHECK_FALSE(first.tryConsume(now));
    CHECK(second.tryConsume(now));
    CHECK_FALSE(first.tryConsume(now + tray::refreshRefill - 1ms));
    CHECK(first.tryConsume(now + tray::refreshRefill));
    CHECK_FALSE(first.tryConsume(now + tray::refreshRefill));
    CHECK_FALSE(first.fullyRefilled(now + tray::refreshBurst * tray::refreshRefill));
    CHECK(first.fullyRefilled(now + (tray::refreshBurst + 1) * tray::refreshRefill));
}

TEST_CASE("Tray rejects a synthetic Unix descriptor property", "[tray][dbus]") {
    WireMessage wire;
    int descriptors[2];
    REQUIRE(pipe(descriptors) == 0);
    const os::UniqueFd input(descriptors[0]), output(descriptors[1]);
    auto* msg = wire.message.get();
    // A locally constructed message can exercise the parser without transmitting the descriptor.
    REQUIRE(sd_bus_message_open_container(msg, 'a', "{sv}") >= 0);
    REQUIRE(sd_bus_message_append(msg, "{sv}", "UnknownFd", "h", input.get()) > 0);
    REQUIRE(sd_bus_message_close_container(msg) >= 0);
    const auto item = tray::parseItem(wire.seal(), 1);
    REQUIRE_FALSE(item);
    CHECK(item.error().code == ErrorCode::DBUS_003);
}

TEST_CASE("Tray item properties require their declared types and bounded text", "[tray]") {
    WireMessage wire;
    auto* msg = wire.message.get();
    REQUIRE(sd_bus_message_open_container(msg, 'a', "{sv}") >= 0);
    REQUIRE(sd_bus_message_append(msg, "{sv}{sv}{sv}", "Id", "s", "item", "IconThemePath", "s", "/theme",
                                  "ItemIsMenu", "b", 1) > 0);
    bool valid = false;
    SECTION("parse a menu path and tooltip") {
        valid = true;
        REQUIRE(sd_bus_message_append(msg, "{sv}{sv}", "Menu", "o", "/Menu", "ToolTip", "(sa(iiay)ss)",
                                      "icon", 0, "title", "description") > 0);
    }
    SECTION("reject menu path encoded as a string") {
        REQUIRE(sd_bus_message_append(msg, "{sv}", "Menu", "s", "/Menu") > 0);
    }
    REQUIRE(sd_bus_message_close_container(msg) >= 0);
    const auto item = tray::parseItem(wire.seal(), 42);
    if (valid) {
        REQUIRE(item);
        CHECK(item->token == 42);
        CHECK(item->itemIsMenu);
        CHECK(item->menuPath == "/Menu");
        CHECK(item->iconThemePath == "/theme");
        REQUIRE(item->tooltip);
        CHECK(item->tooltip->description == "description");
    } else {
        REQUIRE_FALSE(item);
        CHECK(item.error().code == ErrorCode::DBUS_003);
    }
}

TEST_CASE("Tray dbusmenu layout parser enforces wire types and limits", "[tray]") {
    WireMessage wire;
    auto* msg = wire.message.get();
    REQUIRE(sd_bus_message_append(msg, "u", 42u) > 0);
    bool valid = false;
    SECTION("accept exactly 500 nodes and 256-byte labels") {
        valid = true;
        node(msg, 0, 0, 499, std::string(256, 'a'));
    }
    SECTION("accept depth eight") {
        valid = true;
        node(msg, 0, 8, 0, "submenu");
    }
    SECTION("reject excess node count") { node(msg, 0, 0, 500, "item"); }
    SECTION("reject depth nine") { node(msg, 0, 9, 0, "item"); }
    SECTION("reject duplicate IDs") { node(msg, 0, 0, 2, "item", true); }
    SECTION("reject a wrong property signature") { node(msg, 0, 0, 1, "item", false, true); }
    auto menu = tray::parseMenu(wire.seal());
    if (valid) {
        REQUIRE(menu);
        CHECK(menu->revision == 42);
        CHECK_FALSE(tray::clickable(menu->root, 0));
        CHECK_FALSE(tray::clickable(menu->root, 5000));
        if (menu->root.children.size() == 499) CHECK(tray::clickable(menu->root, 499));
        else CHECK(tray::clickable(menu->root, 8));
        menu->root.enabled = false;
        CHECK_FALSE(tray::clickable(menu->root, 1));
    } else {
        REQUIRE_FALSE(menu);
        CHECK(menu.error().code == ErrorCode::DBUS_003);
    }
}

TEST_CASE("Tray bounds dbusmenu property signals and orders layout revisions across wraparound", "[tray]") {
    WireMessage wire;
    auto* msg = wire.message.get();
    SECTION("valid property update") {
        REQUIRE(sd_bus_message_append(msg, "a(ia{sv})a(ias)", 1, 7, 1, "label", "s", "item", 1, 7, 1,
                                      "toggle-state") > 0);
        CHECK(tray::validMenuPropertiesUpdate(wire.seal()));
    }
    SECTION("oversized property names are skipped, never retained") {
        const std::string name(1025, 'x');
        REQUIRE(sd_bus_message_append(msg, "a(ia{sv})a(ias)", 0, 1, 7, 1, name.c_str()) > 0);
        CHECK(tray::validMenuPropertiesUpdate(wire.seal()));
    }
    SECTION("a wrong signal signature is rejected") {
        REQUIRE(sd_bus_message_append(msg, "a(ia{sv})a(iau)", 0, 1, 7, 1, 3u) > 0);
        CHECK_FALSE(tray::validMenuPropertiesUpdate(wire.seal()));
    }
    CHECK(tray::revisionAtLeast(12, 12));
    CHECK_FALSE(tray::revisionAtLeast(12, 13));
    CHECK(tray::revisionAtLeast(0, UINT32_MAX));
    CHECK_FALSE(tray::revisionAtLeast(UINT32_MAX, 0));
}

TEST_CASE("Tray display text is truncated at a code-point boundary instead of hiding the item", "[tray]") {
    WireMessage wire;
    auto* msg = wire.message.get();
    // 255 ASCII bytes then a two-byte character: a 256-byte cut must not split it.
    const std::string title = std::string(255, 't') + "\xC3\xA9" + "tail";
    const std::string description(4096, 'd');
    const std::string unknown(64 * 1024, 'u');
    REQUIRE(sd_bus_message_open_container(msg, 'a', "{sv}") >= 0);
    REQUIRE(sd_bus_message_append(msg, "{sv}{sv}{sv}{sv}", "Id", "s", "item", "Title", "s", title.c_str(),
                                  "ToolTip", "(sa(iiay)ss)", "icon", 0, title.c_str(), description.c_str(),
                                  "XUnknownText", "s", unknown.c_str()) > 0);
    REQUIRE(sd_bus_message_close_container(msg) >= 0);
    const auto item = tray::parseItem(wire.seal(), 7);
    REQUIRE(item);
    CHECK(item->title == std::string(255, 't'));
    REQUIRE(item->tooltip);
    CHECK(item->tooltip->title == std::string(255, 't'));
    CHECK(item->tooltip->description == std::string(1024, 'd'));
}

TEST_CASE("Tray dbusmenu truncates long labels instead of rejecting the menu", "[tray]") {
    WireMessage wire;
    auto* msg = wire.message.get();
    REQUIRE(sd_bus_message_append(msg, "u", 7u) > 0);
    node(msg, 0, 0, 1, std::string(300, 'a'));
    const auto menu = tray::parseMenu(wire.seal());
    REQUIRE(menu);
    REQUIRE(menu->root.children.size() == 1);
    CHECK(menu->root.children.front().label == std::string(256, 'a'));
}
