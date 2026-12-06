#include "pw_protocol.hpp"

#include <algorithm>
#include <limits>
#include <charconv>
#include <cmath>

#include <jgt/core/detail/bounded_json.hpp>

namespace jgt::audio::detail {
namespace {

using Json = nlohmann::json;
constexpr unsigned maxNodes = 512;
constexpr std::size_t maxName = 256;
constexpr std::size_t maxChannels = 64;

auto protocolError(std::string_view description) {
    return fail(ErrorCode::AUDIO_001, description);
}

const Json& member(const Json& value, std::string_view key) {
    static const Json missing;
    const auto found = value.find(key);
    return found == value.end() ? missing : *found;
}

std::string_view string(const Json& value) {
    const auto* text = value.get_ptr<const Json::string_t*>();
    return text ? std::string_view(*text) : std::string_view{};
}

std::optional<NodeId> id(const Json& value) {
    if (value.is_number_unsigned()) {
        const auto number = value.get<std::uint64_t>();
        if (number <= std::numeric_limits<NodeId>::max()) {
            return static_cast<NodeId>(number);
        }
    }
    return {};
}

std::optional<std::uint64_t> objectSerial(const Json& value) {
    std::uint64_t serial = 0;
    if (value.is_number_unsigned()) {
        serial = value.get<std::uint64_t>();
    } else {
        const auto text = string(value);
        if (text.empty()) {
            return {};
        }
        const auto end = text.data() + text.size();
        const auto result = std::from_chars(text.data(), end, serial);
        if (result.ec != std::errc{} || result.ptr != end) {
            return {};
        }
    }
    // pw-cat reserves zero. Reject the all-ones invalid serial as well.
    if (serial == 0 || serial == std::numeric_limits<std::uint64_t>::max()) {
        return {};
    }
    return serial;
}

std::optional<std::string> name(const Json& value) {
    const auto text = string(value);
    if (text.empty() || text.size() > maxName || text.find('\0') != text.npos) {
        return {};
    }
    return std::string(text);
}

std::string description(const Json& value) {
    auto text = string(value);
    if (text.size() > maxName) {
        auto end = maxName;
        while ((static_cast<unsigned char>(text[end]) & 0xC0) == 0x80) {
            --end;
        }
        text = text.substr(0, end);
    }
    return std::string(text);
}

unsigned channels(const Json& value) {
    if (auto count = id(value); count && *count <= maxChannels) {
        return *count;
    }
    const auto text = string(value);
    unsigned count = 0;
    if (!text.empty()) {
        const auto end = text.data() + text.size();
        const auto result = std::from_chars(text.data(), end, count);
        if (result.ec == std::errc{} && result.ptr == end && count <= maxChannels) {
            return count;
        }
    }
    return 0;
}

float clampVolume(double volume) {
    return volume <= 0.0 ? 0.0F : static_cast<float>(std::min(volume, 1.5));
}

void applyProps(AudioNode& node, const Json& values) {
    if (!values.is_array()) {
        return;
    }
    for (const auto& props : values) {
        if (const auto* mute = member(props, "mute").get_ptr<const bool*>()) {
            node.muted = *mute;
        }
        const auto& volumes = member(props, "channelVolumes");
        if (volumes.is_array() && !volumes.empty() && volumes.size() <= maxChannels &&
            std::ranges::all_of(volumes, [](const Json& value) { return value.is_number(); })) {
            double sum = 0.0;
            for (const auto& channel : volumes) {
                sum += channel.get<double>() / static_cast<double>(volumes.size());
            }
            // channelVolumes is linear gain; publish WirePlumber's perceptual (cubic) scale, which
            // is the scale wpctl set-volume accepts, so a UI slider round-trips its own value.
            node.volume = clampVolume(std::cbrt(std::max(sum, 0.0)));
            node.channels = static_cast<unsigned>(volumes.size());
        } else if (const auto& volume = member(props, "volume"); volume.is_number()) {
            node.volume = clampVolume(std::cbrt(std::max(volume.get<double>(), 0.0)));
        }
    }
}

std::optional<std::string> metadataName(const Json& value) {
    if (value.is_object()) {
        return name(member(value, "name"));
    }
    const auto text = string(value);
    if (text.empty() || text.size() > 4096) {
        return {};
    }
    if (const auto parsed = core::detail::BoundedJson::parse(text, 4, 64)) {
        return name(member(*parsed, "name"));
    }
    return {};
}

} // namespace

void JsonDocuments::reset() noexcept {
    buffer_.clear();
    depth_ = 0;
    quoted_ = false;
    escaped_ = false;
}

Result<void> JsonDocuments::push(std::string_view bytes, const Document& document) {
    try {
        for (const char c : bytes) {
            if (depth_ == 0 && (c == ' ' || c == '\t' || c == '\r' || c == '\n')) {
                continue;
            }
            if (buffer_.size() == limit_) {
                reset();
                return protocolError("PipeWire JSON document exceeds size limit");
            }
            if (depth_ == 0 && c != '[') {
                return protocolError("Expected a PipeWire JSON array");
            }
            buffer_.push_back(c);
            if (quoted_) {
                if (escaped_) {
                    escaped_ = false;
                } else if (c == '\\') {
                    escaped_ = true;
                } else if (c == '"') {
                    quoted_ = false;
                }
            } else if (c == '"') {
                quoted_ = true;
            } else if (c == '[' || c == '{') {
                if (depth_ == closing_.size()) {
                    reset();
                    return protocolError("PipeWire JSON document exceeds depth limit");
                }
                closing_[depth_++] = c == '[' ? ']' : '}';
            } else if (c == ']' || c == '}') {
                if (closing_[--depth_] != c) {
                    reset();
                    return protocolError("Mismatched PipeWire JSON delimiters");
                }
                if (depth_ == 0) {
                    auto result = document(buffer_);
                    buffer_.clear();
                    if (!result) {
                        return result;
                    }
                }
            }
        }
        return {};
    } catch (const std::bad_alloc&) {
        reset();
        return protocolError("Could not buffer PipeWire JSON");
    }
}

Result<void> PwState::apply(std::string_view document) {
    try {
        const auto objects = core::detail::BoundedJson::parse(document, 64, maxJsonNodes);
        if (!objects || !objects->is_array()) {
            return protocolError("Invalid PipeWire JSON document or JSON limits exceeded");
        }

        for (const auto& object : *objects) {
            const auto nodeId = id(member(object, "id"));
            if (!nodeId) {
                continue;
            }
            const auto& info = member(object, "info");
            if (object.contains("info") && info.is_null()) {
                nodes_.erase(*nodeId);
                if (metadata_ == nodeId) {
                    metadata_.reset();
                    defaultSink_.reset();
                    defaultSource_.reset();
                }
                continue;
            }
            const auto type = string(member(object, "type"));
            if (type == "PipeWire:Interface:Metadata") {
                const auto kind = string(member(member(object, "props"), "metadata.name"));
                const auto& entries = member(object, "metadata");
                if (kind == "default" && (metadata_ != nodeId || entries.is_array())) {
                    // A dump with registry properties carries the current key set.
                    metadata_ = nodeId;
                    defaultSink_.reset();
                    defaultSource_.reset();
                }
                if (metadata_ == nodeId && entries.is_array()) {
                    for (const auto& entry : entries) {
                        if (id(member(entry, "subject")) != 0) {
                            continue;
                        }
                        const auto key = string(member(entry, "key"));
                        if (key == "default.audio.sink") {
                            defaultSink_ = metadataName(member(entry, "value"));
                        } else if (key == "default.audio.source") {
                            defaultSource_ = metadataName(member(entry, "value"));
                        } else if (entry.contains("key") && member(entry, "key").is_null()) {
                            defaultSink_.reset();
                            defaultSource_.reset();
                        }
                    }
                }
                continue;
            }
            if (type != "PipeWire:Interface:Node" || !info.is_object()) {
                continue;
            }
            const auto& props = member(info, "props");
            const auto existing = nodes_.find(*nodeId);
            const auto mediaClass = string(member(props, "media.class"));
            if (props.contains("media.class") && mediaClass != "Audio/Sink" && mediaClass != "Audio/Source") {
                nodes_.erase(*nodeId);
                continue;
            }
            auto node = existing == nodes_.end() ? Node{} : existing->second;
            if (props.contains("object.serial")) {
                const auto serial = objectSerial(member(props, "object.serial"));
                if (node.serial != serial) {
                    // A reused registry ID must not inherit the previous object's properties.
                    node = {};
                    node.serial = serial;
                }
            }
            if (node.audio.name.empty() && mediaClass.empty()) {
                nodes_.erase(*nodeId);
                continue;
            }
            auto& audio = node.audio;
            audio.id = *nodeId;
            if (!mediaClass.empty()) {
                audio.kind = mediaClass == "Audio/Source" ? NodeKind::Source : NodeKind::Sink;
            }
            if (props.contains("node.name")) {
                auto newName = name(member(props, "node.name"));
                if (!newName) {
                    nodes_.erase(*nodeId);
                    continue;
                }
                audio.name = std::move(*newName);
            }
            if (audio.name.empty()) {
                nodes_.erase(*nodeId);
                continue;
            }
            if (props.contains("node.description")) {
                audio.description = description(member(props, "node.description"));
            }
            if (const auto count = channels(member(props, "audio.channels")); count != 0) {
                audio.channels = count;
            }
            applyProps(audio, member(member(info, "params"), "Props"));
            if (existing == nodes_.end() && nodes_.size() == maxNodes) {
                // Ignoring extra sinks could hide another node with the capture target's name.
                return protocolError("PipeWire audio node limit exceeded");
            }
            nodes_.insert_or_assign(*nodeId, std::move(node));
        }
        return {};
    } catch (const std::exception&) {
        return protocolError("Could not decode PipeWire state");
    }
}

const AudioNode* PwState::node(NodeId id) const noexcept {
    const auto found = nodes_.find(id);
    return found == nodes_.end() ? nullptr : &found->second.audio;
}

const PwState::Node* PwState::uniqueSink(std::string_view name) const noexcept {
    const Node* match = nullptr;
    for (const auto& [id, node] : nodes_) {
        if (node.audio.kind == NodeKind::Sink && node.audio.name == name) {
            if (match) {
                return nullptr;
            }
            match = &node;
        }
    }
    return match;
}

std::optional<std::uint64_t> PwState::captureSerial(NodeId id) const noexcept {
    const auto found = nodes_.find(id);
    if (found == nodes_.end() || !found->second.serial ||
        uniqueSink(found->second.audio.name) != &found->second) {
        return {};
    }
    return found->second.serial;
}

AudioState PwState::snapshot() const {
    AudioState out;
    out.availability = core::Availability::Available;
    out.stale = false;
    if (defaultSink_) {
        if (const auto* sink = uniqueSink(*defaultSink_)) {
            out.defaultSink = sink->audio.id;
        }
    }
    for (const auto& [id, record] : nodes_) {
        const auto& node = record.audio;
        if (node.kind == NodeKind::Source && defaultSource_ == node.name && !out.defaultSource) {
            out.defaultSource = id;
        }
        auto& list = node.kind == NodeKind::Sink ? out.sinks : out.sources;
        list.push_back(node);
    }
    return out;
}

Result<std::vector<std::string>> actionArgv(std::string_view wpctl, std::string_view command,
                                            NodeId id, std::string_view value) {
    try {
        std::vector<std::string> argv{std::string(wpctl), std::string(command), std::to_string(id)};
        if (!value.empty()) {
            argv.emplace_back(value);
        }
        return argv;
    } catch (const std::bad_alloc&) {
        return protocolError("Could not prepare wpctl action");
    }
}

Result<std::vector<std::string>> volumeArgv(std::string_view wpctl, NodeId id, float volume) {
    if (!std::isfinite(volume)) {
        return protocolError("Invalid PipeWire volume");
    }
    std::array<char, 8> buffer;
    const auto number = std::to_chars(buffer.data(), buffer.data() + buffer.size(),
                                      clampVolume(volume), std::chars_format::fixed, 2);
    return actionArgv(wpctl, "set-volume", id, std::string_view(buffer.data(), number.ptr));
}

} // namespace jgt::audio::detail
