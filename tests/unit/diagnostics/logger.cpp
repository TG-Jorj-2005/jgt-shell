#include <array>
#include <cerrno>
#include <chrono>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <string>
#include <thread>
#include <sys/stat.h>

#include <unistd.h>

#if defined(JGT_TEST_LOGGER_HEAP) && defined(__GLIBC__)
#if __GLIBC_PREREQ(2, 33)
#include <malloc.h>
#define JGT_HAVE_MALLINFO2
#endif
#endif

#include <catch2/catch_test_macros.hpp>
#include <jgt/diagnostics/logger.hpp>

#include "../os/test_directory.hpp"

using namespace std::chrono_literals;
using namespace jgt::diagnostics;

#ifdef JGT_TEST_JOURNALD
namespace {
std::string journalMessage;
std::uint64_t journalSequence;
}

extern "C" int __wrap_sd_journal_send(const char* format, ...) {
    if (std::string_view(format) == "MESSAGE=%s") {
        std::va_list args;
        va_start(args, format);
        const auto* message = va_arg(args, const char*);
        auto* fieldFormat = va_arg(args, const char*);
        journalSequence = 0;
        while (fieldFormat && std::string_view(fieldFormat) != "PRIORITY=%d") {
            if (std::string_view(fieldFormat) == "JGT_SEQ=%llu") {
                journalSequence = va_arg(args, unsigned long long);
                break;
            }
            if (std::string_view(fieldFormat).ends_with("%.*s")) {
                (void)va_arg(args, int); // explicit length of the following string view
            }
            (void)va_arg(args, const char*);
            fieldFormat = va_arg(args, const char*);
        }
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
    record.fields.id = 1;
    logger.write(record);
    record.fields.id = 2;
    logger.write(record);
    record.fields.id = 3;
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
    CHECK(records.front().starts_with("{\"seq\":" + std::to_string(journalSequence) + ","));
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
    stream.set(std::to_string(device) + ":99999999999999999999999");
    CHECK_FALSE(stderrIsJournal());
    stream.set(":" + std::to_string(inode));
    CHECK_FALSE(stderrIsJournal());
}

TEST_CASE("Logger file fallback rotates four private files and refuses symlinks", "[unit]") {
    namespace fs = std::filesystem;
    const jgt::test::TempDirectory temp;
    const jgt::test::EnvironmentVariable stateHome("XDG_STATE_HOME");
    stateHome.set(temp.path);
    Logger logger({.stderrSink = false, .stateFileFallback = true});
    LogRecord record{.code = {}, .fields = {}};
    logger.write(record);

    const auto directory = temp.path / "jgt-shell/logs";
    const auto current = directory / "shell.jsonl";
    constexpr std::size_t limit = 5 * 1024 * 1024;
    for (int i = 0; i < 4; ++i) {
        fs::resize_file(current, limit);
        record.fields.id = static_cast<std::uint64_t>(i);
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
    record.fields.id = 4;
    logger.write(record);
    CHECK(fs::is_symlink(current));
    CHECK(fs::file_size(unrelated) == std::string_view("preserve").size());
}

TEST_CASE("diagnostics correlates operation IDs and aggregates repeated records", "[unit][diagnostics]") {
    Logger logger({.stderrSink = false, .burst = 3, .refillInterval = 100ms, .repeatWindow = 100ms,
                   .repeatThreshold = 1});
    Logger other({.stderrSink = false});
    const auto operation = nextOperationId();
    LogRecord record{.module = ModuleId::Niri, .code = {}, .fields = {}, .opId = operation};
    logger.write(record);
    logger.write(record);
    logger.write(record);
    auto otherOperation = record;
    otherOperation.opId = nextOperationId();
    REQUIRE(otherOperation.opId > operation);
    logger.write(otherOperation);
    otherOperation.fields.id = 1;
    logger.write(otherOperation);
    otherOperation.fields.id = 2;
    logger.write(otherOperation);
    std::this_thread::sleep_for(110ms);
    logger.write(otherOperation);
    other.write(record);
    const auto entries = logger.recent();
    REQUIRE(entries.size() == 5);
    CHECK(entries[0].find("\"op_id\":" + std::to_string(operation)) != std::string::npos);
    CHECK(entries[3].find("\"repeated\":2") != std::string::npos);
    CHECK(entries[4].find("\"suppressed\":1") != std::string::npos);
    const auto sequence = [](const std::string& entry) {
        return std::stoull(entry.substr(std::string_view("{\"seq\":").size()));
    };
    for (std::size_t index = 1; index < entries.size(); ++index) {
        CHECK(sequence(entries[index - 1]) < sequence(entries[index]));
    }
    CHECK(sequence(entries.back()) < sequence(other.recent().front()));
}

TEST_CASE("diagnostics drains realtime events and shuts down idempotently", "[unit][diagnostics]") {
    Logger logger({.stderrSink = false, .repeatThreshold = 1});
    constexpr auto code = jgt::ErrorCode::AUDIO_001;
    {
        const auto note = [&] {
            for (int index = 0; index < 1000; ++index) {
                logger.noteRealtime(ModuleId::Audio, code);
            }
        };
        const std::jthread producerOne(note);
        const std::jthread producerTwo(note);
    }
    CHECK(logger.recent().empty());
    logger.drainRealtime();
    auto records = logger.recent();
    REQUIRE(records.size() == 1);
    CHECK(records[0].find("\"module\":\"audio\"") != std::string::npos);
    CHECK(records[0].find("\"count\":2000") != std::string::npos);

    LogRecord duplicate;
    logger.write(duplicate);
    logger.write(duplicate);
    logger.flush();
    records = logger.recent();
    REQUIRE(records.size() == 3);
    CHECK(records.back().find("\"repeated\":1") != std::string::npos);
    logger.noteRealtime(ModuleId::Audio, code);
    logger.shutdown();
    logger.shutdown();
    logger.flush();
    logger.drainRealtime();
    logger.write(duplicate);
    logger.noteRealtime(ModuleId::Audio, code);
    CHECK(logger.droppedAfterShutdown() == 2);
    records = logger.recent();
    REQUIRE(records.size() == 4);
    CHECK(records.back().find("\"count\":1") != std::string::npos);
}

TEST_CASE("diagnostics validates JGT_LOG atomically with bounded input", "[unit][diagnostics]") {
    const jgt::test::EnvironmentVariable env("JGT_LOG");
    env.set("info,niri=debug,audio=trace");
    Logger configured({.stderrSink = false, .minimumLevel = Level::Error});
    configured.setVerbosity(ModuleId::Niri, Level::Fatal);
    configured.write({.level = Level::Debug, .module = ModuleId::Niri, .code = {}, .fields = {}});
    configured.write({.level = Level::Trace, .module = ModuleId::Audio, .code = {}, .fields = {}});
    configured.write({.level = Level::Debug, .module = ModuleId::Graphics, .code = {}, .fields = {}});
    REQUIRE(configured.recent().size() == 2);
    std::string manyEntries("trace");
    for (int index = 0; index < 32; ++index) {
        manyEntries += ",audio=trace";
    }
    for (const auto& spec : {std::string("trace,typo=debug"), std::string(1025, 'x'), manyEntries}) {
        env.set(spec);
        Logger logger({.stderrSink = false, .minimumLevel = Level::Error});
        logger.write({.level = Level::Trace, .code = {}, .fields = {}});
        const auto records = logger.recent();
        REQUIRE(records.size() == 1);
        CHECK(records.front().find("\"level\":\"WARN\"") != std::string::npos);
        CHECK(records.front().find("JGT-DIAG-001") != std::string::npos);
        CHECK(records.front().find(spec) == std::string::npos);
    }
}

TEST_CASE("diagnostics accounts for realtime notes racing shutdown", "[unit][diagnostics]") {
    Logger logger({.stderrSink = false});
    constexpr std::uint64_t attempts = 2000;
    constexpr auto code = jgt::ErrorCode::AUDIO_001;
    {
        const std::jthread producer([&] {
            for (std::uint64_t index = 0; index < attempts; ++index) {
                logger.noteRealtime(ModuleId::Audio, code);
            }
        });
        logger.shutdown();
    }
    constexpr std::string_view key = "\"count\":";
    const auto records = logger.recent();
    REQUIRE(records.size() <= 1);
    std::uint64_t drained = 0;
    if (!records.empty()) {
        const auto count = records.front().find(key);
        REQUIRE(count != std::string::npos);
        drained = std::stoull(records.front().substr(count + key.size()));
    }
    CHECK(drained + logger.droppedAfterShutdown() == attempts);
}

#ifdef JGT_HAVE_MALLINFO2
TEST_CASE("diagnostics steady-state logger heap stays below 1 MiB with a full ring", "[unit][diagnostics]") {
    auto record = LogRecord{.module = ModuleId::Graphics, .code = {}, .fields = {}};
    const std::string escaped(1024, '\x01');
    record.fields.shaderDiagnostic = escaped;
    record.fields.graphics = GraphicsFields{escaped, escaped, escaped, escaped, escaped};
    record.fields.vendorSelection = VendorSelectionFields{escaped, escaped, escaped, escaped};
    const auto heap = [] {
        const auto info = ::mallinfo2();
        return info.uordblks + info.hblkhd;
    };
    const auto baseline = heap();
    Logger logger({.stderrSink = false, .burst = 512, .refillInterval = 1h});
    for (std::uint64_t index = 0; index < 256; ++index) {
        record.fields.id = index;
        logger.write(record);
    }
    const auto steady = heap();
    CHECK(logger.ringBytes() > Logger::ringCapacity - 24 * 1024);
    CHECK(steady < baseline + 1024 * 1024);
}
#endif

TEST_CASE("diagnostics writes the first identical records at once and summarises the rest", "[unit][diagnostics]") {
    // Distinct events that happen to serialise identically (for example two outputs refused by the
    // same budget) must stay visible immediately; only a storm is collapsed into a summary.
    Logger logger({.stderrSink = false, .burst = 100, .repeatWindow = 10s});
    const LogRecord record{.module = ModuleId::Engine, .code = jgt::ErrorCode::RES_002, .fields = {}};
    for (int index = 0; index < 3; ++index) {
        logger.write(record);
    }
    CHECK(logger.recent().size() == 3);
    for (int index = 0; index < 5; ++index) {
        logger.write(record);
    }
    CHECK(logger.recent().size() == 3);
    logger.flush();
    const auto entries = logger.recent();
    REQUIRE(entries.size() == 4);
    CHECK(entries.back().find("\"repeated\":5") != std::string::npos);
}

TEST_CASE("diagnostics keeps exact byte accounting while aggregation windows shift", "[unit][diagnostics]") {
    // Regression: erase() shifts entries by move assignment, which can change std::string capacity.
    // Accounting by capacity at close time underflowed and closed a window on an empty table.
    Logger logger({.stderrSink = false, .burst = 1000, .repeatWindow = 10s, .repeatThreshold = 1});
    for (std::uint64_t index = 0; index < 400; ++index) {
        LogRecord record{.module = ModuleId::Ipc, .code = {}, .fields = {}};
        record.fields.id = index;
        if (index % 3 == 0) {
            record.fields.appId = "org.example.long-application-identifier-that-leaves-small-string-storage";
        }
        logger.write(record);
        logger.write(record);
    }
    logger.flush();
    CHECK(logger.ringBytes() <= Logger::ringCapacity);
}
