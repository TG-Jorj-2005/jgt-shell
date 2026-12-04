#include <chrono>
#include <string>

#include <catch2/catch_test_macros.hpp>
#include <jgt/diagnostics/logger.hpp>

using namespace std::chrono_literals;
using namespace jgt::diagnostics;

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
