#include <set>

#include <catch2/catch_test_macros.hpp>
#include <jgt/core/error_codes.hpp>

TEST_CASE("Error catalogue round-trips every stable ID", "[unit]") {
    std::set<std::string_view> ids;
    for (const auto& entry : jgt::errorCatalogue) {
        CHECK(ids.insert(entry.id).second);
        CHECK_FALSE(entry.title.empty());
        CHECK_FALSE(entry.impact.empty());
        CHECK_FALSE(entry.subsystem.empty());
        CHECK_FALSE(entry.action.empty());
        CHECK_FALSE(entry.recovery.empty());
        CHECK_FALSE(entry.anchor.empty());
        CHECK(jgt::errorCodeFromId(entry.id) == entry.code);
        CHECK(jgt::errorInfo(entry.code) == &entry);
    }
    CHECK(jgt::errorCodeFromId("JGT-CONFIG-004") == jgt::ErrorCode::CONFIG_004);
    CHECK_FALSE(jgt::errorCodeFromId("JGT-CONFIG-999"));
    CHECK(jgt::errorInfo(static_cast<jgt::ErrorCode>(jgt::errorCatalogue.size())) == nullptr);
    CHECK(jgt::errorInfo(jgt::ErrorCode::MEM_001)->certainty == jgt::Certainty::Confirmed);
    CHECK(jgt::errorInfo(jgt::ErrorCode::GPU_001)->certainty == jgt::Certainty::Suspected);
}
