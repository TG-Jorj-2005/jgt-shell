#include <jgt/engine/widgets.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <array>
#include <cstdio>
#include <cstring>
#include <deque>
#include <fstream>
#include <future>
#include <map>
#include <mutex>
#include <condition_variable>

#include <jpeglib.h>
#include <png.h>
#include <webp/encode.h>

#include "../os/test_directory.hpp"

using namespace std::chrono_literals;
using namespace jgt;
using namespace jgt::engine;

namespace {

using Bytes = std::vector<std::byte>;

Bytes pngFixture() {
    png_image png{};
    png.version = PNG_IMAGE_VERSION;
    png.width = 3;
    png.height = 2;
    png.format = PNG_FORMAT_RGBA;
    std::array<unsigned char, 24> samples{
        200, 80, 10, 128,  65, 50, 25, 255,  190, 90, 60, 255,
        15, 25, 35, 255,  50, 20, 85, 255,  255, 80, 10, 0,
    };
    png_alloc_size_t size = 0;
    REQUIRE(png_image_write_to_memory(&png, nullptr, &size, 0, samples.data(), 0, nullptr));
    Bytes bytes(size);
    REQUIRE(png_image_write_to_memory(&png, bytes.data(), &size, 0, samples.data(), 0, nullptr));
    bytes.resize(size);
    png_image_free(&png);
    return bytes;
}

Bytes jpegFixture(bool progressive = false) {
    jpeg_compress_struct jpeg{};
    jpeg_error_mgr errors{};
    jpeg.err = jpeg_std_error(&errors);
    jpeg_create_compress(&jpeg);
    unsigned char* output = nullptr;
    unsigned long size = 0;
    jpeg_mem_dest(&jpeg, &output, &size);
    jpeg.image_width = 32;
    jpeg.image_height = 16;
    jpeg.input_components = 3;
    jpeg.in_color_space = JCS_RGB;
    jpeg_set_defaults(&jpeg);
    if (progressive) {
        jpeg_simple_progression(&jpeg);
    }
    jpeg_start_compress(&jpeg, TRUE);
    std::array<JSAMPLE, 96> row{};
    for (std::size_t x = 0; x < row.size(); x += 3) {
        row[x] = 220;
        row[x + 1] = 80;
        row[x + 2] = 24;
    }
    JSAMPROW rows[] = {row.data()};
    while (jpeg.next_scanline < jpeg.image_height) {
        REQUIRE(jpeg_write_scanlines(&jpeg, rows, 1) == 1);
    }
    jpeg_finish_compress(&jpeg);
    const auto* begin = reinterpret_cast<const std::byte*>(output);
    Bytes bytes(begin, begin + size);
    jpeg_destroy_compress(&jpeg);
    std::free(output);
    return bytes;
}

Bytes webpFixture() {
    std::array<std::uint8_t, 4 * 4 * 4> rgba{};
    for (std::size_t pixel = 0; pixel < rgba.size(); pixel += 4) {
        rgba[pixel] = 200;
        rgba[pixel + 1] = 80;
        rgba[pixel + 2] = 10;
        rgba[pixel + 3] = 128;
    }
    std::uint8_t* output = nullptr;
    const auto size = WebPEncodeLosslessRGBA(rgba.data(), 4, 4, 16, &output);
    REQUIRE(size > 0);
    const auto* start = reinterpret_cast<const std::byte*>(output);
    Bytes bytes(start, start + size);
    WebPFree(output);
    return bytes;
}

void write(const std::filesystem::path& path, const Bytes& bytes) {
    std::ofstream file(path, std::ios::binary);
    file.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
    REQUIRE(file.good());
}

int channel(const DecodedImage& image, std::size_t x, std::size_t y, std::size_t component) {
    return std::to_integer<int>(image.pixels.at((y * static_cast<std::size_t>(image.size.width) + x) * 4 + component));
}

struct Backend final : RenderBackend {
    std::map<std::uint64_t, PhysicalSize> live;
    std::size_t created = 0;
    std::size_t destroyed = 0;
    std::size_t uploaded = 0;
    Bytes lastUpload;

    Result<TextureId> createTexture(TextureFormat format, PhysicalSize size) override {
        REQUIRE(format == TextureFormat::RGBA8);
        ++created;
        live.emplace(created, size);
        return TextureId{created};
    }

    Result<void> updateTexture(TextureId id, PhysicalRect rect, std::span<const std::byte> bytes,
                               std::size_t stride) override {
        REQUIRE(live.contains(id.value));
        CHECK(rect.width > 0);
        CHECK(rect.height > 0);
        CHECK(rect.x + rect.width <= live.at(id.value).width);
        CHECK(rect.y + rect.height <= live.at(id.value).height);
        CHECK(stride == static_cast<std::size_t>(rect.width) * 4);
        CHECK(bytes.size() == stride * static_cast<std::size_t>(rect.height));
        uploaded += bytes.size();
        lastUpload.assign(bytes.begin(), bytes.end());
        return {};
    }

    Result<void> destroyTexture(TextureId id) override {
        CHECK(live.erase(id.value) == 1);
        ++destroyed;
        return {};
    }

    Result<FramePlan> beginFrame(TargetId, const FrameInput&) override { FAIL("Unexpected frame"); }
    Result<void> draw(const FramePlan&, std::span<const DrawCommand>) override { FAIL("Unexpected draw"); }
    Result<PresentReceipt> present(FramePlan&&, std::optional<std::span<const LogicalRect>>) override {
        FAIL("Unexpected present");
    }
    void abandon(FramePlan&&) noexcept override {}
    Result<void> rebuild() override { live.clear(); return {}; }
    RenderStats stats() const noexcept override { return {}; }
};

struct CacheTest {
    os::MemoryLedger ledger{24 * 1024 * 1024};
    Backend backend;
    std::unique_ptr<os::EventLoop> loop;
    std::unique_ptr<os::WorkerPool> workers;
    std::unique_ptr<TextureCache> cache;
    std::deque<os::RequestHandle> requests; // GCC 16 -O3 warns on vector relocation of handles.
    std::size_t cap = 4096;
    bool scheduled = false;
    bool done = false;
    std::function<void()> idle;

    explicit CacheTest(std::size_t budget, std::unique_ptr<SvgRasterizer> svg = {}) {
        auto createdLoop = os::EventLoop::create();
        REQUIRE(createdLoop);
        loop = std::move(*createdLoop);
        auto createdWorkers = os::WorkerPool::create(*loop, os::WorkerProfile::Lite, ledger);
        REQUIRE(createdWorkers);
        workers = std::move(*createdWorkers);
        cache = std::make_unique<TextureCache>(backend, *workers, ledger, budget, [this] { tick(); },
                                               std::move(svg));
    }

    void request(const ImageRequest& image, os::Completion<TextureId> completion) {
        auto result = cache->request(image, std::move(completion));
        REQUIRE(result);
        requests.push_back(std::move(*result));
    }

    void tick() {
        // A cache completion can stop the loop before the cache asks for a wake.
        if (!done && !scheduled) {
            scheduled = true;
            REQUIRE(loop->post([this] {
                scheduled = false;
                const auto before = backend.uploaded;
                const auto attempted = cache->uploadFrame(cap);
                CHECK(backend.uploaded - before == attempted);
                CHECK(attempted <= cap);
                if (done) {
                    return;
                }
                if (cache->hasPendingUploads()) {
                    CHECK(ledger.used() > 0);
                    tick();
                } else if (idle) {
                    idle();
                }
            }));
        }
    }

    void stop() {
        done = true;
        loop->stop();
    }

    void run() {
        auto watchdog = loop->after(5s, [this] { loop->stop(); });
        REQUIRE(watchdog);
        REQUIRE(loop->run());
        REQUIRE(done);
    }
};

} // namespace

TEST_CASE("ImageDecoder decodes PNG JPEG and WebP to scaled premultiplied RGBA", "[unit][engine][images]") {
    const auto format = GENERATE(0, 1, 2, 3);
    const auto input = format == 0 ? pngFixture() : format == 1 ? webpFixture() : jpegFixture(format == 3);
    const auto image = ImageDecoder::decode(input, {2, 1});
    REQUIRE(image);
    CHECK(image->size == PhysicalSize{2, 1});
    REQUIRE(image->pixels.size() == 8);
    if (format < 2) {
        CHECK(std::abs(channel(*image, 0, 0, 0) - 100) <= 1);
        CHECK(std::abs(channel(*image, 0, 0, 1) - 40) <= 1);
        CHECK(std::abs(channel(*image, 0, 0, 2) - 5) <= 1);
        CHECK(channel(*image, 0, 0, 3) == 128);
    } else {
        CHECK(std::abs(channel(*image, 0, 0, 0) - 220) <= 2);
        CHECK(std::abs(channel(*image, 0, 0, 1) - 80) <= 2);
        CHECK(channel(*image, 0, 0, 3) == 255);
    }
}

TEST_CASE("ImageDecoder rejects corrupt and truncated input and oversized source or target", "[unit][engine][images]") {
    for (auto input : {pngFixture(), jpegFixture(), webpFixture()}) {
        input.resize(input.size() - 3);
        auto truncated = ImageDecoder::decode(input, {2, 1});
        REQUIRE_FALSE(truncated);
        CHECK(truncated.error().code == ErrorCode::IMG_001);
        input[0] = std::byte{0};
        auto corrupt = ImageDecoder::decode(input, {2, 1});
        REQUIRE_FALSE(corrupt);
        CHECK(corrupt.error().code == ErrorCode::IMG_001);
    }

    auto png = pngFixture();
    png[18] = std::byte{0x20};
    auto oversized = ImageDecoder::decode(png, {1, 1});
    REQUIRE_FALSE(oversized);
    CHECK(oversized.error().code == ErrorCode::IMG_002);
    auto jpeg = jpegFixture();
    bool patched = false;
    for (std::size_t i = 0; i + 8 < jpeg.size(); ++i) {
        if (jpeg[i] == std::byte{0xff} && jpeg[i + 1] == std::byte{0xc0}) {
            jpeg[i + 7] = std::byte{0x21};
            patched = true;
            break;
        }
    }
    REQUIRE(patched);
    auto oversizedJpeg = ImageDecoder::decode(jpeg, {1, 1});
    REQUIRE_FALSE(oversizedJpeg);
    CHECK(oversizedJpeg.error().code == ErrorCode::IMG_002);
    auto target = ImageDecoder::decode(pngFixture(), {8192, 8192});
    REQUIRE_FALSE(target);
    CHECK(target.error().code == ErrorCode::IMG_002);
}

TEST_CASE("ImageDecoder observes cancellation from the worker", "[unit][engine][images]") {
    CacheTest test(64);
    std::promise<void> running, proceed;
    std::promise<Result<DecodedImage>> decoded;
    auto ready = running.get_future();
    auto go = proceed.get_future();
    auto result = decoded.get_future();
    const auto png = pngFixture();
    auto request = test.workers->submit<int>({{1, 1}, 1}, core::MonoTime::max(),
        os::JobPriority::Interactive, 0, [&](os::CancellationToken token) -> Result<int> {
            running.set_value();
            if (go.wait_for(2s) == std::future_status::ready) {
                decoded.set_value(ImageDecoder::decode(png, {4096, 4096}, &token));
            }
            return 0;
        }, [](Result<int>) {});
    REQUIRE(request);
    REQUIRE(ready.wait_for(2s) == std::future_status::ready);
    request->cancel();
    proceed.set_value();
    REQUIRE(result.wait_for(2s) == std::future_status::ready);
    auto image = result.get();
    REQUIRE_FALSE(image);
    CHECK(image.error().message == "Image decode cancelled");
}

TEST_CASE("TextureCache deduplicates loads, revalidates file identity and caps each upload", "[unit][engine][images]") {
    const test::TempDirectory temp;
    const auto path = temp.path / "asset.png";
    write(path, pngFixture());
    CacheTest test(128);
    test.cap = 5; // Exercise partial rows and a non-pixel-aligned cap.
    const ImageRequest image{path, {3, 2}, Scale{1}, os::JobPriority::Background};
    TextureId first;
    test.request(image, [&](Result<TextureId> id) {
        REQUIRE(id);
        first = *id;
        CHECK(test.backend.uploaded == 24);
    });
    test.request(image, [&](Result<TextureId> id) {
        REQUIRE(id);
        CHECK(*id == first);
        CHECK(test.backend.created == 1);
        test.request(image, [&](Result<TextureId> resident) {
            REQUIRE(resident);
            CHECK(*resident == first);
            CHECK(test.backend.created == 1);
            const auto replacement = temp.path / "replacement";
            write(replacement, pngFixture());
            std::filesystem::rename(replacement, path);
            test.request(image, [&](Result<TextureId> changed) {
                REQUIRE(changed);
                CHECK(*changed != first);
                CHECK(test.backend.created == 2);
                CHECK(test.backend.uploaded == 48);
                CHECK(test.ledger.used() == 0);
                test.stop();
            });
        });
    });
    test.run();
}

TEST_CASE("TextureCache evicts least-recently-used textures and respects frame pins", "[unit][engine][images]") {
    const test::TempDirectory temp;
    const auto make = [&](std::string_view name) {
        auto path = temp.path / name;
        write(path, pngFixture());
        return ImageRequest{path, {2, 2}};
    };
    const auto a = make("a.png");
    const auto b = make("b.png");
    const auto c = make("c.png");
    CacheTest test(32);
    TextureId first, second;
    test.request(a, [&](Result<TextureId> id) {
        REQUIRE(id);
        first = *id;
        test.request(b, [&](Result<TextureId> idB) {
            REQUIRE(idB);
            second = *idB;
            REQUIRE(test.cache->pinForFrame(first));
            test.request(c, [&](Result<TextureId> idC) {
                REQUIRE(idC);
                CHECK(test.backend.live.contains(first.value));
                CHECK_FALSE(test.backend.live.contains(second.value));
                CHECK(test.cache->bytes() == 32);
                test.cache->setBudget(0);
                CHECK(test.cache->bytes() == 16);
                test.cache->endFrame();
                CHECK(test.cache->bytes() == 0);
                CHECK(test.backend.live.empty());
                test.stop();
            });
        });
    });
    test.run();
}

TEST_CASE("TextureCache drops a stale generation after a partial upload", "[unit][engine][images]") {
    const test::TempDirectory temp;
    const auto path = temp.path / "icon.png";
    write(path, pngFixture());
    CacheTest test(64);
    bool staleDelivered = false;
    const ImageRequest image{path, {3, 2}};
    test.request(image, [&](Result<TextureId>) { staleDelivered = true; });
    auto verify = test.loop->after(1ms, [&] {
        // Wait for the worker result through the cache's upload wake below.
        CHECK_FALSE(staleDelivered);
    });
    REQUIRE(verify);

    // Poll on the loop thread so invalidation happens after decode and before publication.
    test.cache.reset();
    std::function<void()> wake = [&] {
        REQUIRE(test.cache->uploadFrame(4) == 4);
        CHECK(test.cache->hasPendingUploads());
        CHECK(test.ledger.used() > 0);
        REQUIRE(test.backend.rebuild());
        const auto generation = test.cache->generation();
        test.cache->invalidate();
        CHECK(test.cache->generation() != generation);
        CHECK_FALSE(test.cache->hasPendingUploads());
        CHECK(test.cache->bytes() == 0);
        test.stop();
    };
    test.cache = std::make_unique<TextureCache>(test.backend, *test.workers, test.ledger, 64, wake);
    test.request(image, [&](Result<TextureId>) { staleDelivered = true; });
    test.run();
    CHECK_FALSE(staleDelivered);
    CHECK(test.ledger.used() == 0);
}

// Holds the first render until released, as a slow librsvg call that ignores cancellation does.
class BlockingSvg final : public SvgRasterizer {
public:
    struct State {
        std::mutex mutex;
        std::condition_variable changed;
        bool open = false;
        int active = 0;
        int peak = 0;
        int renders = 0;
    };

    explicit BlockingSvg(std::shared_ptr<State> state) : state_(std::move(state)) {}

protected:
    Result<void> render(std::string_view, DecodedImage&) const override {
        std::unique_lock lock(state_->mutex);
        state_->peak = std::max(state_->peak, ++state_->active);
        ++state_->renders;
        state_->changed.notify_all();
        state_->changed.wait_for(lock, 10s, [&] { return state_->open; });
        --state_->active;
        return {};
    }

private:
    std::shared_ptr<State> state_;
};

TEST_CASE("TextureCache keeps one SVG rasterization in flight while raster images load", "[unit][engine][images]") {
    if (!SvgRasterizer::createDefault()) {
        SKIP("Both SVG rasterizers are disabled");
    }
    constexpr std::string_view svg =
        R"SVG(<svg xmlns="http://www.w3.org/2000/svg" width="4" height="4"><rect width="4" height="4"/></svg>)SVG";
    const test::TempDirectory temp;
    for (const auto* name : {"first.svg", "second.svg"}) {
        std::ofstream(temp.path / name) << svg;
    }
    write(temp.path / "raster.png", pngFixture());
    auto state = std::make_shared<BlockingSvg::State>();
    CacheTest test(4096, std::make_unique<BlockingSvg>(state));
    const auto release = [&] {
        const std::scoped_lock lock(state->mutex);
        state->open = true;
        state->changed.notify_all();
    };
    // Release the stuck render before the fixture's pool waits for its workers.
    struct Opener {
        std::function<void()> open;
        ~Opener() { open(); }
    } opener{release};
    std::optional<Result<TextureId>> second;
    test.request({temp.path / "first.svg", {4, 4}, Scale{1}}, [](Result<TextureId>) {});
    {
        std::unique_lock lock(state->mutex);
        REQUIRE(state->changed.wait_for(lock, 5s, [&] { return state->active == 1; }));
    }
    test.request({temp.path / "second.svg", {4, 4}, Scale{1}}, [&](Result<TextureId> id) {
        second.emplace(std::move(id));
        test.stop();
    });
    test.request({temp.path / "raster.png", {3, 2}, Scale{1}}, [&](Result<TextureId> id) {
        // The PNG finished on the other worker while the first SVG still held the lane.
        CHECK(id);
        const std::scoped_lock lock(state->mutex);
        CHECK(state->active == 1);
        CHECK(state->renders == 1);
        CHECK_FALSE(second);
        state->open = true;
        state->changed.notify_all();
    });
    test.run();
    REQUIRE(second);
    CHECK(*second);
    const std::scoped_lock lock(state->mutex);
    CHECK(state->peak == 1);
    CHECK(state->renders == 2);
}

TEST_CASE("Icon paints a cached asset and a missing asset leaves an empty fallback", "[unit][engine][images]") {
    const test::TempDirectory temp;
    auto path = temp.path / "icon.png";
    write(path, pngFixture());
    CacheTest test(64);
    auto icon = std::make_unique<Icon>(LogicalSize{3, 2}, path);
    auto* widget = icon.get();
    SceneRoot scene(std::move(icon));
    scene.layout({3, 2});
    DrawList list;
    REQUIRE(scene.emit(list, nullptr, test.cache.get()));
    CHECK(list.empty());
    test.idle = [&] {
        REQUIRE(scene.needsFrame());
        REQUIRE(scene.emit(list, nullptr, test.cache.get()));
        REQUIRE(list.size() == 1);
        CHECK(std::get<Image>(list.front()).texture.value != 0);
        test.cache->endFrame();
        widget->setSource(temp.path / "missing.png");
        list.clear();
        REQUIRE(scene.emit(list, nullptr, test.cache.get()));
        CHECK(list.empty());
        // The failure completion also wakes the cache owner.
        test.idle = [&] {
            REQUIRE(scene.emit(list, nullptr, test.cache.get()));
            CHECK(list.empty());
            test.stop();
        };
    };
    test.run();
}

TEST_CASE("SVG rasterizers agree on interior, transparent and premultiplied pixels", "[unit][engine][images]") {
    constexpr std::string_view icon = R"SVG(<svg xmlns="http://www.w3.org/2000/svg" width="32" height="32"
        viewBox="0 0 32 32"><defs><linearGradient id="red">
        <stop offset="0" stop-color="#f00" stop-opacity=".5"/><stop offset="1" stop-color="#f00" stop-opacity=".5"/>
        </linearGradient></defs><rect x="4" y="4" width="24" height="24" fill="url(#red)"/></svg>)SVG";
    std::optional<DecodedImage> baseline;
    for (auto backend : {SvgBackend::Rsvg, SvgBackend::LunaSvg}) {
        auto rasterizer = SvgRasterizer::create(backend);
        if (!rasterizer) {
            continue;
        }
        CAPTURE(static_cast<int>(backend));
        auto image = (*rasterizer)->rasterize(icon, {16, 16});
        REQUIRE(image);
        REQUIRE(image->size == PhysicalSize{16, 16});
        REQUIRE(image->pixels.size() == 16 * 16 * 4);
        const std::array inside{128, 0, 0, 128};
        for (std::size_t c = 0; c < inside.size(); ++c) {
            CHECK(channel(*image, 0, 0, c) == 0);
            CHECK(std::abs(channel(*image, 8, 8, c) - inside[c]) <= 1);
        }
        if (baseline) {
            for (std::size_t c = 0; c < 4; ++c) {
                CHECK(std::abs(channel(*image, 8, 8, c) - channel(*baseline, 8, 8, c)) <= 1);
            }
        }
        baseline = std::move(*image);
    }
    if (!baseline) {
        SKIP("Both SVG rasterizers are disabled");
    }
}

TEST_CASE("SVG rasterizers reject external resources, expired budgets and complex documents", "[unit][engine][images]") {
    const auto backend = GENERATE(SvgBackend::Rsvg, SvgBackend::LunaSvg);
    auto rasterizer = SvgRasterizer::create(backend);
    if (!rasterizer) {
        SKIP("SVG rasterizer is disabled");
    }
    const auto render = [&](std::string_view svg) {
        return (*rasterizer)->rasterize(svg, {16, 16}, nullptr, 3s);
    };
    CAPTURE(static_cast<int>(backend));
    const auto rejects = [&](std::string_view svg, ErrorCode code) {
        auto image = render(svg);
        REQUIRE_FALSE(image);
        CHECK(image.error().code == code);
    };
    for (const std::string_view svg : {
             R"SVG(<svg width="16" height="16"><image href="file:///img.png"/></svg>)SVG",
             R"SVG(<svg xmlns:xlink="http://www.w3.org/1999/xlink" width="16" height="16">
                 <defs><linearGradient xlink:href="https://invalid.test/a.svg"/></defs></svg>)SVG",
             R"SVG(<svg width="16" height="16"><rect width="8" height="8" fill="url(//invalid.test/a.svg#id)"/></svg>)SVG",
             R"SVG(<svg width="16" height="16"><rect width="8" height="8" fill="url(other.svg#id)"/></svg>)SVG",
             R"SVG(<!DOCTYPE svg SYSTEM "file:///test"><svg width="16" height="16"/>)SVG",
         }) {
        rejects(svg, ErrorCode::IMG_001);
    }
    CHECK_FALSE((*rasterizer)->rasterize("<svg/>", {16, 16}, nullptr, 0ms));

    constexpr std::string_view root = R"SVG(<svg width="16" height="16">)SVG";
    constexpr std::string_view end = "</svg>";
    std::string oversized = std::string(root) + "<!--";
    oversized.resize(2 * 1024 * 1024 - end.size() - 3, ' ');
    oversized += "-->";
    oversized += end;
    REQUIRE(render(oversized));
    oversized += ' ';
    rejects(oversized, ErrorCode::IMG_002);

    std::string deep(root);
    for (int i = 0; i < 63; ++i) {
        deep += "<g>";
    }
    const auto inner = deep.size();
    for (int i = 0; i < 63; ++i) {
        deep += "</g>";
    }
    deep += end;
    REQUIRE(render(deep));
    deep.insert(inner, "<g/>");
    rejects(deep, ErrorCode::IMG_002);

    std::string many(root);
    for (int i = 0; i < 19'999; ++i) {
        many += "<path/>";
    }
    REQUIRE(render(many + std::string(end)));
    many += "<path/>";
    many += end;
    rejects(many, ErrorCode::IMG_002);
}
