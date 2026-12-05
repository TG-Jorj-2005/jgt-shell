#include <jgt/launcher/calculator.hpp>

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <limits>
#include <new>
#include <numbers>
#include <optional>
#include <utility>

#include "provider_support.hpp"
#include "text_support.hpp"

namespace jgt::launcher {
namespace {

using namespace extensions;
constexpr std::size_t maxInput = 256;
constexpr std::size_t maxDepth = 32;
constexpr std::size_t maxTokens = 256;
constexpr std::string_view spaces = " \t\r\n\v\f";

bool looksLikeExpression(std::string_view text) noexcept {
    const auto first = text.find_first_not_of(spaces);
    if (first == std::string_view::npos) return false;
    text = text.substr(first, text.find_last_not_of(spaces) - first + 1);
    return text.find_first_of("+*/%^()") != std::string_view::npos || text.find('-', 1) != std::string_view::npos;
}

auto syntax() noexcept { return fail(ErrorCode::LAUNCHER_004, "Invalid calculator syntax"); }
auto zeroDivisor() noexcept { return fail(ErrorCode::LAUNCHER_005, "Calculator division by zero"); }
auto domain() noexcept { return fail(ErrorCode::LAUNCHER_006, "Calculator domain error"); }
auto range() noexcept { return fail(ErrorCode::LAUNCHER_007, "Calculator range error"); }
auto limit() noexcept { return fail(ErrorCode::LAUNCHER_008, "Calculator expression limit exceeded"); }

Result<double> finite(double value) noexcept {
    if (std::isnan(value)) return domain();
    if (!std::isfinite(value)) return range();
    return value;
}

class Expression {
public:
    explicit Expression(std::string_view text) : text_(text) {}

    Result<double> evaluate() {
        auto result = sum(0);
        if (!result) return result;
        if (tokens_ > maxTokens) return limit();
        if (peek() != '\0' || !text_.empty()) return syntax();
        if (arithmeticError_) return std::unexpected(*arithmeticError_);
        return result;
    }

private:
    // Continue parsing after an arithmetic fault so malformed queries still report syntax errors.
    double checkedValue(Result<double> value) noexcept {
        if (value) return *value;
        if (!arithmeticError_) arithmeticError_ = value.error();
        return 0;
    }

    // Each nested prefix, exponent, call or parenthesis consumes one depth level.
    Result<double> sum(std::size_t depth) {
        auto lhs = product(depth);
        while (lhs) {
            const auto operation = peek();
            if (operation != '+' && operation != '-') break;
            consume();
            auto rhs = product(depth);
            if (!rhs) return rhs;
            lhs = checkedValue(finite(operation == '+' ? *lhs + *rhs : *lhs - *rhs));
        }
        return lhs;
    }

    Result<double> product(std::size_t depth) {
        auto lhs = unary(depth);
        while (lhs) {
            const auto operation = peek();
            if (operation != '*' && operation != '/' && operation != '%') break;
            consume();
            auto rhs = unary(depth);
            if (!rhs) return rhs;
            if (operation != '*' && *rhs == 0) {
                lhs = checkedValue(zeroDivisor());
                continue;
            }
            switch (operation) {
            case '*': lhs = checkedValue(finite(*lhs * *rhs)); break;
            case '/': lhs = checkedValue(finite(*lhs / *rhs)); break;
            case '%': lhs = checkedValue(finite(std::fmod(*lhs, *rhs))); break;
            }
        }
        return lhs;
    }

    Result<double> unary(std::size_t depth) {
        if (depth > maxDepth || tokens_ >= maxTokens) return limit();
        const auto sign = peek();
        if (sign != '+' && sign != '-') return power(depth);
        consume();
        auto value = unary(depth + 1);
        if (value && sign == '-') *value = -*value;
        return value;
    }

    Result<double> power(std::size_t depth) {
        auto base = primary(depth);
        if (!base || !take('^')) return base;
        auto exponent = unary(depth + 1);
        if (!exponent) return exponent;
        if (*base == 0 && *exponent < 0) return checkedValue(zeroDivisor());
        return checkedValue(finite(std::pow(*base, *exponent)));
    }

    Result<double> primary(std::size_t depth) {
        if (take('(')) {
            auto result = sum(depth + 1);
            if (!result) return result;
            if (!take(')')) return syntax();
            return result;
        }
        const auto first = peek();
        if (detail::asciiDigit(first) || first == '.') return number();
        if (!detail::asciiLetter(first)) return syntax();

        const auto begin = text_;
        std::size_t length = 0;
        while (length < begin.size() && detail::asciiLetter(begin[length])) ++length;
        consume(length);
        const auto name = begin.substr(0, length);
        if (name == "pi") return std::numbers::pi;
        if (name == "e") return std::numbers::e;
        if (!take('(')) return syntax();
        return function(name, depth + 1);
    }

    Result<double> function(std::string_view name, std::size_t depth) {
        auto argument = sum(depth);
        if (!argument) return argument;
        if (name == "min" || name == "max") {
            if (!take(',')) return syntax();
            do {
                auto next = sum(depth);
                if (!next) return next;
                *argument = name == "min" ? std::min(*argument, *next) : std::max(*argument, *next);
            } while (take(','));
            if (!take(')')) return syntax();
            return argument;
        }
        if (!take(')')) return syntax();
        return evaluateFunction(name, *argument);
    }

    Result<double> evaluateFunction(std::string_view name, double value) {
        using MathFunction = double (*)(double);
        static constexpr std::pair<std::string_view, MathFunction> functions[] = {
            {"sqrt", [](double x) { return std::sqrt(x); }},
            {"abs", [](double x) { return std::abs(x); }},
            {"ln", [](double x) { return std::log(x); }},
            {"log", [](double x) { return std::log10(x); }},
            {"sin", [](double x) { return std::sin(x); }},
            {"cos", [](double x) { return std::cos(x); }},
            {"tan", [](double x) { return std::tan(x); }},
            {"asin", [](double x) { return std::asin(x); }},
            {"acos", [](double x) { return std::acos(x); }},
            {"atan", [](double x) { return std::atan(x); }},
            {"exp", [](double x) { return std::exp(x); }},
            {"floor", [](double x) { return std::floor(x); }},
            {"ceil", [](double x) { return std::ceil(x); }},
            {"round", [](double x) { return std::round(x); }},
        };
        if ((name == "sqrt" && value < 0) || ((name == "ln" || name == "log") && value <= 0) ||
            ((name == "asin" || name == "acos") && std::abs(value) > 1))
            return checkedValue(domain());
        for (const auto& [functionName, evaluate] : functions) {
            if (functionName == name) return checkedValue(finite(evaluate(value)));
        }
        return syntax();
    }

    Result<double> number() {
        double value = 0;
        const auto* begin = text_.data();
        const auto [end, error] = std::from_chars(begin, begin + text_.size(), value);
        if (error == std::errc::invalid_argument) return syntax();
        consume(static_cast<std::size_t>(end - begin));
        if (error == std::errc::result_out_of_range) return checkedValue(range());
        return checkedValue(finite(value));
    }

    char peek() noexcept {
        while (!text_.empty() && spaces.contains(text_.front())) text_.remove_prefix(1);
        return text_.empty() ? '\0' : text_.front();
    }

    void consume(std::size_t bytes = 1) noexcept {
        text_.remove_prefix(bytes);
        ++tokens_;
    }

    bool take(char ch) noexcept {
        if (peek() != ch) return false;
        consume();
        return true;
    }

    std::string_view text_;
    std::size_t tokens_ = 0;
    std::optional<Error> arithmeticError_;
};

} // namespace

Result<std::string> evaluateCalculator(std::string_view expression) {
    if (expression.size() > maxInput) return limit();
    auto number = Expression(expression).evaluate();
    if (!number) return std::unexpected(number.error());

    std::array<char, 32> output{};
    const auto value = *number == 0 ? 0.0 : *number;
    const auto [end, error] = std::to_chars(output.data(), output.data() + output.size(),
                                           value, std::chars_format::general, 12);
    if (error != std::errc{}) return range();
    try {
        return std::string(output.data(), end);
    } catch (const std::bad_alloc&) {
        return fail(ErrorCode::CORE_003, "Calculator result allocation failed");
    }
}

CalculatorProvider::CalculatorProvider(ClipboardWriter& clipboard, core::MonotonicNow now)
    : clipboard_(clipboard), now_(now ? std::move(now) : core::MonotonicNow(core::monoNow)) {}

Result<RequestHandle> CalculatorProvider::query(LauncherQuery query, std::stop_token cancellation,
                                                 Completion<LauncherResults> completion) {
    if (!completion) return fail(ErrorCode::EXT_001, "Calculator completion is required");
    if (auto active = detail::checkDeadline(now_, query.deadline, cancellation); !active)
        return std::unexpected(active.error());

    currentId_.clear();
    currentValue_.clear();
    try {
        LauncherResults results{query.id, {}};
        if (query.maxResults != 0 && query.maxResultBytes != 0 &&
            query.text.size() <= maxInput && looksLikeExpression(query.text)) {
            auto value = evaluateCalculator(query.text);
            if (auto active = detail::checkDeadline(now_, query.deadline, cancellation); !active)
                return detail::deliver<LauncherResults>(completion, std::unexpected(active.error()));
            if (!value) {
                if (value.error().code == ErrorCode::LAUNCHER_004 || value.error().code == ErrorCode::LAUNCHER_008)
                    return detail::deliver<LauncherResults>(completion, std::move(results));
                return detail::deliver<LauncherResults>(completion, std::unexpected(value.error()));
            }
            if (nextId_ == std::numeric_limits<std::uint64_t>::max())
                return fail(ErrorCode::CORE_003, "Calculator result IDs exhausted");
            LauncherResult entry{std::to_string(nextId_), std::move(*value), std::move(query.text), {}};
            if (detail::resultBytes(entry) <= query.maxResultBytes) {
                results.entries.push_back(std::move(entry));
                currentValue_ = results.entries.front().title;
                currentId_ = results.entries.front().id;
                ++nextId_;
            }
        }
        if (auto active = detail::checkDeadline(now_, query.deadline, cancellation); !active) {
            currentId_.clear();
            currentValue_.clear();
            return detail::deliver<LauncherResults>(completion, std::unexpected(active.error()));
        }
        return detail::deliver<LauncherResults>(completion, std::move(results));
    } catch (const std::bad_alloc&) {
        return fail(ErrorCode::CORE_003, "Calculator query allocation failed");
    }
}

Result<RequestHandle> CalculatorProvider::activate(LauncherResultId result, ActionContext context,
                                                    Completion<ActionReceipt> completion) {
    if (!completion) return fail(ErrorCode::EXT_001, "Calculator completion is required");
    if (auto active = detail::checkDeadline(now_, context.deadline); !active)
        return std::unexpected(active.error());
    if (currentId_.empty() || result != currentId_)
        return detail::deliver<ActionReceipt>(completion, fail(ErrorCode::LAUNCHER_003, "Calculator result expired"));

    // A formatted double fits in this buffer. Keep the port's view valid during reentrant calls.
    std::array<char, 32> value{};
    std::ranges::copy(currentValue_, value.begin());
    auto written = clipboard_.writeText({value.data(), currentValue_.size()}, context.deadline);
    if (!written) return detail::deliver<ActionReceipt>(completion, std::unexpected(written.error()));
    return detail::deliver<ActionReceipt>(completion, ActionReceipt::Accepted);
}

} // namespace jgt::launcher
