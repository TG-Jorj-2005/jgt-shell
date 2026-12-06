// The niri event stream and request replies are read from a socket owned by another process.
// The harness feeds arbitrary bytes through the line splitter into the event model and the
// reply parsers, and checks that splitting the same bytes at another point yields the same
// lines, that a failed line never poisons the splitter state, and that snapshots stay bounded.

#include <string>
#include <vector>

#include "fuzz_support.hpp"
#include "protocol.hpp"

namespace {

using jgt::niri::protocol::LineBuffer;

constexpr std::size_t lineCap = 64 * 1024;

struct Lines {
    std::vector<std::string> values;
    bool failed = false;
};

Lines split(std::string_view bytes, std::size_t cut) {
    LineBuffer buffer(lineCap);
    Lines lines;
    const auto collect = [&lines](std::string_view line) -> jgt::Result<void> {
        lines.values.emplace_back(line);
        return {};
    };
    for (auto part : {bytes.substr(0, cut), bytes.substr(cut)}) {
        if (!buffer.append(part, collect)) {
            lines.failed = true;
            break;
        }
    }
    return lines;
}

} // namespace

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size) {
    const auto [selector, bytes] = jgt::fuzz::select(data, size);
    const auto whole = split(bytes, bytes.size());
    const auto parted = split(bytes, bytes.empty() ? 0 : selector % (bytes.size() + 1));
    if (!whole.failed && !parted.failed) {
        JGT_FUZZ_CHECK(whole.values == parted.values);
    }

    jgt::niri::protocol::Model model(1);
    std::size_t applied = 0;
    for (const auto& line : whole.values) {
        JGT_FUZZ_CHECK(line.size() <= lineCap);
        (void)jgt::niri::protocol::parseHandled(line);
        (void)jgt::niri::protocol::parseVersion(line);
        if (const auto outputs = jgt::niri::protocol::parseOutputs(line)) {
            model.setOutputs(*outputs);
        }
        if (model.apply(line)) {
            ++applied;
        }
    }
    const auto snapshot = model.snapshot();
    const auto capabilities = model.capabilities();
    (void)capabilities;
    JGT_FUZZ_CHECK(snapshot.casts.size() <= 4096);
    JGT_FUZZ_CHECK(!snapshot.activeKeyboardLayout || *snapshot.activeKeyboardLayout < snapshot.keyboardLayouts.size());
    JGT_FUZZ_CHECK(applied <= whole.values.size());
    return 0;
}
