#include <jgt/theme/theme.hpp>

#include "builtin_themes.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <fcntl.h>
#include <ranges>
#include <set>
#include <sys/stat.h>
#include <unistd.h>

#include <jgt/core/detail/bounded_json.hpp>

namespace jgt::theme {
namespace {

using Json = nlohmann::json;
constexpr auto invalidCode = ErrorCode::THEME_001;
constexpr auto contrastCode = ErrorCode::THEME_002;
constexpr std::size_t maxBytes = 256 * 1024;

constexpr std::size_t maxCatalogueSize = 256;
constexpr std::size_t maxCatalogueScan = 512;
constexpr std::size_t maxCatalogueChecks = 256;

std::optional<Json> builtin(std::string_view id) {
    const auto documents = detail::builtinDocuments();
    const auto found = std::ranges::find(documents, id, &detail::BuiltinDocument::id);
    if (found == documents.end()) {
        return std::nullopt;
    }
    return core::detail::BoundedJson::parse(found->json, 16);
}

void stripMetadata(Json& document) {
    for (const auto key : {"id", "name", "schemaVersion", "attribution"}) {
        document.erase(key);
    }
}

const Json& dark() {
    static const auto tokens = [] {
        auto stock = builtin("builtin:jgt-dark");
        if (!stock || !stock->is_object()) {
            return Json{};
        }
        stripMetadata(*stock);
        return std::move(*stock);
    }();
    return tokens;
}

bool label(const Json& value, std::size_t limit = 80) {
    const auto* text = value.get_ptr<const std::string*>();
    return text && !text->empty() && text->size() <= limit &&
        std::ranges::none_of(*text, [](unsigned char ch) { return ch < 32 || ch == 127; });
}

bool validId(std::string_view id) {
    if (id.size() > 80 || (!id.starts_with("user:") && !id.starts_with("builtin:"))) {
        return false;
    }
    id.remove_prefix(id.find(':') + 1);
    bool nextAlnum = true;
    for (const char ch : id) {
        const bool alnum = (ch >= 'a' && ch <= 'z') || (ch >= '0' && ch <= '9');
        if (!alnum && (nextAlnum || (ch != '.' && ch != '-'))) {
            return false;
        }
        nextAlnum = !alnum;
    }
    return !nextAlnum;
}

std::optional<Json> readTheme(const std::filesystem::path& path) {
    // No OS-layer link dependency. Open first, check the actual object and bound each read.
    const int fd = ::open(path.c_str(), O_RDONLY | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK);
    if (fd < 0) {
        return std::nullopt;
    }
    struct CloseFd {
        int fd;
        ~CloseFd() { ::close(fd); }
    } guard{fd};
    struct stat status {};
    if (::fstat(fd, &status) != 0 || !S_ISREG(status.st_mode) || status.st_size < 0 ||
        static_cast<std::uintmax_t>(status.st_size) > maxBytes) {
        return std::nullopt;
    }
    std::string bytes;
    std::array<char, 8192> chunk{};
    for (;;) {
        const auto count = ::read(fd, chunk.data(), chunk.size());
        if (count < 0 && errno == EINTR) {
            continue;
        }
        if (count < 0 || static_cast<std::size_t>(count) > maxBytes - bytes.size()) {
            return std::nullopt;
        }
        if (count == 0) {
            return core::detail::BoundedJson::parse(bytes, 16);
        }
        bytes.append(chunk.data(), static_cast<std::size_t>(count));
    }
}

bool within(const Json& value, double min, double max, bool integer = false) {
    return (integer ? value.is_number_integer() : value.is_number()) && value >= min && value <= max;
}

bool validAdjustments(const Json& adjustments) {
    const auto& roles = dark()["colour"];
    if (!adjustments.is_array() || adjustments.size() > roles.size()) {
        return false;
    }
    std::set<std::string> seen;
    for (const auto& adjustment : adjustments) {
        if (!adjustment.is_object() || adjustment.size() != 4 ||
            !adjustment.contains("role") || !label(adjustment["role"]) ||
            !adjustment.contains("upstreamName") || !label(adjustment["upstreamName"]) ||
            !adjustment.contains("mixTarget") ||
            !adjustment.contains("ratio") || !within(adjustment["ratio"], 0, 1) ||
            adjustment["ratio"] == 0) {
            return false;
        }
        const auto& role = adjustment["role"].get_ref<const std::string&>();
        const auto& target = adjustment["mixTarget"];
        if (!roles.contains(role) || !seen.insert(role).second ||
            (target != "text" && target != "background" && target != "black" && target != "white")) {
            return false;
        }
    }
    return true;
}

bool validAttribution(const Json& attribution, std::vector<Issue>& issues) {
    const Json::json_pointer path("/attribution");
    if (!attribution.is_object()) {
        issues.push_back({path.to_string(), invalidCode});
        return false;
    }
    for (const auto& [key, value] : attribution.items()) {
        bool valid = false;
        if (key == "adjustments") {
            valid = validAdjustments(value);
        } else if (key == "repo" || key == "revision") {
            valid = label(value, key == "repo" ? 256 : 128);
        } else if (key == "family" || key == "variant" || key == "licence") {
            valid = label(value);
        }
        if (!valid) {
            issues.push_back({(path / key).to_string(), invalidCode});
            return false;
        }
    }
    return true;
}

bool validLeaf(const Json& value, std::string_view group, std::string_view key) {
    if (group == "colour") {
        const auto* hex = value.get_ptr<const std::string*>();
        return hex && hex->size() == 7 && hex->front() == '#' &&
            hex->find_first_not_of("0123456789abcdefABCDEF", 1) == hex->npos;
    }
    if (key == "appearance") {
        return value == "light" || value == "dark";
    }
    if (key == "families") {
        if (!value.is_array() || value.empty() || value.size() > 8) {
            return false;
        }
        std::set<std::string> seen;
        return std::ranges::all_of(value, [&](const Json& name) {
            return label(name) && seen.insert(name.get<std::string>()).second;
        });
    }
    if (group == "typography") {
        if (key == "size") return within(value, 8, 96);
        if (key == "weight") return within(value, 100, 900, true);
        return within(value, 1, 3);
    }
    if (group == "border") {
        if (key == "focusWidth") return within(value, 1, 8);
        return within(value, 0, key == "focusOffset" ? 16 : 8);
    }
    if (group == "opacity" || group == "interaction" || key == "shadowOpacity") {
        return within(value, 0, 1);
    }
    if (key == "blur") return value.is_boolean();
    if (key == "shadowOffsetY") return within(value, -32, 32);
    if (group == "motion") {
        if (key == "easing") {
            return value == "linear" || value == "ease-in" || value == "ease-out" || value == "ease-in-out";
        }
        return within(value, 0, 2000, true);
    }
    const bool positive = key == "controlMin" || key == "targetMin" || key == "iconSize";
    return within(value, positive ? 1 : 0, 128);
}

bool checkTokens(const Json& document, const Json& spec, const Json::json_pointer& path,
                 std::string_view group, std::vector<Issue>& issues) {
    if (!document.is_object()) {
        issues.push_back({path.to_string(), invalidCode});
        return false;
    }
    for (const auto& [key, value] : document.items()) {
        const auto expected = spec.find(key);
        const auto at = path / key;
        if (expected == spec.end()) {
            issues.push_back({at.to_string(), invalidCode});
            return false;
        }
        if (expected->is_object()) {
            if (!checkTokens(value, *expected, at, group.empty() ? std::string_view(key) : group, issues)) {
                return false;
            }
        } else if (!validLeaf(value, group, key)) {
            issues.push_back({at.to_string(), invalidCode});
            return false;
        }
    }
    return true;
}

bool complete(const Json& value, const Json& spec, const Json::json_pointer& path,
              std::vector<Issue>& issues) {
    for (const auto& [key, token] : spec.items()) {
        const auto item = value.find(key);
        const auto at = path / key;
        if (item == value.end()) {
            issues.push_back({at.to_string(), invalidCode});
            return false;
        }
        if (token.is_object() && !complete(*item, token, at, issues)) {
            return false;
        }
    }
    return true;
}

std::optional<Json> resolveTokens(const std::filesystem::path& directory, const std::string& id,
                                  std::set<std::string>& visited, unsigned depth,
                                  std::vector<Issue>& issues, ThemeInfo* info = nullptr) {
    if (!validId(id) || depth > 4 || !visited.insert(id).second) {
        issues.push_back({"/inherits", invalidCode});
        return std::nullopt;
    }
    const bool isBuiltin = id.starts_with("builtin:");
    auto doc = isBuiltin ? builtin(id)
        : directory.empty() ? std::nullopt : readTheme(directory / (id.substr(5) + ".json"));
    if (!doc || !doc->is_object()) {
        issues.push_back({isBuiltin ? "/id" : "", invalidCode});
        return std::nullopt;
    }
    if (!doc->contains("id") || (*doc)["id"] != id) {
        issues.push_back({"/id", invalidCode});
        return std::nullopt;
    }
    if (!doc->contains("name") || !label((*doc)["name"])) {
        issues.push_back({"/name", invalidCode});
        return std::nullopt;
    }
    if (!doc->contains("schemaVersion") || !(*doc)["schemaVersion"].is_number_integer() ||
        (*doc)["schemaVersion"] != 1) {
        issues.push_back({"/schemaVersion", invalidCode});
        return std::nullopt;
    }
    const auto attribution = doc->find("attribution");
    if (attribution != doc->end() && !validAttribution(*attribution, issues)) {
        return std::nullopt;
    }
    if (info) {
        info->id = id;
        info->name = (*doc)["name"].get<std::string>();
        info->builtin = isBuiltin;
        if (attribution != doc->end()) {
            info->family = attribution->value("family", std::string{});
            info->variant = attribution->value("variant", std::string{});
            info->attribution = {
                attribution->value("repo", std::string{}),
                attribution->value("revision", std::string{}),
                attribution->value("licence", std::string{}),
                attribution->contains("adjustments") ? (*attribution)["adjustments"].size() : 0,
            };
        }
    }

    auto base = Json::object();
    if (auto parent = doc->find("inherits"); parent != doc->end()) {
        const auto* name = parent->get_ptr<const std::string*>();
        if (!name || (isBuiltin && !name->starts_with("builtin:"))) {
            issues.push_back({"/inherits", invalidCode});
            return std::nullopt;
        }
        auto inherited = resolveTokens(directory, *name, visited, depth + 1, issues);
        if (!inherited) {
            return std::nullopt;
        }
        base = std::move(*inherited);
        doc->erase(parent);
    }
    stripMetadata(*doc);
    if (!checkTokens(*doc, dark(), Json::json_pointer{}, "", issues)) {
        return std::nullopt;
    }
    base.update(*doc, true);
    return base;
}

using Rgb = std::array<double, 3>;

Rgb rgb(const Json& token) {
    const auto& hex = token.get_ref<const std::string&>();
    const auto value = std::stoul(hex.substr(1), nullptr, 16);
    return {static_cast<double>((value >> 16) & 255) / 255,
            static_cast<double>((value >> 8) & 255) / 255,
            static_cast<double>(value & 255) / 255};
}

Rgb over(Rgb foreground, Rgb background, double alpha) {
    for (std::size_t ch = 0; ch < foreground.size(); ++ch) {
        foreground[ch] = foreground[ch] * alpha + background[ch] * (1 - alpha);
    }
    return foreground;
}

double luminance(Rgb color) {
    for (auto& ch : color) {
        ch = ch <= 0.04045 ? ch / 12.92 : std::pow((ch + 0.055) / 1.055, 2.4);
    }
    return 0.2126 * color[0] + 0.7152 * color[1] + 0.0722 * color[2];
}

std::vector<Issue> contrast(const Json& tokens, double alpha) {
    std::vector<Issue> issues;
    const auto& colours = tokens["colour"];
    for (const double backdrop : {0.0, 1.0}) {
        const Rgb behind{backdrop, backdrop, backdrop};
        const auto test = [&](const char* foreground, Rgb background, double threshold, double opacity = 1) {
            const auto one = luminance(over(rgb(colours[foreground]), background, opacity));
            const auto two = luminance(background);
            const auto ratio = (std::max(one, two) + 0.05) / (std::min(one, two) + 0.05);
            if (ratio < threshold) {
                issues.push_back({std::string("/colour/") + foreground, contrastCode, ratio,
                                  threshold, backdrop == 1});
            }
        };
        for (const auto surface : {"background", "surface", "raised"}) {
            const auto fill = over(rgb(colours[surface]), behind, alpha);
            for (const double state : {0.0, tokens["interaction"]["hover"].get<double>(),
                                      tokens["interaction"]["pressed"].get<double>(),
                                      tokens["interaction"]["selected"].get<double>()}) {
                const auto effective = over(rgb(colours["accent"]), fill, state);
                for (const auto role : {"text", "textMuted"}) test(role, effective, 4.5);
                for (const auto role : {"border", "focus", "accent", "selection",
                                        "info", "success", "warning", "danger"}) test(role, effective, 3);
            }
            test("textDisabled", fill, 4.5, tokens["opacity"]["disabled"].get<double>());
        }
        test("onAccent", rgb(colours["accent"]), 4.5);
        test("onSelection", rgb(colours["selection"]), 4.5);
    }
    return issues;
}

Theme resolveTheme(const std::filesystem::path& directory, std::string_view name,
                   ThemeInfo* info = nullptr) try {
    Theme result;
    result.id = name.find(':') == name.npos ? "builtin:" + std::string(name) : std::string(name);
    if (dark().empty()) {
        result.issues.push_back({"", invalidCode});
        return result;
    }
    std::set<std::string> visited;
    auto tokens = resolveTokens(directory, result.id, visited, 0, result.issues, info);
    if (!tokens || !complete(*tokens, dark(), Json::json_pointer{}, result.issues)) {
        return result;
    }
    const auto alpha = (*tokens)["opacity"]["panel"].get<double>();
    result.issues = contrast(*tokens, alpha);
    if (!result.issues.empty()) {
        if (alpha >= 1 || !contrast(*tokens, 1).empty()) {
            return result;
        }
        (*tokens)["opacity"]["panel"] = 1;
    }
    if (info) {
        info->appearance = (*tokens)["appearance"].get<std::string>();
    }
    result.tokens = std::move(*tokens);
    return result;
} catch (const nlohmann::json::exception&) {
    return {{}, {}, {{"", invalidCode}}};
}

Diff diffTokens(const Json& before, const Json& after) {
    const auto changed = [&](const char* key) {
        const auto token = before.find(key);
        return token == before.end() || *token != after[key];
    };
    Diff diff;
    diff.layout = changed("typography") || changed("spacing") || changed("geometry") || changed("border");
    diff.paint = diff.layout || changed("colour") || changed("opacity") || changed("effects") ||
        changed("appearance") || changed("interaction");
    diff.motion = changed("motion");
    return diff;
}

} // namespace

bool Theme::valid() const {
    // Contrast issues are recoverable only when an effective candidate is available.
    return !tokens.is_null() && !tokens.empty();
}

ThemeEngine::ThemeEngine(std::filesystem::path userDirectory)
    : directory_(std::move(userDirectory)), active_(resolve("jgt-dark")) {}

Theme ThemeEngine::resolve(std::string_view name) const {
    return resolveTheme(directory_, name);
}

std::vector<ThemeInfo> ThemeEngine::catalogue() const {
    std::vector<ThemeInfo> entries;
    static const auto builtins = [] {
        std::vector<ThemeInfo> result;
        for (const auto& document : detail::builtinDocuments()) {
            ThemeInfo info;
            if (resolveTheme({}, document.id, &info).valid()) {
                result.push_back(std::move(info));
            }
        }
        std::ranges::sort(result, {}, &ThemeInfo::id);
        return result;
    }();
    entries = builtins;
    if (entries.size() >= maxCatalogueSize) {
        entries.resize(maxCatalogueSize);
        return entries;
    }
    if (directory_.empty()) {
        return entries;
    }

    std::error_code error;
    std::vector<std::string> candidates;
    std::size_t visited = 0;
    for (auto it = std::filesystem::directory_iterator(directory_, error);
         !error && it != std::filesystem::directory_iterator{} && visited < maxCatalogueScan;
         it.increment(error), ++visited) {
        const auto filename = it->path().filename().string();
        if (!filename.ends_with(".json") || filename.size() > 80) {
            continue;
        }
        auto id = "user:" + filename.substr(0, filename.size() - 5);
        if (validId(id)) {
            candidates.push_back(std::move(id));
        }
    }
    std::ranges::sort(candidates);
    for (const auto& id : candidates | std::views::take(maxCatalogueChecks)) {
        if (entries.size() == maxCatalogueSize) {
            break;
        }
        ThemeInfo info;
        if (resolveTheme(directory_, id, &info).valid()) {
            entries.push_back(std::move(info));
        }
    }
    return entries;
}

Result<Diff> ThemeEngine::switchTheme(std::string_view name) {
    auto next = resolve(name);
    if (!next.valid()) {
        const auto code = next.issues.empty() ? invalidCode : next.issues.front().code;
        return fail(code, "Theme candidate failed validation");
    }
    const auto diff = diffTokens(active_.tokens, next.tokens);
    if (active_.valid() && (active_.id != next.id || active_.tokens != next.tokens)) {
        previous_ = std::move(active_);
    }
    active_ = std::move(next);
    return diff;
}

Result<Diff> ThemeEngine::rollback() {
    if (!previous_) {
        return fail(invalidCode, "No previous theme to restore");
    }
    const auto diff = diffTokens(active_.tokens, previous_->tokens);
    active_ = std::move(*previous_);
    previous_.reset();
    return diff;
}

} // namespace jgt::theme
