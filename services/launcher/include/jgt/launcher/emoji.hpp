#pragma once

#include <jgt/launcher/calculator.hpp>

namespace jgt::launcher {

enum class EmojiLanguage { English, Romanian };

class EmojiProvider final : public extensions::LauncherProvider {
public:
    EmojiProvider(ClipboardWriter& clipboard, EmojiLanguage language = EmojiLanguage::English,
                  core::MonotonicNow now = core::monoNow);
    extensions::ProviderId id() const noexcept override { return "emoji"; }
    // Both operations deliver completions synchronously on the caller's thread.
    Result<extensions::RequestHandle> query(
        extensions::LauncherQuery query, std::stop_token cancellation,
        extensions::Completion<extensions::LauncherResults> completion) override;
    Result<extensions::RequestHandle> activate(
        extensions::LauncherResultId result, extensions::ActionContext context,
        extensions::Completion<extensions::ActionReceipt> completion) override;
    Result<std::vector<extensions::LauncherResult>> variants(std::string_view base) const;

private:
    ClipboardWriter& clipboard_;
    EmojiLanguage language_;
    core::MonotonicNow now_;
};

} // namespace jgt::launcher
