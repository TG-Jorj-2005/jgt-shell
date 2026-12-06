#pragma once

#include <array>
#include <map>

#include <jgt/audio/backend.hpp>

namespace jgt::audio::detail {

class JsonDocuments {
public:
    static constexpr std::size_t maxDocumentSize = 16 * 1024 * 1024;
    using Document = std::move_only_function<Result<void>(std::string_view) const>;
    explicit JsonDocuments(std::size_t limit = maxDocumentSize) : limit_(limit) {}
    Result<void> push(std::string_view bytes, const Document& document);
    bool pending() const noexcept { return depth_ != 0; }
    void reset() noexcept;

private:
    std::size_t limit_;
    std::string buffer_;
    std::array<char, 64> closing_{};
    std::size_t depth_ = 0;
    bool quoted_ = false;
    bool escaped_ = false;
};

class PwState {
public:
    // A desktop pw-dump holds about 90 values per object and up to ~900 for one
    // device; 262,144 leaves room for multichannel interfaces and many streams.
    static constexpr std::size_t maxJsonNodes = 262144;

    Result<void> apply(std::string_view document);
    AudioState snapshot() const;
    const AudioNode* node(NodeId id) const noexcept;
    std::optional<std::uint64_t> captureSerial(NodeId id) const noexcept;

private:
    struct Node {
        AudioNode audio;
        std::optional<std::uint64_t> serial;
    };

    const Node* uniqueSink(std::string_view name) const noexcept;

    std::map<NodeId, Node> nodes_;
    std::optional<NodeId> metadata_;
    std::optional<std::string> defaultSink_;
    std::optional<std::string> defaultSource_;
};

Result<std::vector<std::string>> actionArgv(std::string_view wpctl, std::string_view command,
                                            NodeId id, std::string_view value = {});
Result<std::vector<std::string>> volumeArgv(std::string_view wpctl, NodeId id, float volume);

} // namespace jgt::audio::detail
