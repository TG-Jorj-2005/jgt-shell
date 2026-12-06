#pragma once

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

enum jgt_decode_result {
    JGT_DECODE_OK, JGT_DECODE_INVALID, JGT_DECODE_LIMIT, JGT_DECODE_CANCELLED, JGT_DECODE_MEMORY
};
enum { JGT_IMAGE_SIDE_LIMIT = 8192, JGT_IMAGE_BYTES_LIMIT = 64 * 1024 * 1024 };

struct jgt_decode {
    const unsigned char* input;
    size_t input_size;
    unsigned width;
    unsigned height;
    unsigned char* (*allocate)(void*);
    int (*cancelled)(void*);
    void* context;
};

enum jgt_decode_result jgt_decode_png(const struct jgt_decode*);
enum jgt_decode_result jgt_decode_jpeg(const struct jgt_decode*);

#ifdef __cplusplus
}
#endif
