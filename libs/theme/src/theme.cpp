#include <jgt/theme/theme.hpp>

#include "builtin_themes.hpp"

#include <algorithm>
#include <array>
#include <cerrno>
#include <chrono>
#include <cmath>
#include <exception>
#include <format>
#include <ranges>
#include <set>
#include <utility>
#include <variant>

#include <dirent.h>
#include <fcntl.h>
#include <sys/stat.h>

#include <jgt/core/detail/bounded_json.hpp>
#include <jgt/os/atomic_file.hpp>

namespace jgt::theme {
namespace {

using Json = nlohmann::json;
constexpr auto invalidCode = ErrorCode::THEME_001;
constexpr auto contrastCode = ErrorCode::THEME_002;
constexpr auto importCode = ErrorCode::THEME_003;
constexpr std::string_view defaultId = "builtin:jgt-dark";
constexpr std::size_t maxBytes = 256 * 1024;
constexpr std::size_t maxStateBytes = maxBytes + 512;
constexpr std::size_t maxJsonNodes = 8192;
constexpr unsigned maxInheritanceDepth = 4;
constexpr std::size_t maxStyles = 64;
constexpr auto activeFile = "theme-active.json";
constexpr auto recoveryFile = "theme-last-known-good.json";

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
        stock->erase("styles");
        return std::move(*stock);
    }();
    return tokens;
}

bool label(const Json& value, std::size_t limit = 80) {
    const auto* text = value.get_ptr<const std::string*>();
    return text && !text->empty() && text->size() <= limit &&
        std::ranges::none_of(*text, [](unsigned char ch) { return ch < 32 || ch == 127; });
}

bool validName(std::string_view id, std::size_t limit) {
    if (id.size() > limit) {
        return false;
    }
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

bool validId(std::string_view id) {
    return (id.starts_with("user:") || id.starts_with("builtin:")) && id.size() <= 80 &&
        validName(id.substr(id.find(':') + 1), 75);
}

std::optional<Json> readTheme(const std::filesystem::path& path) {
    const auto bytes = os::readFileBounded(path, maxBytes);
    return bytes ? core::detail::BoundedJson::parse(*bytes, 16, maxJsonNodes) : std::nullopt;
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
        } else if (key == "family" || key == "variant" || key == "licence" || key == "author") {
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

struct StyleSlot {
    std::string_view name;
    std::string_view tokenGroup;
    TokenGroup group;
};

constexpr std::array styleSlots{
    StyleSlot{"background", "colour", TokenGroup::Colours},
    StyleSlot{"foreground", "colour", TokenGroup::Colours},
    StyleSlot{"typography", "typography", TokenGroup::Typography},
    StyleSlot{"padding", "spacing", TokenGroup::Spacing},
    StyleSlot{"radius", "geometry", TokenGroup::Radii},
    StyleSlot{"duration", "motion", TokenGroup::Motion},
    StyleSlot{"opacity", "opacity", TokenGroup::Opacity},
};

const Json* styleToken(const Json& tokens, const StyleSlot& slot, const Json& role) {
    const auto* name = role.get_ptr<const std::string*>();
    if (!name) return nullptr;

    const auto& group = tokens[slot.tokenGroup];
    const auto& roles = slot.group == TokenGroup::Typography ? group["roles"] : group;
    const auto token = roles.find(*name);
    if (token == roles.end()) return nullptr;

    // The colour and opacity roles below use the same validated surface pairs as the theme.
    if (slot.name == "background" && *name != "background" && *name != "surface" && *name != "raised")
        return nullptr;
    if (slot.name == "foreground" && *name != "text" && *name != "textMuted") return nullptr;
    if (slot.group == TokenGroup::Radii && *name != "radius" && *name != "panelRadius") return nullptr;
    if (slot.group == TokenGroup::Motion && *name == "easing") return nullptr;
    if (slot.group == TokenGroup::Opacity && *name != "panel") return nullptr;
    return &*token;
}

bool validStyles(const Json& styles) {
    if (!styles.is_object() || styles.size() > maxStyles) return false;
    for (const auto& [name, definition] : styles.items()) {
        if (!validName(name, 40) || !definition.is_object()) return false;
        for (const auto& [key, value] : definition.items()) {
            if (key == "inherits") {
                const auto* parent = value.get_ptr<const std::string*>();
                if (!parent || !validName(*parent, 40)) return false;
            } else if (key == "tokens" && value.is_object()) {
                for (const auto& [slotName, role] : value.items()) {
                    const auto slot = std::ranges::find(styleSlots, slotName, &StyleSlot::name);
                    if (slot == styleSlots.end() || !styleToken(dark(), *slot, role)) return false;
                }
            } else {
                return false;
            }
        }
    }
    return true;
}

std::optional<Json> resolveStyle(const Json& definitions, const Json& tokens, const std::string& name,
                                 std::set<std::string>& visited, unsigned depth) {
    const auto definition = definitions.find(name);
    if (definition == definitions.end() || depth > maxInheritanceDepth || !visited.insert(name).second) {
        return std::nullopt;
    }
    auto resolved = Json::object();
    if (const auto parent = definition->find("inherits"); parent != definition->end()) {
        auto inherited = resolveStyle(definitions, tokens, parent->get_ref<const std::string&>(),
                                      visited, depth + 1);
        if (!inherited) return std::nullopt;
        resolved = std::move(*inherited);
    }
    if (const auto overrides = definition->find("tokens"); overrides != definition->end()) {
        for (const auto& [key, role] : overrides->items()) {
            const auto slot = std::ranges::find(styleSlots, key, &StyleSlot::name);
            resolved[key] = *styleToken(tokens, *slot, role);
        }
    }
    return resolved;
}

std::optional<Json> resolveStyles(const Json& custom, const Json& tokens) {
    static const Json defaults{
        {"panel", {{"tokens", {{"background", "surface"}, {"foreground", "text"},
                              {"typography", "body"}, {"padding", "md"}, {"radius", "panelRadius"},
                              {"duration", "enterMs"}, {"opacity", "panel"}}}}},
        {"bar", {{"inherits", "panel"}, {"tokens", {{"padding", "sm"}}}}},
        {"button", {{"inherits", "panel"}, {"tokens", {{"background", "raised"}, {"typography", "label"},
                                                      {"radius", "radius"}, {"duration", "stateMs"}}}}},
        {"tooltip", {{"inherits", "panel"}, {"tokens", {{"padding", "xs"}, {"typography", "caption"}}}}},
        {"osd", {{"inherits", "panel"}, {"tokens", {{"typography", "title"}}}}},
    };
    auto definitions = defaults;
    definitions.update(custom, true);
    if (definitions.size() > maxStyles) return std::nullopt;
    auto styles = Json::object();
    for (const auto& [name, definition] : definitions.items()) {
        std::set<std::string> visited;
        auto style = resolveStyle(definitions, tokens, name, visited, 0);
        if (!style) return std::nullopt;
        styles[name] = std::move(*style);
    }
    return styles;
}

struct ResolvedSource {
    Json tokens = Json::object();
    Json styles = Json::object();
};

std::optional<ResolvedSource> resolveTokens(const std::filesystem::path& directory, const std::string& id,
                                  std::set<std::string>& visited, unsigned depth,
                                  std::vector<Issue>& issues, ThemeInfo* info = nullptr,
                                  Json* metadata = nullptr, const Json* supplied = nullptr) {
    if (!validId(id) || depth > maxInheritanceDepth || !visited.insert(id).second) {
        issues.push_back({"/inherits", invalidCode});
        return std::nullopt;
    }
    const bool isBuiltin = id.starts_with("builtin:");
    auto doc = supplied ? std::optional<Json>(*supplied) : isBuiltin ? builtin(id)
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
                attribution->value("author", std::string{}),
            };
        }
    }

    if (metadata) {
        for (const auto key : {"id", "name", "schemaVersion", "attribution"}) {
            if (doc->contains(key)) (*metadata)[key] = (*doc)[key];
        }
    }

    ResolvedSource base;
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
    if (const auto styles = doc->find("styles"); styles != doc->end()) {
        if (!validStyles(*styles)) {
            issues.push_back({"/styles", invalidCode});
            return std::nullopt;
        }
        base.styles.update(*styles, true);
        doc->erase(styles);
    }
    stripMetadata(*doc);
    if (!checkTokens(*doc, dark(), Json::json_pointer{}, "", issues)) {
        return std::nullopt;
    }
    base.tokens.update(*doc, true);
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
                   ThemeInfo* info = nullptr, const Json* supplied = nullptr) try {
    Theme result;
    const bool bare = name.find(':') == name.npos;
    if (name.size() > (bare ? 72u : 80u)) {
        result.issues.push_back({"/id", invalidCode});
        return result;
    }
    result.id = bare ? "builtin:" + std::string(name) : std::string(name);
    if (dark().empty()) {
        result.issues.push_back({"", invalidCode});
        return result;
    }
    std::set<std::string> visited;
    auto source = resolveTokens(directory, result.id, visited, 0, result.issues, info,
                                &result.document, supplied);
    if (!source || !complete(source->tokens, dark(), Json::json_pointer{}, result.issues)) {
        return result;
    }
    auto& tokens = source->tokens;
    double previousSpacing = 0;
    for (const auto size : {"xs", "sm", "md", "lg", "xl"}) {
        const auto value = tokens["spacing"][size].get<double>();
        if (value < previousSpacing) {
            result.issues.push_back({std::string("/spacing/") + size, invalidCode});
            return result;
        }
        previousSpacing = value;
    }
    const auto alpha = tokens["opacity"]["panel"].get<double>();
    result.issues = contrast(tokens, alpha);
    if (!result.issues.empty()) {
        if (alpha >= 1 || !contrast(tokens, 1).empty()) return result;
        tokens["opacity"]["panel"] = 1;
    }
    auto styles = resolveStyles(source->styles, tokens);
    if (!styles) {
        result.issues.push_back({"/styles", invalidCode});
        return result;
    }
    if (info) info->appearance = tokens["appearance"].get<std::string>();
    result.document.update(tokens);
    if (!source->styles.empty()) result.document["styles"] = std::move(source->styles);
    result.styles = std::move(*styles);
    result.tokens = std::move(tokens);
    return result;
} catch (const nlohmann::json::exception&) {
    return {.id = {}, .tokens = {}, .issues = {{"", invalidCode}}, .styles = {}, .document = {}};
}

bool styleChanged(const Theme& before, const Theme& after, TokenGroup group) {
    const auto removedOrChanged = [&](const Json& left, const Json& right) {
        for (const auto& [name, style] : left.items()) {
            const auto other = right.find(name);
            for (const auto& slot : styleSlots) {
                if (slot.group != group) continue;
                const auto value = style.find(slot.name);
                if (value != style.end() &&
                    (other == right.end() || !other->contains(slot.name) || *value != (*other)[slot.name])) {
                    return true;
                }
            }
        }
        return false;
    };
    return removedOrChanged(before.styles, after.styles) || removedOrChanged(after.styles, before.styles);
}

Diff diffTokens(const Theme& before, const Theme& after) {
    const auto changed = [&](const char* key) { return before.tokens[key] != after.tokens[key]; };
    const auto geometryChanged = [&](const char* key) {
        return before.tokens["geometry"][key] != after.tokens["geometry"][key];
    };
    const auto style = [&](TokenGroup group) { return styleChanged(before, after, group); };
    Diff diff;
    diff.colours = changed("colour") || changed("appearance") || style(TokenGroup::Colours);
    diff.typography = changed("typography") || style(TokenGroup::Typography);
    diff.spacing = changed("spacing") || changed("border") || geometryChanged("iconSize") ||
        geometryChanged("controlMin") || geometryChanged("targetMin") || style(TokenGroup::Spacing);
    diff.radii = geometryChanged("radius") || geometryChanged("panelRadius") || style(TokenGroup::Radii);
    diff.motion = changed("motion") || style(TokenGroup::Motion);
    diff.opacity = changed("opacity") || changed("interaction") || style(TokenGroup::Opacity);
    diff.effects = changed("effects");
    diff.layout = diff.typography || diff.spacing || diff.radii;
    diff.paint = diff.layout || diff.colours || diff.opacity || diff.effects;
    return diff;
}

Result<std::string> digest(std::string_view bytes) {
    const auto hash = os::hashContent(bytes);
    if (!hash) return fail(invalidCode, "Could not hash theme state");
    constexpr std::string_view hex = "0123456789abcdef";
    std::string value;
    value.reserve(hash->size() * 2);
    for (const auto byte : *hash) {
        value.push_back(hex[byte >> 4]);
        value.push_back(hex[byte & 15]);
    }
    return value;
}

Result<std::string> encodeState(const Theme& theme) {
    Json state{{"schemaVersion", 1}, {"id", theme.id}};
    if (theme.id.starts_with("user:")) state["document"] = theme.document;
    const auto hash = digest(state.dump());
    if (!hash) return std::unexpected(hash.error());
    state["sha256"] = *hash;
    auto bytes = state.dump() + "\n";
    if (bytes.size() > maxStateBytes) return fail(invalidCode, "Theme state exceeds its size limit");
    return bytes;
}

Result<Theme> decodeState(const Result<std::string>& bytes) {
    if (!bytes) return fail(invalidCode, "Theme state could not be read", bytes.error().systemError);
    auto state = core::detail::BoundedJson::parse(*bytes, 17, maxJsonNodes + 4);
    if (!state || !state->is_object() || !state->contains("id") || !(*state)["id"].is_string() ||
        !state->contains("schemaVersion") || !(*state)["schemaVersion"].is_number_integer() ||
        (*state)["schemaVersion"] != 1 || !state->contains("sha256") || !(*state)["sha256"].is_string()) {
        return fail(invalidCode, "Theme state has an invalid schema");
    }
    const auto hash = (*state)["sha256"].get<std::string>();
    state->erase("sha256");
    const auto computed = digest(state->dump());
    if (!computed || hash != *computed) return fail(invalidCode, "Theme state checksum failed");
    const auto& id = (*state)["id"].get_ref<const std::string&>();
    const bool custom = id.starts_with("user:");
    const auto document = state->find("document");
    if (!validId(id) || state->size() != (custom ? 3u : 2u) ||
        (custom && (document == state->end() || !document->is_object() || document->contains("inherits")))) {
        return fail(invalidCode, "Theme state has an invalid theme record");
    }
    auto theme = resolveTheme({}, id, nullptr, custom ? &*document : nullptr);
    if (!theme.valid()) return fail(invalidCode, "Stored theme failed validation");
    return theme;
}

Result<void> preserveInvalidState(int directory, std::string_view name,
                                 std::variant<std::string_view, int> source) {
    using namespace std::chrono;
    const auto now = system_clock::now();
    const auto stamp = std::format("{:%Y%m%dT%H%M%SZ}-{}", floor<seconds>(now),
                                  duration_cast<nanoseconds>(now.time_since_epoch()).count());
    const auto archived = os::archiveInvalidAt(directory, name, stamp, source,
                                               {.maxCopyBytes = maxStateBytes, .keep = 5});
    if (!archived) return fail(invalidCode, "Could not preserve invalid theme state",
                              archived.error().systemError, ErrorOutcome::NotApplied);
    return {};
}

Result<std::string> readState(const Result<os::UniqueFd>& source) {
    if (!source) return std::unexpected(source.error());
    return os::readFileBounded(source->get(), maxStateBytes);
}

Result<Theme> customTheme(const Json& document, const std::filesystem::path& directory) {
    if (!document.is_object() || !document.contains("id") || !document["id"].is_string()) {
        return fail(importCode, "Custom theme has an invalid document");
    }
    const auto& id = document["id"].get_ref<const std::string&>();
    if (!id.starts_with("user:")) return fail(importCode, "Custom themes require a user ID");
    auto theme = resolveTheme(directory, id, nullptr, &document);
    if (!theme.valid()) return fail(importCode, "Custom theme failed schema or contrast validation");
    if (theme.document.dump(2).size() >= maxBytes) {
        return fail(importCode, "Resolved theme exceeds the export size limit");
    }
    return theme;
}

Result<void> checkInstallQuota(int directory, std::size_t maxThemes) {
    constexpr std::size_t scanLimit = 512;
    os::UniqueFd listing(::openat(directory, ".", O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC));
    if (!listing) return fail(importCode, "Could not list installed themes", errno, ErrorOutcome::NotApplied);
    const auto close = [](DIR* stream) { ::closedir(stream); };
    const std::unique_ptr<DIR, decltype(close)> stream(::fdopendir(listing.get()), close);
    if (!stream) return fail(importCode, "Could not list installed themes", errno, ErrorOutcome::NotApplied);
    listing.release();

    std::size_t themes = 0;
    std::size_t visited = 0;
    while (visited < scanLimit && themes < maxThemes) {
        errno = 0;
        const auto* entry = ::readdir(stream.get());
        if (!entry) {
            if (errno != 0) return fail(importCode, "Could not read installed themes", errno, ErrorOutcome::NotApplied);
            return {};
        }
        const std::string_view name = entry->d_name;
        if (name == "." || name == "..") continue;
        ++visited;
        if (!name.ends_with(".json")) continue;
        struct stat status {};
        if (::fstatat(directory, entry->d_name, &status, AT_SYMLINK_NOFOLLOW) != 0) {
            return fail(importCode, "Could not inspect installed theme", errno, ErrorOutcome::NotApplied);
        }
        if (S_ISREG(status.st_mode)) ++themes;
    }
    return fail(importCode, themes >= maxThemes ? "Installed theme quota reached" : "Installed theme scan limit reached",
                {}, ErrorOutcome::NotApplied);
}

} // namespace

bool Theme::valid() const {
    // Contrast issues are recoverable only when an effective candidate is available.
    return !tokens.is_null() && !tokens.empty();
}

bool Diff::changed(TokenGroup group) const noexcept {
    switch (group) {
    case TokenGroup::Colours: return colours;
    case TokenGroup::Typography: return typography;
    case TokenGroup::Spacing: return spacing;
    case TokenGroup::Radii: return radii;
    case TokenGroup::Motion: return motion;
    case TokenGroup::Opacity: return opacity;
    case TokenGroup::Effects: return effects;
    case TokenGroup::Count: break;
    }
    return false;
}

ThemeEngine::ThemeEngine(std::filesystem::path userDirectory, std::filesystem::path stateDirectory, StartupPolicy policy)
    : directory_(std::move(userDirectory)), stateDirectory_(std::move(stateDirectory)) {
    std::optional<Theme> selection;
    if (!stateDirectory_.empty()) {
        if (policy == StartupPolicy::ActiveThenBackup) {
            stateBase_ = os::readFileBounded(stateDirectory_ / activeFile, maxStateBytes);
            auto active = decodeState(stateBase_);
            if (active) {
                startup_.source = StartupSource::Active;
                stateIsValid_ = true;
                selection = std::move(*active);
            } else {
                startup_.activeError = active.error();
            }
        }
        if (!selection) {
            auto recovery = decodeState(os::readFileBounded(stateDirectory_ / recoveryFile, maxStateBytes));
            if (recovery) {
                startup_.source = StartupSource::LastKnownGood;
                selection = std::move(*recovery);
            } else {
                startup_.lastKnownGoodError = recovery.error();
            }
        }
        if (policy == StartupPolicy::ReadOnlyBackup) stateDirectory_.clear();
    }
    snapshot_ = std::make_shared<const ThemeSnapshot>(
        ThemeSnapshot{1, selection ? std::move(*selection) : resolve(defaultId)});
    committed_ = snapshot_;
}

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

Result<Theme> ThemeEngine::importTheme(const std::filesystem::path& path) const try {
    const auto document = readTheme(path);
    if (!document) return fail(importCode, "Theme import could not read bounded JSON");
    return customTheme(*document, directory_);
} catch (const std::exception&) {
    return fail(importCode, "Theme import could not validate the document");
}

Result<std::string> ThemeEngine::exportTheme(const Theme& theme) const try {
    // Re-resolve the document so callers cannot bypass validation by changing a returned Theme.
    const auto validated = theme.id.starts_with("builtin:") ? Result<Theme>(resolve(theme.id))
                                                          : customTheme(theme.document, {});
    if (!validated || !validated->valid()) return fail(invalidCode, "Cannot export an invalid theme");
    return validated->document.dump(2) + "\n";
} catch (const std::exception&) {
    return fail(invalidCode, "Cannot serialize the theme document");
}

Result<void> ThemeEngine::installTheme(const Theme& theme, int directory, const InstallLimits& limits) const try {
    const auto validated = customTheme(theme.document, {});
    if (!validated) return std::unexpected(validated.error());
    const auto result = os::writeNewAt(directory, validated->id.substr(5) + ".json",
        validated->document.dump(2) + "\n", limits.lockDeadline, [&] -> Result<void> {
            const auto quota = checkInstallQuota(directory, limits.maxThemes);
            if (limits.cancelled && limits.cancelled()) {
                return fail(ErrorCode::CORE_003, "Theme install expired", {}, ErrorOutcome::NotApplied);
            }
            return quota;
        }, limits.cancelled);
    if (!result && result.error().code != importCode && result.error().code != ErrorCode::CORE_003) {
        return fail(importCode, "Could not install theme under a new ID", result.error().systemError,
                    result.error().outcome);
    }
    return result;
} catch (const std::exception&) {
    return fail(importCode, "Cannot install the theme document");
}

Result<core::Subscription> ThemeEngine::subscribe(TokenGroup group,
        core::Observable<ThemeSnapshot>::Callback callback) const {
    const auto index = static_cast<std::size_t>(group);
    if (index >= groups_.size()) return fail(invalidCode, "Unknown theme token group");
    return groups_[index].observable().subscribe(std::move(callback));
}

Diff ThemeEngine::prepare(const Theme& next) const {
    auto diff = diffTokens(active(), next);
    diff.snapshot = active().document == next.document ? snapshot_ :
        std::make_shared<const ThemeSnapshot>(ThemeSnapshot{snapshot_->revision + 1, next});
    return diff;
}

void ThemeEngine::publish(const Diff& diff) {
    snapshot_ = diff.snapshot;
    publishing_ = true;
    for (std::size_t index = 0; index < groups_.size(); ++index) {
        if (diff.changed(static_cast<TokenGroup>(index))) {
            // Callbacks are isolated by Publisher. The committed snapshot is already visible.
            (void)groups_[index].publish(snapshot_);
        }
    }
    publishing_ = false;
}

Result<void> ThemeEngine::persist(const Theme& next, Diff& diff) {
    if (stateDirectory_.empty()) return {};
    auto bytes = encodeState(next);
    if (!bytes) return std::unexpected(bytes.error());
    const auto backup = encodeState(committed_->theme);
    if (!backup) return std::unexpected(backup.error());
    const auto directory = os::openStorageDirectory(stateDirectory_);
    if (!directory) return fail(invalidCode, "Could not open theme state", directory.error().systemError);
    const auto dir = directory->get();
    const auto lock = os::FileLock::acquireAt(dir, false);
    if (!lock) return fail(invalidCode, "Could not lock theme state", lock.error().systemError);

    const auto activeSource = os::openFileForReadAt(dir, activeFile);
    const auto current = readState(activeSource);
    const bool sameBase = current && stateBase_ && *current == *stateBase_;
    const bool bothMissing = !current && !stateBase_ && current.error().systemError == ENOENT &&
        stateBase_.error().systemError == ENOENT;
    // An explicit switch can repair a record that was already oversized at startup.
    // A competing valid write always fits the bound and still triggers a conflict.
    const bool bothOversized = activeSource && !current && !stateBase_ &&
        current.error().systemError == EFBIG && stateBase_.error().systemError == EFBIG;
    if (!sameBase && !bothMissing && !bothOversized) {
        return fail(invalidCode, "Theme state changed or is unreadable",
                    current ? std::nullopt : current.error().systemError, ErrorOutcome::NotApplied);
    }
    if (!stateIsValid_ && current) {
        if (auto archived = preserveInvalidState(dir, activeFile, std::string_view(*current)); !archived) return archived;
    } else if (bothOversized) {
        if (auto archived = preserveInvalidState(dir, activeFile, activeSource->get()); !archived) return archived;
    }
    const auto recoverySource = os::openFileForReadAt(dir, recoveryFile);
    const auto oldBackup = readState(recoverySource);
    if (oldBackup && !decodeState(oldBackup)) {
        if (auto archived = preserveInvalidState(dir, recoveryFile, std::string_view(*oldBackup)); !archived) return archived;
    } else if (recoverySource && !oldBackup && oldBackup.error().systemError == EFBIG) {
        if (auto archived = preserveInvalidState(dir, recoveryFile, recoverySource->get()); !archived) return archived;
    } else if (!oldBackup && oldBackup.error().systemError != ENOENT) {
        return fail(invalidCode, "Last-known-good theme state is unreadable",
                    oldBackup.error().systemError, ErrorOutcome::NotApplied);
    }
    if (auto saved = os::atomicWriteAt(dir, recoveryFile, *backup); !saved) {
        return fail(invalidCode, "Could not preserve the last-known-good theme",
                    saved.error().systemError, ErrorOutcome::NotApplied);
    }
    if (auto saved = os::atomicWriteAt(dir, activeFile, *bytes); !saved) {
        if (saved.error().outcome != ErrorOutcome::DurabilityUncertain ||
            os::readFileBoundedAt(dir, activeFile, maxStateBytes) != *bytes) {
            return fail(invalidCode, "Could not store active theme state", saved.error().systemError,
                        saved.error().outcome);
        }
        diff.persistenceWarning = Error{invalidCode, "Theme state durability is uncertain",
                                       saved.error().systemError, ErrorOutcome::DurabilityUncertain};
    }
    stateBase_ = std::move(*bytes);
    stateIsValid_ = true;
    return {};
}

Result<Diff> ThemeEngine::apply(const Theme& next) {
    if (publishing_) return fail(invalidCode, "Theme callbacks cannot change the active theme");
    if (!next.valid()) {
        const auto issue = std::ranges::find(next.issues, invalidCode, &Issue::code);
        const auto code = issue != next.issues.end() || next.issues.empty() ? invalidCode :
            next.issues.front().code;
        return fail(code, "Theme candidate failed validation");
    }
    auto diff = prepare(next);
    const bool changed = next.document != committed_->theme.document;
    if (changed || (!stateDirectory_.empty() && !stateIsValid_)) {
        if (auto saved = persist(next, diff); !saved) return std::unexpected(saved.error());
    }
    if (changed) previous_ = committed_;
    committed_ = diff.snapshot;
    previewing_ = false;
    publish(diff);
    return diff;
}

Result<Diff> ThemeEngine::switchTheme(std::string_view name) try {
    return apply(resolve(name));
} catch (const std::exception&) {
    return fail(invalidCode, "Could not switch theme");
}

Result<Diff> ThemeEngine::showPreview(const Theme& next) {
    if (publishing_ || !next.valid()) return fail(invalidCode, "Could not preview the theme candidate");
    auto diff = prepare(next);
    previewing_ = true;
    publish(diff);
    return diff;
}

Result<Diff> ThemeEngine::preview(std::string_view name) try {
    return showPreview(resolve(name));
} catch (const std::exception&) {
    return fail(invalidCode, "Could not preview theme");
}

Result<Diff> ThemeEngine::preview(const Theme& theme) try {
    const auto candidate = customTheme(theme.document, {});
    if (!candidate) return std::unexpected(candidate.error());
    return showPreview(*candidate);
} catch (const std::exception&) {
    return fail(invalidCode, "Could not preview theme");
}

Result<Diff> ThemeEngine::commitPreview() try {
    if (!previewing_) return fail(invalidCode, "No theme preview to commit");
    return apply(active());
} catch (const std::exception&) {
    return fail(invalidCode, "Could not commit theme preview");
}

Result<Diff> ThemeEngine::cancelPreview() try {
    if (publishing_ || !previewing_) return fail(invalidCode, "No cancellable theme preview");
    auto diff = prepare(committed_->theme);
    previewing_ = false;
    committed_ = diff.snapshot;
    publish(diff);
    return diff;
} catch (const std::exception&) {
    return fail(invalidCode, "Could not cancel theme preview");
}

Result<Diff> ThemeEngine::rollback() try {
    if (publishing_ || previewing_ || !previous_) return fail(invalidCode, "No theme rollback available");
    auto diff = prepare(previous_->theme);
    if (auto saved = persist(previous_->theme, diff); !saved) return std::unexpected(saved.error());
    committed_ = diff.snapshot;
    previous_.reset();
    publish(diff);
    return diff;
} catch (const std::exception&) {
    return fail(invalidCode, "Could not roll back theme");
}

} // namespace jgt::theme
