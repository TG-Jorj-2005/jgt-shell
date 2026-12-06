// pw-dump output is parsed as a stream of JSON documents that describe nodes and metadata
// published by any PipeWire client. The harness checks that chunk boundaries do not change the
// resulting state, that the node table respects its limits, and that the default sink and
// source always name a node of the right kind.

#include <algorithm>
#include <cmath>

#include "fuzz_support.hpp"
#include "pw_protocol.hpp"

namespace {

using namespace jgt::audio;

struct Run {
    AudioState state;
    bool failed = false;
};

Run run(std::string_view bytes, std::size_t cut) {
    detail::JsonDocuments documents(64 * 1024);
    detail::PwState nodes;
    Run result;
    const auto apply = [&nodes](std::string_view document) { return nodes.apply(document); };
    for (auto part : {bytes.substr(0, cut), bytes.substr(cut)}) {
        if (!documents.push(part, apply)) {
            result.failed = true;
            break;
        }
    }
    result.state = nodes.snapshot();
    return result;
}

bool contains(const std::vector<AudioNode>& list, NodeId id) {
    return std::ranges::any_of(list, [id](const AudioNode& node) { return node.id == id; });
}

void checkNodes(const std::vector<AudioNode>& list, NodeKind kind) {
    for (const auto& node : list) {
        JGT_FUZZ_CHECK(node.kind == kind);
        JGT_FUZZ_CHECK(!node.name.empty() && node.name.size() <= 256 && !node.name.contains('\0'));
        JGT_FUZZ_CHECK(std::isfinite(node.volume) && node.volume >= 0.0F && node.volume <= 1.5F);
        JGT_FUZZ_CHECK(node.channels <= 64);
    }
}

} // namespace

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size) {
    const auto [selector, bytes] = jgt::fuzz::select(data, size);
    const auto whole = run(bytes, bytes.size());
    const auto parted = run(bytes, bytes.empty() ? 0 : selector % (bytes.size() + 1));
    if (!whole.failed && !parted.failed) {
        JGT_FUZZ_CHECK(whole.state == parted.state);
    }
    for (const auto* result : {&whole, &parted}) {
        const auto& state = result->state;
        JGT_FUZZ_CHECK(state.sinks.size() + state.sources.size() <= 512);
        checkNodes(state.sinks, NodeKind::Sink);
        checkNodes(state.sources, NodeKind::Source);
        JGT_FUZZ_CHECK(!state.defaultSink || contains(state.sinks, *state.defaultSink));
        JGT_FUZZ_CHECK(!state.defaultSource || contains(state.sources, *state.defaultSource));
    }
    return 0;
}
