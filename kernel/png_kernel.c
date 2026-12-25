#include <stddef.h>
#include <stdint.h>
#include "../programs/lodepng.h"

extern int kmalloc(int size);
extern void kfree(int pointer);

typedef struct png_allocation {
    unsigned int size;
} png_allocation;

void lodepng_free(void *pointer);

void *lodepng_malloc(size_t size)
{
    png_allocation *allocation;
    if (size == 0 || size > 0x007FFFF0u) {
        return 0;
    }
    allocation = (png_allocation *)kmalloc((int)(size + sizeof(*allocation)));
    if (allocation == 0) {
        return 0;
    }
    allocation->size = (unsigned int)size;
    return allocation + 1;
}

void *lodepng_realloc(void *pointer, size_t new_size)
{
    png_allocation *old_allocation;
    void *new_pointer;
    unsigned char *source;
    unsigned char *destination;
    size_t old_size;
    size_t count;
    size_t i;
    if (pointer == 0) {
        return lodepng_malloc(new_size);
    }
    if (new_size == 0) {
        lodepng_free(pointer);
        return 0;
    }
    if (new_size > 0x007FFFF0u) {
        return 0;
    }
    old_allocation = ((png_allocation *)pointer) - 1;
    old_size = old_allocation->size;
    new_pointer = lodepng_malloc(new_size);
    if (new_pointer == 0) {
        return 0;
    }
    count = old_size < new_size ? old_size : new_size;
    source = (unsigned char *)pointer;
    destination = (unsigned char *)new_pointer;
    for (i = 0; i < count; ++i) {
        destination[i] = source[i];
    }
    lodepng_free(pointer);
    return new_pointer;
}

void lodepng_free(void *pointer)
{
    if (pointer != 0) {
        kfree((int)(((png_allocation *)pointer) - 1));
    }
}

static unsigned int read_be32(const unsigned char *bytes)
{
    return ((unsigned int)bytes[0] << 24) |
        ((unsigned int)bytes[1] << 16) |
        ((unsigned int)bytes[2] << 8) | bytes[3];
}

/* Decode only bounded, in-memory PNGs. The caller owns the returned RGBA. */
int merlin_png_decode32(const unsigned char *input, unsigned int input_size,
    unsigned int *width_out, unsigned int *height_out, unsigned char **rgba_out)
{
    unsigned int width;
    unsigned int height;
    unsigned char *rgba = 0;
    unsigned int error;
    static const unsigned char signature[8] = {
        137, 80, 78, 71, 13, 10, 26, 10
    };
    unsigned int i;

    if (input == 0 || width_out == 0 || height_out == 0 || rgba_out == 0 ||
        input_size < 24 || input_size > 1048576u) {
        return -1;
    }
    for (i = 0; i < 8; ++i) {
        if (input[i] != signature[i]) {
            return -1;
        }
    }
    width = read_be32(input + 16);
    height = read_be32(input + 20);
    if (width == 0 || height == 0 || width > 1024 || height > 768 ||
        width > 786432u / height) {
        return -1;
    }

    error = lodepng_decode32(&rgba, &width, &height, input, input_size);
    if (error != 0 || rgba == 0) {
        lodepng_free(rgba);
        return error == 0 ? -1 : (int)error;
    }
    *width_out = width;
    *height_out = height;
    *rgba_out = rgba;
    return 0;
}

void merlin_png_free(unsigned char *rgba)
{
    lodepng_free(rgba);
}
