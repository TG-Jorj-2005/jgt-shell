#include <cerrno>
#include <fstream>

#include <catch2/catch_test_macros.hpp>

#include <jgt/clipboard/history.hpp>
#include <jgt/os/atomic_file.hpp>

#include "../os/test_directory.hpp"

namespace {

using namespace jgt::clipboard;
using jgt::platform::ClipboardSelection;

ClipboardSelection selection(std::initializer_list<std::string> mimes = {"text/plain"}) {
    return ClipboardSelection{1, true, true, mimes};
}

} // namespace

TEST_CASE("Clipboard history gates reads on opt-in and secret hints", "[unit][clipboard]") {
    CHECK_FALSE(ClipboardHistory{}.plan(selection()));
    ClipboardHistory history({.enabled = true});
    CHECK_FALSE(history.plan(selection({"text/plain", std::string(secretMime)})));

    const auto hinted = selection({"text/plain", std::string(passwordManagerHint)});
    const auto capture = history.plan(hinted);
    REQUIRE(capture);
    CHECK(capture->checkHint);
    CHECK_FALSE(capture->mayRead(std::nullopt));
    CHECK_FALSE(capture->mayRead("secret"));
    CHECK_FALSE(capture->mayRead(std::string(maxHintBytes + 1, 'a')));
    CHECK_FALSE(history.record(hinted, 1, "secret", "private-marker").value());
    CHECK_FALSE(history.record(hinted, 2, "public", "stale-marker").value());
    CHECK(history.record(hinted, 1, "public", "visible").value());
    CHECK(history.searchText("marker", 10).empty());
}

TEST_CASE("Clipboard history rejects incomplete offers and bounds data by type", "[unit][clipboard]") {
    ClipboardHistory history({.enabled = true});
    auto invalid = selection();
    invalid.complete = false;
    CHECK_FALSE(history.plan(invalid));
    invalid.complete = true;
    invalid.mimeTypes.resize(jgt::platform::maxClipboardMimeTypes + 1, "application/test");
    CHECK_FALSE(history.plan(invalid));
    invalid.mimeTypes = {"text/plain", std::string(jgt::platform::maxClipboardMimeBytes + 1, 'a')};
    CHECK_FALSE(history.plan(invalid));
    const auto text = selection();
    CHECK_FALSE(history.record(text, 1, std::nullopt, std::string(maxHistoryText + 1, 'a')).value());
    CHECK(history.record(text, 1, std::nullopt, std::string(maxHistoryText, 'a')).value());

    const auto png = selection({"image/png"});
    CHECK_FALSE(history.plan(png));
    ClipboardHistory images({.enabled = true, .images = true});
    REQUIRE(images.plan(png));
    CHECK(images.plan(png)->maxBytes == maxHistoryImage);
    CHECK_FALSE(images.record(png, 1, std::nullopt, "not a PNG").value());
    CHECK_FALSE(images.record(png, 1, std::nullopt,
                              "\x89PNG\r\n\x1a\n" + std::string(maxHistoryImage, 'a')).value());
    CHECK(images.record(png, 1, std::nullopt, "\x89PNG\r\n\x1a\n").value());
    CHECK(images.searchText("PNG", 1).empty());
}

TEST_CASE("Clipboard history deduplicates and evicts old unpinned entries", "[unit][clipboard]") {
    ClipboardHistory history({.enabled = true, .maxEntries = 2, .maxBytes = 9});
    const auto text = selection();
    auto record = [&](std::string value) {
        return history.record(text, 1, std::nullopt, std::move(value)).value();
    };
    REQUIRE(record("first"));
    const auto first = history.entries().front().id;
    REQUIRE(history.pin(first, true));
    REQUIRE(record("next"));
    REQUIRE_FALSE(record("first"));
    CHECK(history.entries().front().id == first);
    CHECK(history.bytes() == 9);
    REQUIRE(record("last"));
    REQUIRE(history.entries().size() == 2);
    CHECK(history.searchText("next", 1).empty());
    CHECK(history.searchText("first", 1) == std::vector<std::string>{first});
    CHECK_FALSE(record("cannot"));
    CHECK(history.entries().front().bytes == "last");
    CHECK(history.bytes() == 9);
    REQUIRE(history.erase(first));
    CHECK(history.bytes() == 4);
    CHECK(history.searchText("", 0).empty());
}

TEST_CASE("Clipboard history only persists when opted in and writes private files", "[unit][clipboard]") {
    jgt::test::TempDirectory temp;
    const auto path = temp.path / "clipboard.json";
    ClipboardHistory transient({.enabled = true});
    REQUIRE(transient.load(temp.path));
    REQUIRE(transient.record(selection(), 1, std::nullopt, "transient").value());
    REQUIRE(transient.save());
    CHECK_FALSE(std::filesystem::exists(path));

    const HistoryOptions options{.enabled = true, .persist = true};
    ClipboardHistory first(options);
    REQUIRE(first.load(temp.path));
    const std::string binaryText("line\0data", 9);
    REQUIRE(first.record(selection(), 1, std::nullopt, binaryText).value());
    REQUIRE(first.pin(first.entries().front().id, true));
    REQUIRE(first.save());
    CHECK(std::filesystem::status(path).permissions() ==
          (std::filesystem::perms::owner_read | std::filesystem::perms::owner_write));

    ClipboardHistory restored(options);
    REQUIRE(restored.load(temp.path));
    REQUIRE(restored.entries().size() == 1);
    CHECK(restored.entries().front().bytes == binaryText);
    CHECK(restored.entries().front().pinned);
    CHECK(restored.entries().front().id == first.entries().front().id);

    REQUIRE(first.record(selection(), 1, std::nullopt, "new copy").value());
    REQUIRE(first.save());
    CHECK_FALSE(restored.save());
}

TEST_CASE("Clipboard history preserves a corrupt file before allowing recovery", "[unit][clipboard]") {
    jgt::test::TempDirectory temp;
    const auto path = temp.path / "clipboard.json";
    constexpr auto corrupt = R"({"schemaVersion":1,"entries":[{"kind":"text","pinned":false,"bytes":"xx"}]})";
    REQUIRE(jgt::os::atomicWrite(path, corrupt));
    ClipboardHistory history({.enabled = true, .persist = true});
    REQUIRE_FALSE(history.load(temp.path));
    CHECK(history.entries().empty());
    REQUIRE(jgt::os::readFileBounded(path, 8192).value() == corrupt);
    auto archived = std::filesystem::path{};
    for (const auto& entry : std::filesystem::directory_iterator(temp.path)) {
        if (entry.path().filename().string().starts_with("clipboard.json.invalid-")) {
            archived = entry.path();
        }
    }
    REQUIRE_FALSE(archived.empty());
    CHECK(jgt::os::readFileBounded(archived, 8192).value() == corrupt);
    REQUIRE(history.save());
    CHECK(jgt::os::readFileBounded(archived, 8192).value() == corrupt);
}

TEST_CASE("Clipboard restore reads only the probed size through the probed descriptor", "[unit][clipboard]") {
    jgt::test::TempDirectory temp;
    const auto path = temp.path / "clipboard.json";
    const HistoryOptions options{.enabled = true, .persist = true};

    ClipboardHistory missing(options);
    auto none = missing.probe(temp.path);
    REQUIRE(none);
    CHECK_FALSE(none->descriptor);
    REQUIRE(missing.load(temp.path, std::move(*none)));
    CHECK(missing.entries().empty());

    ClipboardHistory first(options);
    REQUIRE(first.load(temp.path));
    REQUIRE(first.record(selection(), 1, std::nullopt, "kept").value());
    REQUIRE(first.save());
    const auto saved = jgt::os::readFileBounded(path, 8192).value();

    SECTION("a file that grows after the probe is refused and kept") {
        ClipboardHistory history(options);
        auto probed = history.probe(temp.path);
        REQUIRE(probed);
        CHECK(probed->size == saved.size());
        {
            std::ofstream grow(path, std::ios::binary | std::ios::app);
            grow << std::string(4096, ' ');
        }
        const auto loaded = history.load(temp.path, std::move(*probed));
        REQUIRE_FALSE(loaded);
        CHECK(loaded.error().systemError == EFBIG);
        CHECK(history.entries().empty());
        CHECK_FALSE(history.save());
        CHECK(std::filesystem::file_size(path) == saved.size() + 4096);
    }
    SECTION("a file replaced after the probe is read from the probed descriptor") {
        ClipboardHistory history(options);
        auto probed = history.probe(temp.path);
        REQUIRE(probed);
        REQUIRE(jgt::os::atomicWrite(path, R"({"schemaVersion":1,"entries":[]})"));
        REQUIRE(history.load(temp.path, std::move(*probed)));
        REQUIRE(history.entries().size() == 1);
        CHECK(history.entries().front().bytes == "kept");
    }
    SECTION("a file over the history size limit is refused before any read") {
        std::filesystem::resize_file(path, maxHistoryFileBytes + 1);
        ClipboardHistory history(options);
        const auto probed = history.probe(temp.path);
        REQUIRE_FALSE(probed);
        CHECK(probed.error().systemError == EFBIG);
    }
}

TEST_CASE("Clipboard history saves a sized document that round-trips every entry", "[unit][clipboard]") {
    jgt::test::TempDirectory temp;
    const HistoryOptions options{.enabled = true, .images = true, .persist = true};
    ClipboardHistory first(options);
    REQUIRE(first.load(temp.path));
    const std::string quoted("say \"hi\" \\ \0 end", 17);
    const std::string png = std::string("\x89PNG\r\n\x1a\n", 8) + std::string(64, '\xff');
    REQUIRE(first.record(selection(), 1, std::nullopt, "plain").value());
    REQUIRE(first.record(selection(), 1, std::nullopt, quoted).value());
    REQUIRE(first.record(selection({"image/png"}), 1, std::nullopt, png).value());
    REQUIRE(first.pin(first.entries().back().id, true));
    REQUIRE(first.save());

    const auto saved = jgt::os::readFileBounded(temp.path / "clipboard.json", 8192).value();
    CHECK(saved.starts_with(R"({"schemaVersion":1,"entries":[{"kind":"png","pinned":false,"bytes":"89504e47)"));
    CHECK(saved.ends_with("\"}]}"));
    ClipboardHistory restored(options);
    REQUIRE(restored.load(temp.path));
    REQUIRE(restored.entries().size() == first.entries().size());
    for (auto a = first.entries().begin(), b = restored.entries().begin(); a != first.entries().end(); ++a, ++b) {
        CHECK(a->kind == b->kind);
        CHECK(a->bytes == b->bytes);
        CHECK(a->pinned == b->pinned);
    }
}

TEST_CASE("Clipboard history bounds JSON strings before parsing", "[unit][clipboard]") {
    using jgt::clipboard::detail::stringsWithin;
    CHECK(stringsWithin(R"({"k":"abc"})", 4));
    CHECK_FALSE(stringsWithin(R"({"k":"abcd"})", 4));
    CHECK(stringsWithin(R"({"k":"a\"b"})", 5));       // a \ " b and the closing quote
    CHECK_FALSE(stringsWithin(R"({"k":"a\"bc"})", 5));
    CHECK_FALSE(stringsWithin(R"({"k":"unterminated)", 4));
    CHECK(stringsWithin("12345 true null", 1));

    jgt::test::TempDirectory temp;
    const auto path = temp.path / "clipboard.json";
    const auto document = R"({"schemaVersion":1,"entries":[{"kind":"png","pinned":false,"bytes":")" +
        std::string(maxHistoryTokenBytes + 1, '0') + R"("}]})";
    REQUIRE(jgt::os::atomicWrite(path, document));
    ClipboardHistory history({.enabled = true, .images = true, .persist = true});
    REQUIRE_FALSE(history.load(temp.path));
    CHECK(history.entries().empty());
    CHECK(std::filesystem::file_size(path) == document.size());
}
