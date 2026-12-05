#pragma once

#include <jgt/extensions/launcher_provider.hpp>

namespace jgt::launcher {

// Evaluates and formats a bounded expression using locale-independent arithmetic syntax.
// Trigonometric functions take angles in radians, and inverse functions return radians.
Result<std::string> evaluateCalculator(std::string_view expression);

class ClipboardWriter {
public:
    virtual ~ClipboardWriter() = default;
    virtual Result<void> writeText(std::string_view text, core::MonoTime deadline) noexcept = 0;
};

class CalculatorProvider final : public extensions::LauncherProvider {
public:
    explicit CalculatorProvider(ClipboardWriter& clipboard,
                                core::MonotonicNow now = core::monoNow);
    extensions::ProviderId id() const noexcept override { return "calculator"; }
    // query() and activate() deliver completions synchronously on the caller's
    // thread before returning.
    Result<extensions::RequestHandle> query(
        extensions::LauncherQuery query, std::stop_token cancellation,
        extensions::Completion<extensions::LauncherResults> completion) override;
    Result<extensions::RequestHandle> activate(
        extensions::LauncherResultId result, extensions::ActionContext context,
        extensions::Completion<extensions::ActionReceipt> completion) override;

private:
    ClipboardWriter& clipboard_;
    core::MonotonicNow now_;
    std::string currentId_;
    std::string currentValue_;
    std::uint64_t nextId_ = 1;
};

} // namespace jgt::launcher
