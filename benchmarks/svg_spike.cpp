#include <jgt/engine/svg_rasterizer.hpp>
#include <jgt/os/unique_fd.hpp>

#include <nlohmann/json.hpp>

#include <algorithm>
#include <array>
#include <cerrno>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <future>
#include <iostream>
#include <numeric>
#include <sstream>
#include <stdexcept>
#include <thread>
#include <vector>

#include <fcntl.h>
#include <sys/wait.h>

namespace {

namespace fs = std::filesystem;
using namespace jgt;
using namespace jgt::engine;
using namespace std::chrono_literals;
using Json = nlohmann::json;
using Microseconds = std::chrono::duration<double, std::micro>;

constexpr std::array sizes{24, 48, 96};
constexpr std::array backendNames{"librsvg", "lunasvg"};

struct Memory {
    std::int64_t vmHwmKiB;
    std::int64_t pssKiB;
};

struct Metrics {
    Memory before;
    Memory after;
    double meanUs;
    double p95Us;
    double cancellationUs;
};

struct Run {
    std::vector<std::vector<std::byte>> pixels;
    Metrics metrics{};
};

std::vector<fs::path> fixtures(const fs::path& directory) {
    std::vector<fs::path> paths;
    for (const auto& entry : fs::directory_iterator(directory)) {
        if (entry.is_regular_file() && entry.path().extension() == ".svg") {
            paths.push_back(entry.path());
        }
    }
    if (paths.empty()) {
        throw std::runtime_error("No SVG fixtures found");
    }
    std::ranges::sort(paths);
    return paths;
}

std::string load(const fs::path& fixture) {
    const auto size = fs::file_size(fixture);
    if (size > SvgRasterizer::encodedLimit) {
        throw std::runtime_error("Fixture exceeds the SVG size limit");
    }
    std::ifstream file(fixture, std::ios::binary);
    std::string svg(static_cast<std::size_t>(size), '\0');
    if (!file.read(svg.data(), static_cast<std::streamsize>(svg.size()))) {
        throw std::runtime_error("Could not read " + fixture.filename().string());
    }
    return svg;
}

std::int64_t readKiB(const char* path, std::string_view field) {
    std::ifstream file(path);
    for (std::string line; std::getline(file, line);) {
        if (line.starts_with(field)) {
            std::istringstream value(line.substr(field.size()));
            std::int64_t kib;
            std::string unit;
            if (value >> kib >> unit && unit == "kB") {
                return kib;
            }
            break;
        }
    }
    throw std::runtime_error("Could not read " + std::string(field) + " from " + path);
}

Memory memory() {
    return {readKiB("/proc/self/status", "VmHWM:"), readKiB("/proc/self/smaps_rollup", "Pss:")};
}

double measureCancellation(const SvgRasterizer& rasterizer) {
    constexpr auto budget = 3s;
    std::string svg = R"(<svg width="512" height="512" viewBox="0 0 512 512">)";
    for (int i = 0; i < 18'000; ++i) {
        svg += R"(<path d="M4 40 C110 500 320 5 500 400 S180 490 40 400Z" fill="#3666a3"/>)";
    }
    svg += "</svg>";

    std::promise<void> starting;
    std::promise<std::pair<core::MonoTime, bool>> returned;
    auto ready = starting.get_future();
    auto result = returned.get_future();
    auto loop = os::EventLoop::create();
    if (!loop) {
        throw std::runtime_error("Could not create cancellation event loop");
    }
    auto workers = os::WorkerPool::create(**loop, os::WorkerProfile::Lite, os::MemoryLedger{24 * 1024 * 1024});
    if (!workers) {
        throw std::runtime_error("Could not create cancellation worker");
    }
    auto request = (*workers)->submit<int>({{1, 1}, 1}, core::MonoTime::max(),
        os::JobPriority::Interactive, 0, [&](os::CancellationToken token) -> Result<int> {
            starting.set_value();
            const auto start = core::monoNow();
            const auto image = rasterizer.rasterize(svg, {512, 512}, &token, budget);
            const auto time = core::monoNow();
            returned.set_value({time, token.stopRequested() && time - start < budget &&
                !image && image.error().code == ErrorCode::IMG_002 &&
                image.error().message == "SVG icon exceeded its time budget or was cancelled"});
            return 0;
        }, [](Result<int>) {});
    if (!request || ready.wait_for(5s) != std::future_status::ready) {
        throw std::runtime_error("Cancellation worker did not start");
    }
    std::this_thread::sleep_for(1ms);
    const auto cancelled = core::monoNow();
    request->cancel();
    if (result.wait_for(5s) != std::future_status::ready) {
        throw std::runtime_error("Cancelled rasterization did not return");
    }
    const auto [time, observed] = result.get();
    if (!observed || time < cancelled) {
        throw std::runtime_error("Synthetic SVG did not report cancellation before its deadline");
    }
    return Microseconds(time - cancelled).count();
}

void runChild(SvgBackend backend, const fs::path& directory) {
    const auto paths = fixtures(directory);
    std::vector<std::string> inputs;
    for (const auto& path : paths) {
        inputs.push_back(load(path));
    }
    std::vector<double> times;
    times.reserve(inputs.size() * sizes.size());
    const auto before = memory();
    auto rasterizer = SvgRasterizer::create(backend);
    if (!rasterizer) {
        throw std::runtime_error(std::string(rasterizer.error().message));
    }
    for (std::size_t i = 0; i < inputs.size(); ++i) {
        for (const int side : sizes) {
            const auto start = core::monoNow();
            const auto image = (*rasterizer)->rasterize(inputs[i], {side, side});
            times.push_back(Microseconds(core::monoNow() - start).count());
            if (!image) {
                throw std::runtime_error(paths[i].filename().string() + ": " + std::string(image.error().message));
            }
            if (std::fwrite(image->pixels.data(), 1, image->pixels.size(), stdout) != image->pixels.size()) {
                throw std::runtime_error("Could not stream rendered pixels to parent");
            }
        }
    }
    const auto after = memory();
    std::ranges::sort(times);
    const auto mean = std::accumulate(times.begin(), times.end(), 0.0) / static_cast<double>(times.size());
    const auto p95 = (95 * times.size() + 99) / 100 - 1;
    const Metrics metrics{before, after, mean, times[p95], measureCancellation(**rasterizer)};
    if (std::fwrite(&metrics, sizeof(metrics), 1, stdout) != 1 || std::fflush(stdout) != 0) {
        throw std::runtime_error("Could not stream benchmark metrics to parent");
    }
}

Run spawnRun(const char* backend, const fs::path& directory, std::size_t fixtureCount) {
    Run run;
    run.pixels.reserve(fixtureCount * sizes.size());
    for (std::size_t i = 0; i < fixtureCount; ++i) {
        for (const int side : sizes) {
            run.pixels.emplace_back(static_cast<std::size_t>(side * side * 4));
        }
    }

    int pipeFds[2];
    if (::pipe2(pipeFds, O_CLOEXEC) != 0) {
        throw std::runtime_error("Could not open child output pipe");
    }
    os::UniqueFd input(pipeFds[0]);
    os::UniqueFd output(pipeFds[1]);
    const auto closeFile = [](std::FILE* file) { std::fclose(file); };
    std::unique_ptr<std::FILE, decltype(closeFile)> pipe(::fdopen(input.get(), "rb"), closeFile);
    if (!pipe) {
        throw std::runtime_error("Could not open child output stream");
    }
    (void)input.release();

    const char* const fixtureDir = directory.c_str();
    const pid_t child = ::fork();
    if (child == 0) {
        if (::dup2(output.get(), STDOUT_FILENO) >= 0) {
            ::execl("/proc/self/exe", "jgt_svg_spike", "--backend", backend, fixtureDir,
                    static_cast<char*>(nullptr));
        }
        ::_exit(127);
    }
    if (child < 0) {
        throw std::runtime_error("Could not fork SVG benchmark child");
    }
    output.reset();

    const bool received = std::ranges::all_of(run.pixels, [&](auto& pixels) {
        return std::fread(pixels.data(), 1, pixels.size(), pipe.get()) == pixels.size();
    }) && std::fread(&run.metrics, sizeof(run.metrics), 1, pipe.get()) == 1;
    pipe.reset();
    int status = 0;
    pid_t waited;
    do {
        waited = ::waitpid(child, &status, 0);
    } while (waited < 0 && errno == EINTR);
    if (!received || waited != child || !WIFEXITED(status) || WEXITSTATUS(status) != 0) {
        throw std::runtime_error(std::string(backend) + " benchmark child failed");
    }
    return run;
}

Json fidelity(const Run& first, const Run& second, const std::vector<fs::path>& paths) {
    Json entries = Json::array();
    std::size_t sample = 0;
    for (const auto& path : paths) {
        for (const int side : sizes) {
            const auto& a = first.pixels[sample];
            const auto& b = second.pixels[sample++];
            std::uint64_t total = 0;
            for (std::size_t channel = 0; channel < a.size(); ++channel) {
                total += static_cast<std::uint64_t>(std::abs(std::to_integer<int>(a[channel]) -
                                                             std::to_integer<int>(b[channel])));
            }
            entries.push_back({{"icon", path.filename().string()}, {"size_px", side},
                {"mean_abs_channel_diff", static_cast<double>(total) / static_cast<double>(a.size())}});
        }
    }
    return entries;
}

} // namespace

int main(int argc, char** argv) try {
    if (argc == 4 && std::string_view(argv[1]) == "--backend") {
        const std::string_view backend = argv[2];
        if (backend == backendNames[0]) {
            runChild(SvgBackend::Rsvg, argv[3]);
            return 0;
        }
        if (backend == backendNames[1]) {
            runChild(SvgBackend::LunaSvg, argv[3]);
            return 0;
        }
    }
    if (argc > 2) {
        throw std::runtime_error("Usage: jgt_svg_spike [fixture-directory]");
    }
    const fs::path directory = argc == 2 ? argv[1] : "tests/fixtures/svg";
    const auto paths = fixtures(directory);
    const std::array runs{spawnRun(backendNames[0], directory, paths.size()),
                          spawnRun(backendNames[1], directory, paths.size())};
    const auto difference = fidelity(runs[0], runs[1], paths);
    for (std::size_t i = 0; i < runs.size(); ++i) {
        const auto& [before, after, mean, p95, cancel] = runs[i].metrics;
        std::cout << Json{{"backend", backendNames[i]}, {"samples", runs[i].pixels.size()},
            {"vmhwm_before_kib", before.vmHwmKiB}, {"peak_vmhwm_kib", after.vmHwmKiB},
            {"pss_before_kib", before.pssKiB}, {"pss_after_kib", after.pssKiB},
            {"pss_delta_kib", after.pssKiB - before.pssKiB},
            {"mean_us_per_icon", mean}, {"p95_us_per_icon", p95}, {"cancellation_latency_us", cancel},
            {"fidelity_mae_rgba8", difference}}.dump() << '\n';
    }
    return std::cout ? 0 : 1;
} catch (const std::exception& error) {
    std::cerr << "jgt_svg_spike: " << error.what() << '\n';
    return 1;
}
