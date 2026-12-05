#include <jgt/engine/svg_rasterizer.hpp>

#include <algorithm>
#include <array>
#include <cstring>

#if defined(JGT_SVG_RSVG) || defined(JGT_SVG_LUNA)
#include <libxml/xmlreader.h>
#include <libxml/xmlwriter.h>
#endif
#ifdef JGT_SVG_RSVG
#include <cairo.h>
#include <librsvg/rsvg.h>
#endif
#ifdef JGT_SVG_LUNA
#include <lunasvg.h>
#endif

namespace jgt::engine {
namespace {

constexpr Error invalid{ErrorCode::IMG_001, "Invalid or unsupported SVG icon"};
constexpr Error limit{ErrorCode::IMG_002, "SVG icon exceeds size or complexity limits"};
constexpr Error expired{ErrorCode::IMG_002, "SVG icon exceeded its time budget or was cancelled"};

#if defined(JGT_SVG_RSVG) || defined(JGT_SVG_LUNA)
bool stopped(core::MonoTime deadline, const os::CancellationToken* token) {
    return core::monoNow() >= deadline || (token && token->stopRequested());
}

constexpr std::string_view svgNs = "http://www.w3.org/2000/svg";
constexpr std::array elements{
    "svg", "g", "defs", "path", "rect", "circle", "ellipse", "line", "polyline", "polygon",
    "linearGradient", "radialGradient", "stop",
};
constexpr std::array attributes{
    "id", "viewBox", "width", "height", "x", "y", "x1", "x2", "y1", "y2",
    "cx", "cy", "r", "rx", "ry", "fx", "fy", "fr", "d", "points", "transform",
    "preserveAspectRatio", "fill", "fill-rule", "fill-opacity", "stroke", "stroke-width",
    "stroke-linecap", "stroke-linejoin", "stroke-miterlimit", "stroke-opacity",
    "stroke-dasharray", "stroke-dashoffset", "gradientUnits", "gradientTransform",
    "spreadMethod", "offset", "stop-color", "stop-opacity", "color", "opacity",
};

std::string_view view(const xmlChar* value) {
    return value ? reinterpret_cast<const char*>(value) : "";
}

bool paintReference(std::string_view value) {
    if (!value.starts_with("url(#") || !value.ends_with(')') || value.size() < 7) {
        return false;
    }
    const auto id = value.substr(5, value.size() - 6);
    return id.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-_.")
        == std::string_view::npos;
}

bool safeAttribute(std::string_view element, std::string_view name, std::string_view value) {
    if (std::ranges::find(attributes, name) == attributes.end()) {
        return false;
    }
    // Per-shape opacity may use a temporary surface. Nested group opacity can stack them.
    if (name == "opacity" && (element == "g" || element == "svg")) {
        return false;
    }
    if (value.find_first_of("\\@:/") != std::string_view::npos) {
        return false;
    }
    if (value.find('(') != std::string_view::npos) {
        if (name == "fill" || name == "stroke") {
            if (paintReference(value)) {
                return true;
            }
        }
        // Keep function values to presentation color and transform syntax. No CSS
        // stylesheet, escaped token, or external resource loader receives input.
        if (name == "fill" || name == "stroke" || name == "color" || name == "stop-color") {
            return (value.starts_with("rgb(") || value.starts_with("rgba(") ||
                    value.starts_with("hsl(") || value.starts_with("hsla(")) &&
                value.substr(value.find('(') + 1).find_first_not_of("0123456789.+-,% )\t\r\n")
                    == std::string_view::npos;
        }
        return name == "transform" || name == "gradientTransform";
    }
    return true;
}

Result<std::string> sanitize(std::string_view svg, core::MonoTime deadline,
                             const os::CancellationToken* token) {
    constexpr int elementLimit = 20'000;
    constexpr int nestingLimit = 64;
    int options = XML_PARSE_NONET | XML_PARSE_NOERROR | XML_PARSE_NOWARNING;
#if LIBXML_VERSION >= 21300
    options |= XML_PARSE_NO_XXE;
#endif
    const std::unique_ptr<xmlTextReader, decltype(&xmlFreeTextReader)> reader{
        xmlReaderForMemory(svg.data(), static_cast<int>(svg.size()), nullptr, "UTF-8", options),
        xmlFreeTextReader};
    const std::unique_ptr<xmlBuffer, decltype(&xmlBufferFree)> buffer{xmlBufferCreate(), xmlBufferFree};
    if (!reader || !buffer) {
        return std::unexpected(limit);
    }
    const std::unique_ptr<xmlTextWriter, decltype(&xmlFreeTextWriter)> writer{
        xmlNewTextWriterMemory(buffer.get(), 0), xmlFreeTextWriter};
    if (!writer) {
        return std::unexpected(limit);
    }

    auto* r = reader.get();
    auto* w = writer.get();
    int elementsSeen = 0;
    int state = 0;
    while ((state = xmlTextReaderRead(r)) == 1) {
        if (stopped(deadline, token)) {
            return std::unexpected(expired);
        }
        switch (xmlTextReaderNodeType(r)) {
        case XML_READER_TYPE_ELEMENT: {
            const auto depth = xmlTextReaderDepth(r);
            if (++elementsSeen > elementLimit || depth >= nestingLimit) {
                return std::unexpected(limit);
            }
            const auto* localName = xmlTextReaderConstLocalName(r);
            const auto name = view(localName);
            const auto ns = view(xmlTextReaderConstNamespaceUri(r));
            if ((!ns.empty() && ns != svgNs) || std::ranges::find(elements, name) == elements.end() ||
                ((depth == 0) != (name == "svg"))) {
                return std::unexpected(invalid);
            }
            const bool empty = xmlTextReaderIsEmptyElement(r) == 1;
            if (xmlTextWriterStartElement(w, localName) < 0 ||
                (depth == 0 && xmlTextWriterWriteAttribute(w, BAD_CAST "xmlns", BAD_CAST svgNs.data()) < 0)) {
                return std::unexpected(limit);
            }
            int attribute = 0;
            while ((attribute = xmlTextReaderMoveToNextAttribute(r)) == 1) {
                if (stopped(deadline, token)) {
                    return std::unexpected(expired);
                }
                if (xmlTextReaderIsNamespaceDecl(r) == 1) {
                    continue;
                }
                const auto* attrName = xmlTextReaderConstLocalName(r);
                const auto* value = xmlTextReaderConstValue(r);
                if (!view(xmlTextReaderConstNamespaceUri(r)).empty() ||
                    !safeAttribute(name, view(attrName), view(value))) {
                    return std::unexpected(invalid);
                }
                if (xmlTextWriterWriteAttribute(w, attrName, value) < 0) {
                    return std::unexpected(limit);
                }
            }
            if (attribute < 0 || (empty && xmlTextWriterEndElement(w) < 0)) {
                return std::unexpected(invalid);
            }
            break;
        }
        case XML_READER_TYPE_END_ELEMENT:
            if (xmlTextWriterEndElement(w) < 0) {
                return std::unexpected(invalid);
            }
            break;
        case XML_READER_TYPE_SIGNIFICANT_WHITESPACE:
        case XML_READER_TYPE_WHITESPACE:
        case XML_READER_TYPE_COMMENT:
            break;
        default:
            return std::unexpected(invalid);
        }
        if (xmlBufferLength(buffer.get()) > static_cast<int>(SvgRasterizer::encodedLimit)) {
            return std::unexpected(limit);
        }
    }
    if (state < 0 || !elementsSeen || xmlTextWriterFlush(w) < 0) {
        return std::unexpected(invalid);
    }
    if (xmlBufferLength(buffer.get()) > static_cast<int>(SvgRasterizer::encodedLimit)) {
        return std::unexpected(limit);
    }
    return std::string(view(xmlBufferContent(buffer.get())));
}
#endif

#ifdef JGT_SVG_RSVG
class RsvgRasterizer final : public SvgRasterizer {
    Result<void> render(std::string_view svg, DecodedImage& image) const override {
        const auto [width, height] = image.size;
        const std::unique_ptr<RsvgHandle, decltype(&g_object_unref)> handle{
            rsvg_handle_new_from_data(reinterpret_cast<const guint8*>(svg.data()), svg.size(), nullptr),
            g_object_unref};
        if (!handle) {
            return std::unexpected(invalid);
        }
        const std::unique_ptr<cairo_surface_t, decltype(&cairo_surface_destroy)> surface{
            cairo_image_surface_create_for_data(reinterpret_cast<unsigned char*>(image.pixels.data()),
                CAIRO_FORMAT_ARGB32, width, height, width * 4), cairo_surface_destroy};
        const std::unique_ptr<cairo_t, decltype(&cairo_destroy)> cr{cairo_create(surface.get()), cairo_destroy};
        const RsvgRectangle viewport{0, 0, static_cast<double>(width), static_cast<double>(height)};
        if (!rsvg_handle_render_document(handle.get(), cr.get(), &viewport, nullptr) ||
            cairo_status(cr.get()) != CAIRO_STATUS_SUCCESS) {
            return std::unexpected(invalid);
        }
        cairo_surface_flush(surface.get());
        return {};
    }
};
#endif

#ifdef JGT_SVG_LUNA
class LunaRasterizer final : public SvgRasterizer {
    Result<void> render(std::string_view svg, DecodedImage& image) const override {
        const auto document = lunasvg::Document::loadFromData(svg.data(), svg.size());
        if (!document || !(document->width() > 0) || !(document->height() > 0)) {
            return std::unexpected(invalid);
        }
        const auto [width, height] = image.size;
        const auto scale = std::min(static_cast<float>(width) / document->width(),
                                    static_cast<float>(height) / document->height());
        lunasvg::Bitmap bitmap(reinterpret_cast<std::uint8_t*>(image.pixels.data()), width, height, width * 4);
        if (bitmap.isNull()) {
            return std::unexpected(limit);
        }
        const lunasvg::Matrix matrix{scale, 0, 0, scale,
            (static_cast<float>(width) - scale * document->width()) / 2,
            (static_cast<float>(height) - scale * document->height()) / 2};
        document->render(bitmap, matrix);
        return {};
    }
};
#endif

} // namespace

Result<std::unique_ptr<SvgRasterizer>> SvgRasterizer::create(SvgBackend backend) try {
    switch (backend) {
    case SvgBackend::Rsvg:
#ifdef JGT_SVG_RSVG
        return std::make_unique<RsvgRasterizer>();
#else
        break;
#endif
    case SvgBackend::LunaSvg:
#ifdef JGT_SVG_LUNA
        return std::make_unique<LunaRasterizer>();
#else
        break;
#endif
    }
    return fail(ErrorCode::IMG_001, "SVG backend is disabled");
} catch (const std::bad_alloc&) {
    return std::unexpected(limit);
}

Result<std::unique_ptr<SvgRasterizer>> SvgRasterizer::createDefault() {
#ifdef JGT_SVG_RSVG
    return create(SvgBackend::Rsvg);
#else
    return create(SvgBackend::LunaSvg);
#endif
}

Result<DecodedImage> SvgRasterizer::rasterize(std::string_view svg, PhysicalSize target,
    const os::CancellationToken* token, core::MonoDuration budget) const try {
#if defined(JGT_SVG_RSVG) || defined(JGT_SVG_LUNA)
    const auto deadline = core::deadlineAfter(budget);
    const auto bytes = ImageDecoder::pixelBytes(target);
    if (!bytes || svg.size() > encodedLimit || target.width > sideLimit || target.height > sideLimit) {
        return std::unexpected(limit);
    }
    if (stopped(deadline, token)) {
        return std::unexpected(expired);
    }
    auto cleaned = sanitize(svg, deadline, token);
    if (!cleaned) {
        return std::unexpected(cleaned.error());
    }
    if (stopped(deadline, token)) {
        return std::unexpected(expired);
    }
    DecodedImage image{target, std::vector<std::byte>(*bytes)};
    if (auto rendered = render(*cleaned, image); !rendered) {
        return std::unexpected(rendered.error());
    }
    const auto stride = static_cast<std::size_t>(target.width) * 4;
    for (std::size_t row = 0; row < image.pixels.size(); row += stride) {
        if (stopped(deadline, token)) {
            return std::unexpected(expired);
        }
        for (auto index = row; index < row + stride; index += 4) {
            std::uint32_t argb = 0;
            std::memcpy(&argb, image.pixels.data() + index, sizeof(argb));
            image.pixels[index] = static_cast<std::byte>((argb >> 16) & 255);
            image.pixels[index + 1] = static_cast<std::byte>((argb >> 8) & 255);
            image.pixels[index + 2] = static_cast<std::byte>(argb & 255);
            image.pixels[index + 3] = static_cast<std::byte>(argb >> 24);
        }
    }
    return image;
#else
    (void)svg;
    (void)target;
    (void)token;
    (void)budget;
    return std::unexpected(invalid);
#endif
} catch (const std::bad_alloc&) {
    return std::unexpected(limit);
}

} // namespace jgt::engine
