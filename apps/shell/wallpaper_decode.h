#pragma once

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

enum jgt_decode_result { JGT_DECODE_OK, JGT_DECODE_INVALID, JGT_DECODE_LIMIT, JGT_DECODE_CANCELLED };
enum { JGT_IMAGE_SIDE_LIMIT = 8192, JGT_IMAGE_BYTES_LIMIT = 64 * 1024 * 1024 };

struct jgt_decode {
    const unsigned char* input;
    size_t input_size;
    uint32_t* output; // Native-endian, premultiplied ARGB8888.
    unsigned width;
    unsigned height;
    uint32_t background;
    int (*cancelled)(void*);
    void* token;
};

enum jgt_decode_result jgt_decode_wallpaper(const struct jgt_decode*);

#ifdef __cplusplus
}
#endif
