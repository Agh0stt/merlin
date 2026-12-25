#include "merlin.h"
#include "lodepng.h"

#define PNG_FILE_CAPACITY 1048576u
#define PNG_MAX_PIXELS 786432u

static unsigned int read_be32(const unsigned char *bytes)
{
    return ((unsigned int)bytes[0] << 24) |
        ((unsigned int)bytes[1] << 16) |
        ((unsigned int)bytes[2] << 8) | bytes[3];
}

int main(int argc, char **argv)
{
    merlin_display_info display;
    unsigned char *file_data;
    unsigned char *rgba = 0;
    unsigned int width = 0;
    unsigned int height = 0;
    unsigned int pixel_count;
    unsigned int i;
    unsigned int error;
    int file_size;
    int image_x;
    int image_y;
    int handle;

    if (argc < 2 || argv[1] == 0 || argv[1][0] == '\0') {
        puts("Usage: imageview /path/to/image.png");
        return 1;
    }
    file_data = (unsigned char *)malloc(PNG_FILE_CAPACITY);
    if (file_data == 0) {
        puts("Image Viewer could not allocate its file buffer.");
        return 1;
    }
    file_size = merlin_fs_read(argv[1], file_data, PNG_FILE_CAPACITY);
    if (file_size < 24) {
        free(file_data);
        puts("Could not read the PNG file.");
        return 1;
    }
    width = read_be32(file_data + 16);
    height = read_be32(file_data + 20);
    if (width == 0 || height == 0 || width > 1024 || height > 768 ||
        width * height > PNG_MAX_PIXELS) {
        free(file_data);
        puts("PNG dimensions are unsupported (maximum 1024 x 768).");
        return 1;
    }
    error = lodepng_decode32(&rgba, &width, &height, file_data,
        (size_t)file_size);
    free(file_data);
    if (error != 0 || rgba == 0 || width == 0 || height == 0 ||
        width * height > PNG_MAX_PIXELS) {
        if (rgba != 0) { free(rgba); }
        puts("PNG decoding failed or image dimensions are too large.");
        return 1;
    }

    pixel_count = width * height;
    for (i = 0; i < pixel_count; i++) {
        unsigned int red = rgba[i * 4];
        unsigned int green = rgba[i * 4 + 1];
        unsigned int blue = rgba[i * 4 + 2];
        ((unsigned int *)rgba)[i] = (red << 16) | (green << 8) | blue;
    }

    handle = merlin_window_open("Merlin Image Viewer", 660, 480);
    if (handle < 0) {
        free(rgba);
        puts("Image Viewer could not create a window.");
        return 1;
    }
    merlin_gui_get_info(&display);
    merlin_gui_fill_rect(0, 0, (int)display.width, (int)display.height,
        0x171B27);
    image_x = ((int)display.width - (int)width) / 2;
    image_y = ((int)display.height - (int)height) / 2;
    merlin_gui_draw_pixels(image_x, image_y, (int)width, (int)height,
        (const unsigned int *)rgba);
    merlin_gui_present();
    free(rgba);

    for (;;) {
        merlin_window_event event;
        int result = merlin_window_wait_event(&event);
        if (result < 0) { return 1; }
        if (event.type == MERLIN_EVENT_KEY_DOWN && event.key == 27) {
            return 0;
        }
    }
}
