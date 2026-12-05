#include "gles_golden.hpp"
#include "../text_corpus.hpp"

#include <GLES3/gl3.h>
#include <png.h>

#include <algorithm>
#include <array>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <sstream>
#include <vector>

#include <jgt/engine/text.hpp>

namespace jgt::test {
namespace {

using namespace engine;

constexpr int width = 224;
constexpr int height = 190;
constexpr int tolerance = 3;
constexpr std::size_t maxDifferentPixels = 16;
constexpr Color clear{0.07F, 0.10F, 0.14F, 1};
constexpr Color white{1, 1, 1, 1};
constexpr std::array samples{latin, romanian, arabic, cjk, emoji, familyEmoji};
constexpr char mixedFamilies[] = "Noto Sans, Noto Sans Arabic";

template <typename T>
bool checked(const Result<T>& result) {
    if (!result) {
        std::cerr << result.error().message << '\n';
    }
    return result.has_value();
}

struct Png {
    png_image image{};
    Png() { image.version = PNG_IMAGE_VERSION; }
    ~Png() { png_image_free(&image); }
    Png(const Png&) = delete;
    Png& operator=(const Png&) = delete;
};

bool writePng(const std::filesystem::path& path, wayland::Size size, const std::vector<GLubyte>& pixels) {
    Png png;
    png.image.width = static_cast<png_uint_32>(size.width);
    png.image.height = static_cast<png_uint_32>(size.height);
    png.image.format = PNG_FORMAT_RGBA;
    if (png_image_write_to_file(&png.image, path.c_str(), false, pixels.data(), 0, nullptr)) {
        return true;
    }
    std::cerr << path << ": " << png.image.message << '\n';
    return false;
}

bool readPng(const std::filesystem::path& path, wayland::Size size, std::vector<GLubyte>& pixels) {
    Png png;
    if (!png_image_begin_read_from_file(&png.image, path.c_str())) {
        std::cerr << path << ": " << png.image.message << '\n';
        return false;
    }
    if (png.image.width != static_cast<png_uint_32>(size.width) ||
        png.image.height != static_cast<png_uint_32>(size.height)) {
        std::cerr << path << ": unexpected reference dimensions\n";
        return false;
    }
    png.image.format = PNG_FORMAT_RGBA;
    pixels.resize(PNG_IMAGE_SIZE(png.image));
    if (png_image_finish_read(&png.image, nullptr, pixels.data(), 0, nullptr)) {
        return true;
    }
    std::cerr << path << ": " << png.image.message << '\n';
    return false;
}

std::string fontFingerprint() {
    std::ostringstream result;
    result << "fontconfig-v1\n";
    for (const auto& sample : samples) {
        const auto font = matchFont(sample);
        if (!font) {
            std::cerr << "SKIP: Required font family " << sample.family << " lacks coverage or is unavailable for "
                      << sample.name << '\n';
            return {};
        }
        result << sample.name;
        for (const auto* key : {FC_FAMILY, FC_STYLE, FC_POSTSCRIPT_NAME}) {
            FcChar8* value = nullptr;
            result << '\t';
            if (FcPatternGetString(font.get(), key, 0, &value) == FcResultMatch) {
                result << reinterpret_cast<const char*>(value);
            }
        }
        for (const auto* key : {FC_INDEX, FC_FONTVERSION}) {
            int value = -1;
            FcPatternGetInteger(font.get(), key, 0, &value);
            result << '\t' << value;
        }
        result << '\n';
    }
    return result.str();
}

bool emitText(GlyphAtlas& atlas, Scale scale, DrawList& commands) {
    const TextShaper shaper;
    float y = 55;
    const auto emit = [&](std::string_view text, std::string_view family) {
        const auto shaped = shaper.shape({text, family, 14});
        if (!checked(shaped) || shaped->missingGlyphs || shaped->glyphs.empty() ||
            std::ranges::any_of(shaped->glyphs, [](const auto& glyph) { return glyph.index == 0; })) {
            std::cerr << "Could not shape golden text with " << family << '\n';
            return false;
        }
        const auto commandCount = commands.size();
        if (!checked(atlas.emit(*shaped, scale, {10, y}, white, commands)) || commands.size() == commandCount) {
            std::cerr << "No glyph quads emitted for golden text with " << family << '\n';
            return false;
        }
        y += 18;
        return true;
    };
    return std::ranges::all_of(samples, [&](const auto& sample) { return emit(sample.text, sample.family); }) &&
        emit(mixedBidi, mixedFamilies);
}

std::vector<GLubyte> render(const GoldenCase& spec, gles::Renderer& renderer, wayland::LayerSurface& layer) {
    const auto target = renderer.attach(layer);
    const auto texture = renderer.createTexture(TextureFormat::RGBA8, {2, 2});
    const std::array<std::uint8_t, 16> texels{255, 62, 94, 255, 28, 230, 174, 255,
                                             50, 93, 220, 255, 253, 183, 68, 255};
    if (!checked(target) || !checked(texture) ||
        !checked(renderer.updateTexture(*texture, {0, 0, 2, 2}, std::as_bytes(std::span(texels)), 8))) {
        return {};
    }
    const auto size = spec.size();
    if (layer.current().pixels != size) {
        std::cerr << "Unexpected golden framebuffer size\n";
        return {};
    }

    const Scale scale{static_cast<float>(spec.scalePercent) / 100};
    const std::array<LogicalRect, 1> damage{{{0, 0, width, height}}};
    DrawList commands{
        FillRect{{8, 8, 35, 36}, {0.11F, 0.65F, 0.72F, 1}},
        RoundedRect{{53, 8, 45, 36}, {9, 4, 12, 6}, Color{0.40F, 0.20F, 0.72F, 1}, 2,
                    {0.76F, 0.68F, 0.97F, 1}},
        PushClip{{106, 8, 41, 36}, 11},
        PushClip{{113, 12, 44, 32}, 8},
        FillRect{{100, 4, 64, 42}, {0.93F, 0.51F, 0.24F, 1}},
        FillRect{{125, 4, 21, 42}, Color::fromStraight(0.9F, 0.2F, 0.28F, 0.5F)},
        PopClip{}, PopClip{},
        Image{*texture, {0, 0, 1, 1}, {165, 8, 48, 36}}
    };
    GlyphAtlas atlas(renderer);
    if (spec.text && (!checked(atlas.beginFrame()) || !emitText(atlas, scale, commands))) {
        return {};
    }

    auto frame = renderer.beginFrame(*target, {{size.width, size.height}, scale, damage, clear,
                                               layer.current().generation});
    if (!checked(frame)) {
        return {};
    }
    std::vector<GLubyte> pixels;
    if (checked(renderer.draw(*frame, commands))) {
        const auto stride = static_cast<std::ptrdiff_t>(size.width) * 4;
        pixels.resize(static_cast<std::size_t>(stride) * static_cast<std::size_t>(size.height));
        glReadPixels(0, 0, size.width, size.height, GL_RGBA, GL_UNSIGNED_BYTE, pixels.data());
        if (glGetError() == GL_NO_ERROR) {
            for (int y = 0; y < size.height / 2; ++y) {
                const auto row = pixels.begin() + y * stride;
                std::swap_ranges(row, row + stride, pixels.begin() + (size.height - 1 - y) * stride);
            }
        } else {
            std::cerr << "Could not read the golden framebuffer\n";
            pixels.clear();
        }
    }
    // Read the back buffer without swapping or mapping the layer.
    renderer.abandon(std::move(*frame));
    atlas.endFrame();
    if (!checked(renderer.destroyTexture(*texture))) {
        return {};
    }
    return pixels;
}

bool compare(const GoldenCase& spec, const std::string& name, const std::vector<GLubyte>& actual) {
    std::vector<GLubyte> expected;
    const bool referenceValid = readPng(spec.references / (name + ".png"), spec.size(), expected);
    auto diff = actual;
    std::size_t different = 0;
    for (std::size_t i = 0; i < actual.size(); i += 4) {
        bool mismatch = !referenceValid;
        for (std::size_t channel = 0; referenceValid && channel < 4; ++channel) {
            mismatch |= std::abs(actual[i + channel] - expected[i + channel]) > tolerance;
        }
        different += mismatch;
        diff[i] = mismatch ? 255 : actual[i] / 4;
        diff[i + 1] = mismatch ? 0 : actual[i + 1] / 4;
        diff[i + 2] = mismatch ? 255 : actual[i + 2] / 4;
        diff[i + 3] = 255;
    }
    if (referenceValid && different <= maxDifferentPixels) {
        return true;
    }
    std::cerr << name << ": " << different << " differing pixels, limit " << maxDifferentPixels << '\n';
    std::filesystem::create_directories(spec.artifacts);
    const auto actualPath = spec.artifacts / (name + ".actual.png");
    const auto diffPath = spec.artifacts / (name + ".diff.png");
    if (writePng(actualPath, spec.size(), actual) && writePng(diffPath, spec.size(), diff)) {
        std::cerr << "Wrote " << actualPath << " and " << diffPath << '\n';
    }
    return false;
}

} // namespace

wayland::Size GoldenCase::size() const noexcept {
    return {width * scalePercent / 100, height * scalePercent / 100};
}

int runGolden(const GoldenCase& spec, gles::Renderer& renderer, wayland::LayerSurface& layer) {
    const auto info = renderer.info();
    if (!info.software || !info.renderer.contains("llvmpipe") || !info.eglVendor.contains("Mesa")) {
        std::cerr << "Expected Mesa llvmpipe, got " << info.eglVendor << ' ' << info.renderer << '\n';
        return 1;
    }
    const auto name = std::string{spec.text ? "text-" : "geometry-"} + std::to_string(spec.scalePercent);
    const auto* updateVariable = std::getenv("JGT_UPDATE_GOLDENS");
    const bool update = updateVariable && std::string_view{updateVariable} == "1";
    const auto fontPath = spec.references / (name + ".fonts");
    std::string fingerprint;
    if (spec.text) {
        fingerprint = fontFingerprint();
        if (fingerprint.empty()) {
            return 77;
        }
        if (!update) {
            std::ifstream saved(fontPath, std::ios::binary);
            if (!saved) {
                std::cerr << "Missing text golden fingerprint " << fontPath << '\n';
                return 1;
            }
            std::ostringstream reference;
            reference << saved.rdbuf();
            if (reference.str() != fingerprint) {
                std::cerr << "SKIP: Fontconfig fingerprint differs for " << name
                          << "\nExpected:\n" << reference.str() << "Current:\n" << fingerprint;
                return 77;
            }
        }
    }
    const auto pixels = render(spec, renderer, layer);
    if (pixels.empty()) {
        return 1;
    }
    if (!update) {
        return compare(spec, name, pixels) ? 0 : 1;
    }
    std::filesystem::create_directories(spec.references);
    if (!writePng(spec.references / (name + ".png"), spec.size(), pixels)) {
        return 1;
    }
    if (spec.text) {
        std::ofstream saved(fontPath, std::ios::binary);
        saved << fingerprint;
        saved.close();
        if (!saved) {
            std::cerr << "Could not write " << fontPath << '\n';
            return 1;
        }
    }
    return 0;
}

} // namespace jgt::test
