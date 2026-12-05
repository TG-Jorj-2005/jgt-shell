#include <array>
#include <cerrno>
#include <chrono>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <string>
#include <sys/stat.h>

#include <unistd.h>

#include <catch2/catch_test_macros.hpp>
#include <jgt/diagnostics/logger.hpp>

#include "../os/test_directory.hpp"

using namespace std::chrono_literals;
using namespace jgt::diagnostics;

#ifdef JGT_TEST_JOURNALD
namespace {
std::string journalMessage;
}

extern "C" int __wrap_sd_journal_send(const char* format, ...) {
    if (std::string_view(format) == "MESSAGE=%s") {
        std::va_list args;
        va_start(args, format);
        const auto* message = va_arg(args, const char*);
        va_end(args);
        journalMessage = message;
    }
    return -EIO; // Capture the journal payload, then exercise the file fallback.
}
#endif

TEST_CASE("Logger ring stays bounded and evicts whole records", "[unit]") {
    Logger logger({.stderrSink = false, .burst = 6000, .refillInterval = 1h});
    LogRecord record;
    for (std::uint64_t id = 0; id < 6000; ++id) {
        record.fields.id = id;
        logger.write(record);
        REQUIRE(logger.ringBytes() <= Logger::ringCapacity);
    }
    const auto records = logger.recent();
    REQUIRE_FALSE(records.empty());
    CHECK(records.size() < 6000);
    CHECK(records.front().find("\"id\":0}") == std::string::npos);
    CHECK(records.back().find("\"id\":5999}") != std::string::npos);
    std::size_t bytes = 0;
    for (const auto& line : records) {
        CHECK(line.starts_with('{'));
        CHECK(line.ends_with('}'));
        bytes += line.size() + sizeof(std::uint32_t);
    }
    CHECK(bytes == logger.ringBytes());
}

TEST_CASE("Logger rate limits each module and code independently", "[unit]") {
    Logger logger({.stderrSink = false, .burst = 2, .refillInterval = 1h});
    LogRecord record;
    record.code = jgt::ErrorCode::CORE_003;
    logger.write(record);
    logger.write(record);
    logger.write(record);
    REQUIRE(logger.recent().size() == 2);
    record.code = jgt::ErrorCode::CORE_002;
    logger.write(record);
    record.module = ModuleId::Platform;
    record.code = jgt::ErrorCode::CORE_003;
    logger.write(record);
    CHECK(logger.recent().size() == 4);
}

TEST_CASE("Home paths are abbreviated and unsafe fields stay out of logs", "[unit]") {
    constexpr std::string_view home = "/example/private";
    CHECK(redactHome("path=\"/example/private/private-marker\" /example/private",
                     "/example/private/") == "path=\"~/private-marker\" ~");
    CHECK(redactHome("/example/private-other/file", home) == "/example/private-other/file");

    Logger logger({.stderrSink = false});
    LogRecord record;
    record.fields.appId = "/example/private/private-marker";
    logger.write(record);
    record.fields.appId = "org.example.App";
    logger.write(record);
    const auto records = logger.recent();
    REQUIRE(records.size() == 2);
    CHECK(records.front().find("private-marker") == std::string::npos);
    CHECK(records.front().find("app_id") == std::string::npos);
    CHECK(records.back().find("org.example.App") != std::string::npos);
}

TEST_CASE("Logger fan-out redacts embedded driver paths and excludes window titles", "[unit]") {
    const jgt::test::TempDirectory temp;
    const jgt::test::EnvironmentVariable stateHome("XDG_STATE_HOME");
    const jgt::test::EnvironmentVariable homeOverride("HOME");
    stateHome.set(temp.path);
    homeOverride.set(temp.path);
    const auto* home = std::getenv("HOME");
    REQUIRE(home);
    const auto path = std::string(home) + "/private-driver-marker";
    const auto driver = "Driver build@" + path;
    constexpr std::string_view title = "private-window-title-marker - Editor";
    auto* captured = std::tmpfile();
    REQUIRE(captured);
    Logger logger({.journalSink = true, .stateFileFallback = true});
    const auto saved = ::dup(STDERR_FILENO);
    REQUIRE(saved >= 0);
    std::fflush(stderr);
    const auto redirected = ::dup2(::fileno(captured), STDERR_FILENO);
    logger.write({.module = ModuleId::Graphics, .code = {}, .fields = {
        .id = {}, .count = {}, .durationMicroseconds = {}, .systemError = {}, .appId = title,
        .graphics = GraphicsFields{driver, driver, driver, driver, driver}, .shaderDiagnostic = driver,
        .vendorSelection = VendorSelectionFields{"auto", driver, "mesa", "mesa-driver"}}});
    std::fflush(stderr);
    const auto restored = ::dup2(saved, STDERR_FILENO);
    ::close(saved);
    std::rewind(captured);
    std::array<char, 4096> line{};
    const auto bytes = std::fread(line.data(), 1, line.size(), captured);
    std::fclose(captured);
    REQUIRE(redirected >= 0);
    REQUIRE(restored >= 0);

    const auto records = logger.recent();
    REQUIRE(records.size() == 1);
    CHECK(std::string_view(line.data(), bytes) == records.front() + "\n");
    const auto file = temp.path / "jgt-shell/logs/shell.jsonl";
    REQUIRE(std::filesystem::is_regular_file(file));
    std::ifstream savedLog(file);
    const std::string fileText{std::istreambuf_iterator<char>(savedLog), {}};
    CHECK(fileText == records.front() + "\n");
#ifdef JGT_TEST_JOURNALD
    CHECK(journalMessage == records.front());
#endif
    CHECK(records.front().find(path) == std::string::npos);
    CHECK(records.front().find(title) == std::string::npos);
    CHECK(records.front().find("private-window-title-marker") == std::string::npos);
    CHECK(records.front().find("Driver build@~/private-driver-marker") != std::string::npos);
    CHECK(records.front().find(R"("main_device_driver":"Driver build@~/private-driver-marker")") != std::string::npos);
}

TEST_CASE("Journald is used only when stderr is the JOURNAL_STREAM", "[unit]") {
    const jgt::test::EnvironmentVariable stream("JOURNAL_STREAM");
    struct stat status {};
    REQUIRE(::fstat(STDERR_FILENO, &status) == 0);
    const auto device = static_cast<unsigned long long>(status.st_dev);
    const auto inode = static_cast<unsigned long long>(status.st_ino);

    stream.unset();
    CHECK_FALSE(stderrIsJournal());
    stream.set(std::to_string(device) + ":" + std::to_string(inode));
    CHECK(stderrIsJournal());
    stream.set(std::to_string(device) + ":" + std::to_string(inode + 1));
    CHECK_FALSE(stderrIsJournal());
    stream.set(std::to_string(device) + ":" + std::to_string(inode) + "x");
    CHECK_FALSE(stderrIsJournal());
    stream.set("garbage");
    CHECK_FALSE(stderrIsJournal());
}

TEST_CASE("Logger file fallback rotates four private files and refuses symlinks", "[unit]") {
    namespace fs = std::filesystem;
    const jgt::test::TempDirectory temp;
    const jgt::test::EnvironmentVariable stateHome("XDG_STATE_HOME");
    stateHome.set(temp.path);
    Logger logger({.stderrSink = false, .stateFileFallback = true});
    const LogRecord record{.code = {}, .fields = {}};
    logger.write(record);

    const auto directory = temp.path / "jgt-shell/logs";
    const auto current = directory / "shell.jsonl";
    constexpr std::size_t limit = 5 * 1024 * 1024;
    for (int i = 0; i < 4; ++i) {
        fs::resize_file(current, limit);
        logger.write(record);
    }
    CHECK(fs::file_size(current) < limit);
    for (const auto* name : {"shell.jsonl", "shell.jsonl.1", "shell.jsonl.2", "shell.jsonl.3"}) {
        struct stat status {};
        REQUIRE(::stat((directory / name).c_str(), &status) == 0);
        CHECK((status.st_mode & 0777) == 0600);
        CHECK(static_cast<std::size_t>(status.st_size) <= limit);
    }
    CHECK_FALSE(fs::exists(directory / "shell.jsonl.4"));

    const auto unrelated = temp.path / "unrelated";
    std::ofstream(unrelated) << "preserve";
    REQUIRE(fs::remove(current));
    fs::create_symlink(unrelated, current);
    logger.write(record);
    CHECK(fs::is_symlink(current));
    CHECK(fs::file_size(unrelated) == std::string_view("preserve").size());
}
