#pragma once

#include <fontconfig/fontconfig.h>

#include <memory>
#include <string_view>

namespace jgt::test {

struct TextSample {
    std::string_view name;
    std::string_view text;
    std::u32string_view codepoints;
    const char* family;
    const char* language;
};

inline constexpr TextSample latin{"Latin", "office", U"office", "Noto Sans", "en"};
inline constexpr TextSample romanian{"Romanian", "\u0103 \u00E2 \u00EE \u0219 \u021B \u0102 \u00C2 \u00CE \u0218 \u021A",
    U"\u0103\u00E2\u00EE\u0219\u021B\u0102\u00C2\u00CE\u0218\u021A", "Noto Sans", "ro"};
inline constexpr TextSample arabic{"Arabic", "مرحبا", U"مرحبا", "Noto Sans Arabic", "ar"};
inline constexpr TextSample cjk{"CJK", "日本語", U"日本語", "Noto Sans CJK JP", "ja"};
inline constexpr TextSample emoji{"emoji", "😀", U"😀", "Noto Color Emoji", "und"};
inline constexpr TextSample familyEmoji{"emoji ZWJ", "\U0001F469\u200D\U0001F469\u200D\U0001F467",
    U"\U0001F469\U0001F467", "Noto Color Emoji", "und"};
inline constexpr std::string_view mixedBidi = "ABC مرحبا XYZ";

using FontPattern = std::unique_ptr<FcPattern, decltype(&FcPatternDestroy)>;

// FcFontMatch may return a close substitute. Require the named family and its advertised coverage.
inline FontPattern matchFont(const TextSample& sample) {
    FontPattern query{FcPatternCreate(), FcPatternDestroy};
    const std::unique_ptr<FcCharSet, decltype(&FcCharSetDestroy)> wanted{FcCharSetCreate(), FcCharSetDestroy};
    FontPattern match{nullptr, FcPatternDestroy};
    if (!query || !wanted) {
        return match;
    }
    for (const auto cp : sample.codepoints) {
        if (!FcCharSetAddChar(wanted.get(), cp)) {
            return match;
        }
    }
    if (!FcPatternAddString(query.get(), FC_FAMILY, reinterpret_cast<const FcChar8*>(sample.family)) ||
        !FcPatternAddString(query.get(), FC_LANG, reinterpret_cast<const FcChar8*>(sample.language)) ||
        !FcPatternAddCharSet(query.get(), FC_CHARSET, wanted.get()) ||
        !FcConfigSubstitute(nullptr, query.get(), FcMatchPattern)) {
        return match;
    }
    FcDefaultSubstitute(query.get());
    FcResult status;
    match.reset(FcFontMatch(nullptr, query.get(), &status));
    FcCharSet* available = nullptr;
    if (match && FcPatternGetCharSet(match.get(), FC_CHARSET, 0, &available) == FcResultMatch &&
        FcCharSetIsSubset(wanted.get(), available)) {
        FcChar8* family = nullptr;
        for (int i = 0; FcPatternGetString(match.get(), FC_FAMILY, i, &family) == FcResultMatch; ++i) {
            if (std::string_view{reinterpret_cast<const char*>(family)} == sample.family) {
                return match;
            }
        }
    }
    match.reset();
    return match;
}

} // namespace jgt::test
