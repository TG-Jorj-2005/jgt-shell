#include <array>
#include <locale>
#include <optional>
#include <string>
#include <string_view>
#include <thread>
#include <utility>

#include <catch2/catch_test_macros.hpp>
#include <jgt/launcher/calculator.hpp>

using namespace jgt;
using namespace jgt::extensions;
using namespace jgt::launcher;

namespace {

class RecordingClipboard final : public ClipboardWriter {
public:
    Result<void> writeText(std::string_view text, core::MonoTime deadline) noexcept override {
        value.assign(text);
        receivedDeadline = deadline;
        ++calls;
        return response;
    }

    std::string value;
    core::MonoTime receivedDeadline;
    Result<void> response;
    int calls = 0;
};

class CommaDecimalPoint final : public std::numpunct<char> {
    char do_decimal_point() const override { return ','; }
};

class ScopedLocale {
public:
    explicit ScopedLocale(std::locale locale) : saved_(std::locale::global(std::move(locale))) {}
    ~ScopedLocale() { std::locale::global(saved_); }

private:
    std::locale saved_;
};

} // namespace

TEST_CASE("Calculator precedence power associativity and numerical syntax", "[unit][launcher]") {
    for (const auto& [expression, expected] : {
             std::pair{"(2+3)*4", "20"}, std::pair{"2+3*4", "14"}, std::pair{"18/3/2", "3"},
             std::pair{"5-3-1", "1"}, std::pair{"2^3^2", "512"}, std::pair{"-2^2", "-4"},
             std::pair{"(-2)^2", "4"}, std::pair{"2^-2", "0.25"}, std::pair{"--3", "3"},
             std::pair{"5.5%2", "1.5"}, std::pair{" .5 + 2.5e-1\t", "0.75"},
         }) {
        INFO(expression);
        CHECK(evaluateCalculator(expression) == expected);
    }
}

TEST_CASE("Calculator functions and constants return formatted values", "[unit][launcher]") {
    for (const auto& [expression, expected] : {
             std::pair{"sqrt(9)+abs(-4)", "7"}, std::pair{"ln(e)+log(1000)", "4"},
             std::pair{"sin(pi/2)+cos(pi)+tan(0)", "0"}, std::pair{"asin(1)", "1.57079632679"},
             std::pair{"acos(1)+atan(0)", "0"}, std::pair{"exp(0)", "1"},
             std::pair{"floor(-1.1)+ceil(2.1)+round(2.5)", "4"},
             std::pair{"min(2, max(3, 5), -1)", "-1"}, std::pair{"max(2, 4, 3)", "4"},
             std::pair{"pi", "3.14159265359"}, std::pair{"e", "2.71828182846"},
         }) {
        INFO(expression);
        CHECK(evaluateCalculator(expression) == expected);
    }
}

TEST_CASE("Calculator reports typed errors for invalid syntax and arithmetic", "[unit][launcher]") {
    constexpr std::pair<std::string_view, ErrorCode> invalid[] = {
        {"2(3)", ErrorCode::LAUNCHER_004}, {"2pi", ErrorCode::LAUNCHER_004},
        {"unknown(1)", ErrorCode::LAUNCHER_004}, {"min(1)", ErrorCode::LAUNCHER_004},
        {"max(1,)", ErrorCode::LAUNCHER_004}, {"cos(0,1)", ErrorCode::LAUNCHER_004},
        {"nan", ErrorCode::LAUNCHER_004}, {"inf", ErrorCode::LAUNCHER_004},
        {"2 3", ErrorCode::LAUNCHER_004}, {"1e", ErrorCode::LAUNCHER_004},
        {"unknown(1/0)", ErrorCode::LAUNCHER_004}, {"sqrt(-1) extra", ErrorCode::LAUNCHER_004},
        {"1/(-0)", ErrorCode::LAUNCHER_005}, {"1%0", ErrorCode::LAUNCHER_005},
        {"0^-1", ErrorCode::LAUNCHER_005}, {"sqrt(-1)", ErrorCode::LAUNCHER_006},
        {"ln(0)", ErrorCode::LAUNCHER_006}, {"log(-1)", ErrorCode::LAUNCHER_006},
        {"acos(2)", ErrorCode::LAUNCHER_006}, {"asin(-2)", ErrorCode::LAUNCHER_006},
        {"(-2)^0.5", ErrorCode::LAUNCHER_006}, {"1e999", ErrorCode::LAUNCHER_007},
        {"1e308*10/10", ErrorCode::LAUNCHER_007}, {"exp(1000)", ErrorCode::LAUNCHER_007},
        {std::string_view("1\0", 2), ErrorCode::LAUNCHER_004},
    };

    for (const auto& [expression, error] : invalid) {
        INFO(expression);
        const auto result = evaluateCalculator(expression);
        REQUIRE_FALSE(result);
        CHECK(result.error().code == error);
    }
}

TEST_CASE("Calculator enforces byte depth and token bounds", "[unit][launcher]") {
    CHECK(evaluateCalculator(std::string(32, '(') + "1" + std::string(32, ')')) == "1");
    const auto nested = evaluateCalculator(std::string(33, '(') + "1" + std::string(33, ')'));
    REQUIRE_FALSE(nested);
    CHECK(nested.error().code == ErrorCode::LAUNCHER_008);

    const auto unary = evaluateCalculator(std::string(33, '-') + "1");
    REQUIRE_FALSE(unary);
    CHECK(unary.error().code == ErrorCode::LAUNCHER_008);

    std::string expression;
    for (int n = 0; n < 128; ++n) expression += "+1";
    REQUIRE(expression.size() == 256);
    CHECK(evaluateCalculator(expression) == "128");
    const auto oversized = evaluateCalculator(expression + " ");
    REQUIRE_FALSE(oversized);
    CHECK(oversized.error().code == ErrorCode::LAUNCHER_008);
}

TEST_CASE("Calculator formatting is locale independent and trims insignificant zeros", "[unit][launcher]") {
    const ScopedLocale locale(std::locale(std::locale::classic(), new CommaDecimalPoint));
    CHECK(std::use_facet<std::numpunct<char>>(std::locale()).decimal_point() == ',');
    CHECK(evaluateCalculator("1.25000 + 0.125") == "1.375");
    CHECK(evaluateCalculator("1/3") == "0.333333333333");
    CHECK(evaluateCalculator("10^20") == "1e+20");
    CHECK(evaluateCalculator("-0.000") == "0");
    CHECK_FALSE(evaluateCalculator("1,25"));
}

TEST_CASE("Calculator provider delivers bounded results and only copies the current result", "[unit][launcher]") {
    RecordingClipboard port;
    const auto deadline = core::MonoTime::max();
    CalculatorProvider provider(port);
    std::optional<Result<LauncherResults>> received;
    const auto caller = std::this_thread::get_id();
    auto complete = [&](auto result) {
        CHECK(std::this_thread::get_id() == caller);
        received = std::move(result);
    };

    REQUIRE(provider.query({1, "1+2", 0, 100, deadline}, {}, complete));
    REQUIRE(received);
    REQUIRE(*received);
    CHECK((**received).entries.empty());
    REQUIRE(provider.query({2, "1+2", 1, 4, deadline}, {}, complete));
    REQUIRE(*received);
    CHECK((**received).entries.empty());
    REQUIRE(provider.query({3, "1+2", 1, 5, deadline}, {}, complete));
    REQUIRE(*received);
    CHECK((**received).query == 3);
    REQUIRE((**received).entries.size() == 1);
    const auto offered = (**received).entries.front();
    CHECK(offered.title == "3");
    CHECK(offered.subtitle == "1+2");
    CHECK(port.calls == 0);

    std::optional<Result<ActionReceipt>> receipt;
    auto activated = [&](auto result) {
        CHECK(std::this_thread::get_id() == caller);
        receipt = std::move(result);
    };
    REQUIRE(provider.activate("forged", {deadline}, activated));
    REQUIRE(receipt);
    REQUIRE_FALSE(*receipt);
    CHECK(receipt->error().code == ErrorCode::LAUNCHER_003);
    CHECK(port.calls == 0);
    CHECK_FALSE(provider.activate(offered.id, {core::MonoTime{}}, activated));
    CHECK(port.calls == 0);
    REQUIRE(provider.activate(offered.id, {deadline}, activated));
    CHECK(*receipt == ActionReceipt::Accepted);
    CHECK(port.calls == 1);
    CHECK(port.value == "3");
    CHECK(port.receivedDeadline == deadline);

    port.response = fail(ErrorCode::EXT_001, "Fixture clipboard unavailable");
    REQUIRE(provider.activate(offered.id, {deadline}, activated));
    REQUIRE_FALSE(*receipt);
    CHECK(receipt->error().code == ErrorCode::EXT_001);

    REQUIRE(provider.query({4, "1/0", 1, 100, deadline}, {}, complete));
    REQUIRE_FALSE(*received);
    CHECK(received->error().code == ErrorCode::LAUNCHER_005);
    REQUIRE(provider.activate(offered.id, {deadline}, activated));
    REQUIRE_FALSE(*receipt);
    CHECK(receipt->error().code == ErrorCode::LAUNCHER_003);
    CHECK(port.calls == 2);
}

TEST_CASE("Calculator provider filters launcher text and delivers arithmetic errors", "[unit][launcher]") {
    RecordingClipboard port;
    CalculatorProvider provider(port);
    const auto deadline = core::MonoTime::max();
    auto query = [&](std::string text) {
        std::optional<Result<LauncherResults>> received;
        REQUIRE(provider.query({1, std::move(text), 1, 512, deadline}, {}, [&](auto result) {
            received = std::move(result);
        }));
        REQUIRE(received);
        return std::move(*received);
    };

    for (const auto* text : {"", " \t", "e", "pi", "42", "  -42 \t", "Firefox", "x-terminal-emulator",
                             "2(3)", "2+", "(Calendar)", "1/0 extra", "unknown(sqrt(-1))", "1e999+?"}) {
        INFO(text);
        const auto result = query(text);
        REQUIRE(result);
        CHECK(result->entries.empty());
    }

    const auto oversized = query("1+" + std::string(255, ' '));
    REQUIRE(oversized);
    CHECK(oversized->entries.empty());
    const auto nested = query("1/0+" + std::string(33, '(') + "1" + std::string(33, ')'));
    REQUIRE(nested);
    CHECK(nested->entries.empty());

    for (const auto& [text, expected] : {std::pair{"  5-2 \t", "3"}, std::pair{"(42)", "42"},
                                        std::pair{"sin(pi/2)", "1"}}) {
        INFO(text);
        const auto result = query(text);
        REQUIRE(result);
        REQUIRE(result->entries.size() == 1);
        CHECK(result->entries.front().title == expected);
    }

    for (const auto& [text, error] : {std::pair{"1/0", ErrorCode::LAUNCHER_005},
                                     std::pair{"sqrt(-1)", ErrorCode::LAUNCHER_006},
                                     std::pair{"exp(1000)", ErrorCode::LAUNCHER_007}}) {
        INFO(text);
        const auto result = query(text);
        REQUIRE_FALSE(result);
        CHECK(result.error().code == error);
    }
    CHECK(port.calls == 0);
}

TEST_CASE("Calculator provider honors cancellation and expired deadlines", "[unit][launcher]") {
    RecordingClipboard port;
    const auto deadline = core::MonoTime{} + std::chrono::seconds(1);
    int reads = 0;
    CalculatorProvider provider(port, [&]() noexcept {
        return ++reads >= 2 ? deadline : core::MonoTime{};
    });
    std::optional<Result<LauncherResults>> received;
    auto complete = [&](auto result) { received = std::move(result); };

    std::stop_source cancelled;
    cancelled.request_stop();
    CHECK_FALSE(provider.query({1, "1+2", 1, 100, deadline}, cancelled.get_token(), complete));
    CHECK_FALSE(received);
    CHECK(reads == 0);
    REQUIRE(provider.query({2, "1+2", 1, 100, deadline}, {}, complete));
    REQUIRE(received);
    REQUIRE_FALSE(*received);
    CHECK(received->error().code == ErrorCode::LAUNCHER_002);
    CHECK(port.calls == 0);
}
