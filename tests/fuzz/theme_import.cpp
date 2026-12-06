// Custom themes are untrusted JSON documents imported by Studio and jgtctl. The harness
// imports each input through the public ThemeEngine API and checks that:
// - import never throws and yields either a typed error or a valid user theme;
// - export is deterministic, and re-importing the exported text exports the same bytes
//   (the exported document is a fixed point of validation);
// - previewing an imported theme and cancelling restores the active theme.
// No user or state directory is configured, so nothing is written outside the private
// temporary file that carries the input.

#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <string>
#include <unistd.h>

#include <jgt/theme/theme.hpp>

#include "fuzz_support.hpp"

namespace {

class InputFile {
public:
    InputFile() {
        std::error_code error;
        auto pattern = (std::filesystem::temp_directory_path(error) / "jgt-fuzz-theme-XXXXXX").string();
        if (error || !::mkdtemp(pattern.data())) jgt::fuzz::unavailable("cannot create a private temporary directory");
        directory_ = pattern;
        path_ = directory_ / "input.json";
    }
    ~InputFile() {
        std::error_code ignored;
        std::filesystem::remove_all(directory_, ignored);
    }
    InputFile(const InputFile&) = delete;
    InputFile& operator=(const InputFile&) = delete;

    const std::filesystem::path& write(std::string_view bytes) const {
        std::FILE* file = std::fopen(path_.c_str(), "wb");
        if (!file) jgt::fuzz::unavailable("cannot write the theme input");
        const bool written = bytes.empty() || std::fwrite(bytes.data(), 1, bytes.size(), file) == bytes.size();
        if (std::fclose(file) != 0 || !written) jgt::fuzz::unavailable("cannot write the theme input");
        return path_;
    }

private:
    std::filesystem::path directory_;
    std::filesystem::path path_;
};

} // namespace

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size) {
    static const InputFile input;
    static jgt::theme::ThemeEngine engine;
    const auto text = jgt::fuzz::text(data, size);
    const auto active = engine.active().id;

    const auto imported = engine.importTheme(input.write(text));
    if (!imported) {
        return 0;
    }
    JGT_FUZZ_CHECK(imported->valid());
    JGT_FUZZ_CHECK(imported->id.starts_with("user:"));

    const auto exported = engine.exportTheme(*imported);
    JGT_FUZZ_CHECK(exported.has_value());
    const auto again = engine.exportTheme(*imported);
    JGT_FUZZ_CHECK(again.has_value() && *again == *exported);

    const auto reimported = engine.importTheme(input.write(*exported));
    JGT_FUZZ_CHECK(reimported.has_value() && reimported->id == imported->id);
    const auto reexported = engine.exportTheme(*reimported);
    JGT_FUZZ_CHECK(reexported.has_value() && *reexported == *exported);

    if (engine.preview(*imported)) {
        JGT_FUZZ_CHECK(engine.cancelPreview().has_value());
    }
    JGT_FUZZ_CHECK(engine.active().id == active);
    return 0;
}
