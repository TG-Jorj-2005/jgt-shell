#include "wallpaper_decode.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <jpeglib.h>
#include <png.h>

static int valid_dimensions(unsigned width, unsigned height) {
    return width > 0 && width <= JGT_IMAGE_SIDE_LIMIT && height > 0 &&
           height <= JGT_IMAGE_SIDE_LIMIT && width <= JGT_IMAGE_BYTES_LIMIT / 4u / height;
}

static void scale_row(const struct jgt_decode* job, const unsigned char* row,
                      unsigned source_width, unsigned y, unsigned channels) {
    uint32_t* output = job->output + (size_t)y * job->width;
    for (unsigned x = 0; x < job->width; ++x) {
        const unsigned char* pixel = row + (size_t)(x * source_width / job->width) * channels;
        const unsigned alpha = channels == 4 ? pixel[3] : 255;
        const unsigned inverse = 255 - alpha;
        const uint32_t red = (pixel[0] * alpha + ((job->background >> 16) & 255) * inverse + 127) / 255;
        const uint32_t green = (pixel[1] * alpha + ((job->background >> 8) & 255) * inverse + 127) / 255;
        const uint32_t blue = (pixel[2] * alpha + (job->background & 255) * inverse + 127) / 255;
        output[x] = UINT32_C(0xff000000) | (red << 16) | (green << 8) | blue;
    }
}

struct png_input { const unsigned char* cursor; size_t remaining; };

static void read_png(png_structp png, png_bytep dest, png_size_t bytes) {
    struct png_input* source = png_get_io_ptr(png);
    if (bytes > source->remaining) {
        png_error(png, "Truncated PNG");
    }
    memcpy(dest, source->cursor, bytes);
    source->cursor += bytes;
    source->remaining -= bytes;
}

static void png_failure(png_structp png, png_const_charp message) {
    (void)message;
    png_longjmp(png, 1);
}

static void ignore_png_warning(png_structp png, png_const_charp message) {
    (void)png;
    (void)message;
}

static enum jgt_decode_result read_png_rows(png_structp png, png_infop info, const struct jgt_decode* job) {
    struct png_input source = {job->input, job->input_size};
    png_set_read_fn(png, &source, read_png);
    png_set_chunk_malloc_max(png, 256 * 1024);
    png_set_chunk_cache_max(png, 8);
    png_read_info(png, info);
    const unsigned width = png_get_image_width(png, info);
    const unsigned height = png_get_image_height(png, info);
    if (!valid_dimensions(width, height)) {
        return JGT_DECODE_LIMIT;
    }
    if (png_get_interlace_type(png, info) != PNG_INTERLACE_NONE) {
        return JGT_DECODE_INVALID;
    }
    const int depth = png_get_bit_depth(png, info);
    const int color = png_get_color_type(png, info);
    const int transparency = png_get_valid(png, info, PNG_INFO_tRNS) != 0;
    if (depth == 16) {
        png_set_strip_16(png);
    }
    if (color == PNG_COLOR_TYPE_PALETTE) {
        png_set_palette_to_rgb(png);
    }
    if (color == PNG_COLOR_TYPE_GRAY && depth < 8) {
        png_set_expand_gray_1_2_4_to_8(png);
    }
    if (transparency) {
        png_set_tRNS_to_alpha(png);
    }
    if (color == PNG_COLOR_TYPE_GRAY || color == PNG_COLOR_TYPE_GRAY_ALPHA) {
        png_set_gray_to_rgb(png);
    }
    if (!(color & PNG_COLOR_MASK_ALPHA) && !transparency) {
        png_set_add_alpha(png, 255, PNG_FILLER_AFTER);
    }
    png_read_update_info(png, info);
    if (png_get_rowbytes(png, info) != width * 4u) {
        return JGT_DECODE_INVALID;
    }
    unsigned char row[JGT_IMAGE_SIDE_LIMIT * 4];
    unsigned y = 0;
    for (unsigned source_y = 0; source_y < height; ++source_y) {
        if (job->cancelled(job->token)) {
            return JGT_DECODE_CANCELLED;
        }
        png_read_row(png, row, NULL);
        while (y < job->height && y * height / job->height == source_y) {
            scale_row(job, row, width, y++, 4);
        }
    }
    png_read_end(png, NULL);
    return JGT_DECODE_OK;
}

static enum jgt_decode_result decode_png(const struct jgt_decode* job) {
    png_structp png = png_create_read_struct(PNG_LIBPNG_VER_STRING, NULL, png_failure, ignore_png_warning);
    if (!png) {
        return JGT_DECODE_LIMIT;
    }
    png_infop info = png_create_info_struct(png);
    if (!info) {
        png_destroy_read_struct(&png, NULL, NULL);
        return JGT_DECODE_LIMIT;
    }
    enum jgt_decode_result result = JGT_DECODE_INVALID;
    if (setjmp(png_jmpbuf(png)) == 0) {
        result = read_png_rows(png, info, job);
    }
    png_destroy_read_struct(&png, &info, NULL);
    return result;
}

struct jpeg_failure { struct jpeg_error_mgr base; jmp_buf jump; };

static void jpeg_abort_decode(j_common_ptr common) {
    struct jpeg_failure* failure = (struct jpeg_failure*)common->err;
    longjmp(failure->jump, 1);
}

static void jpeg_message(j_common_ptr common, int level) {
    if (level < 0) {
        jpeg_abort_decode(common);
    }
}

static enum jgt_decode_result read_jpeg_rows(j_decompress_ptr jpeg, const struct jgt_decode* job) {
    jpeg_create_decompress(jpeg);
    jpeg->mem->max_memory_to_use = 3 * 1024 * 1024;
    jpeg_mem_src(jpeg, job->input, (unsigned long)job->input_size);
    if (jpeg_read_header(jpeg, TRUE) != JPEG_HEADER_OK) {
        return JGT_DECODE_INVALID;
    }
    if (!valid_dimensions(jpeg->image_width, jpeg->image_height)) {
        return JGT_DECODE_LIMIT;
    }
    // Multiple scans require a full coefficient buffer and may use a backing file.
    if (jpeg_has_multiple_scans(jpeg)) {
        return JGT_DECODE_INVALID;
    }
    jpeg->out_color_space = JCS_RGB;
    for (unsigned denominator = 8; denominator > 1; denominator /= 2) {
        if (jpeg->image_width / denominator >= job->width &&
            jpeg->image_height / denominator >= job->height) {
            jpeg->scale_denom = denominator;
            break;
        }
    }
    if (!jpeg_start_decompress(jpeg) || jpeg->output_components != 3 ||
        !valid_dimensions(jpeg->output_width, jpeg->output_height)) {
        return JGT_DECODE_INVALID;
    }
    unsigned char row[JGT_IMAGE_SIDE_LIMIT * 3];
    JSAMPROW rows[] = {row};
    unsigned y = 0;
    while (jpeg->output_scanline < jpeg->output_height) {
        if (job->cancelled(job->token)) {
            return JGT_DECODE_CANCELLED;
        }
        const unsigned source_y = jpeg->output_scanline;
        if (jpeg_read_scanlines(jpeg, rows, 1) != 1) {
            return JGT_DECODE_INVALID;
        }
        while (y < job->height && y * jpeg->output_height / job->height == source_y) {
            scale_row(job, row, jpeg->output_width, y++, 3);
        }
    }
    return jpeg_finish_decompress(jpeg) ? JGT_DECODE_OK : JGT_DECODE_INVALID;
}

static enum jgt_decode_result decode_jpeg(const struct jgt_decode* job) {
    struct jpeg_decompress_struct* jpeg = calloc(1, sizeof(*jpeg));
    if (!jpeg) {
        return JGT_DECODE_LIMIT;
    }
    struct jpeg_failure failure;
    jpeg->err = jpeg_std_error(&failure.base);
    failure.base.error_exit = jpeg_abort_decode;
    failure.base.emit_message = jpeg_message;
    enum jgt_decode_result result = JGT_DECODE_INVALID;
    if (setjmp(failure.jump) == 0) {
        result = read_jpeg_rows(jpeg, job);
    }
    jpeg_destroy_decompress(jpeg);
    free(jpeg);
    return result;
}

enum jgt_decode_result jgt_decode_wallpaper(const struct jgt_decode* job) {
    if (!valid_dimensions(job->width, job->height)) {
        return JGT_DECODE_LIMIT;
    }
    if (job->input_size >= 8 && png_sig_cmp(job->input, 0, 8) == 0) {
        return decode_png(job);
    }
    if (job->input_size >= 2 && job->input[0] == 0xff && job->input[1] == 0xd8) {
        return decode_jpeg(job);
    }
    return JGT_DECODE_INVALID;
}
