#include <algorithm>
#include <chrono>

#include <catch2/catch_test_macros.hpp>
#include <jgt/launcher/emoji.hpp>

namespace {

using namespace jgt;
using namespace jgt::extensions;
using namespace std::chrono_literals;

struct Recorder : launcher::ClipboardWriter {
    std::string value;
    Result<void> writeText(std::string_view text, core::MonoTime) noexcept override {
        value = text;
        return {};
    }
};

LauncherResults search(launcher::EmojiProvider& provider, std::string text, std::size_t maxBytes = 8192) {
    std::optional<LauncherResults> matches;
    REQUIRE(provider.query({1, std::move(text), 30, maxBytes, core::deadlineAfter(2s)}, {},
        [&](Result<LauncherResults> results) {
            REQUIRE(results);
            matches = std::move(*results);
        }));
    REQUIRE(matches);
    return std::move(*matches);
}

} // namespace

TEST_CASE("Emoji provider searches English and Romanian and localizes the displayed name", "[unit][launcher]") {
    Recorder recorder;
    launcher::EmojiProvider english(recorder);
    launcher::EmojiProvider romanian(recorder, launcher::EmojiLanguage::Romanian);
    auto found = search(english, "WAVING HAND");
    REQUIRE(std::ranges::contains(found.entries, "👋", &LauncherResult::id));
    CHECK_FALSE(std::ranges::contains(found.entries, "👋🏽", &LauncherResult::id));
    found = search(romanian, "MANA FLUTURATA");
    const auto hand = std::ranges::find(found.entries, "👋", &LauncherResult::id);
    REQUIRE(hand != found.entries.end());
    CHECK(hand->title == "👋 mână fluturată");
    CHECK(search(english, "👋", 1).entries.empty());
    CHECK(search(english, "{").entries.empty());
}

TEST_CASE("Emoji provider exposes skin tones and validates clipboard activation", "[unit][launcher]") {
    Recorder recorder;
    launcher::EmojiProvider provider(recorder);
    const auto variants = provider.variants("👋");
    REQUIRE(variants);
    CHECK(variants->size() == 5);
    CHECK(std::ranges::contains(*variants, "👋🏽", &LauncherResult::id));
    CHECK(provider.variants("👋🏽")->empty());
    REQUIRE(provider.activate("👋🏽", {core::deadlineAfter(1s)}, [](Result<ActionReceipt> receipt) {
        REQUIRE(receipt == ActionReceipt::Accepted);
    }));
    CHECK(recorder.value == "👋🏽");
    REQUIRE(provider.activate("{", {core::deadlineAfter(1s)}, [](Result<ActionReceipt> receipt) {
        REQUIRE_FALSE(receipt);
    }));
    CHECK(recorder.value == "👋🏽");
}
