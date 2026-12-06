// Corpus replay driver used when the harnesses are built without libFuzzer. It feeds every
// regular file named on the command line, or found directly inside a named directory, to
// LLVMFuzzerTestOneInput in a stable order, so CTest checks the committed seeds and every
// recorded crash input under the regular, ASan+UBSan and TSan presets.

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <system_error>
#include <vector>

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size);

namespace {

constexpr std::uintmax_t maxInputBytes = 1024 * 1024;

bool replay(const std::filesystem::path& path) {
    std::error_code error;
    const auto size = std::filesystem::file_size(path, error);
    if (error || size > maxInputBytes) {
        std::fprintf(stderr, "cannot replay %s: unreadable or larger than 1 MiB\n", path.c_str());
        return false;
    }
    std::ifstream input(path, std::ios::binary);
    std::vector<std::uint8_t> bytes((std::istreambuf_iterator<char>(input)), std::istreambuf_iterator<char>());
    if (!input.good() && !input.eof()) {
        std::fprintf(stderr, "cannot read %s\n", path.c_str());
        return false;
    }
    // A null pointer with size zero matches libFuzzer's empty input.
    LLVMFuzzerTestOneInput(bytes.empty() ? nullptr : bytes.data(), bytes.size());
    return true;
}

} // namespace

int main(int argc, char** argv) {
    std::vector<std::filesystem::path> inputs;
    for (int i = 1; i < argc; ++i) {
        const std::filesystem::path path(argv[i]);
        std::error_code error;
        if (std::filesystem::is_directory(path, error)) {
            for (const auto& entry : std::filesystem::directory_iterator(path, error)) {
                if (entry.is_regular_file(error)) {
                    inputs.push_back(entry.path());
                }
            }
        } else if (std::filesystem::is_regular_file(path, error)) {
            inputs.push_back(path);
        }
        if (error) {
            std::fprintf(stderr, "cannot list %s\n", path.c_str());
            return 1;
        }
    }
    if (inputs.empty()) {
        std::fprintf(stderr, "no corpus inputs found\n");
        return 1;
    }
    std::sort(inputs.begin(), inputs.end());
    // The empty input always runs once, as libFuzzer does first.
    LLVMFuzzerTestOneInput(nullptr, 0);
    std::size_t replayed = 0;
    for (const auto& path : inputs) {
        if (!replay(path)) {
            return 1;
        }
        ++replayed;
    }
    std::printf("replayed %zu inputs\n", replayed);
    return 0;
}
