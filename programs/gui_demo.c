#include "merlin.h"

static void draw_demo(int width, int height, int clicks)
{
    char count_text[48];
    const char digits[] = "0123456789";
    int value = clicks;
    int count = 0;
    int i;

    merlin_gui_fill_rect(0, 0, width, height, 0x111827);
    merlin_gui_fill_rect(24, 24, width - 48, 3, 0x71D5F5);
    merlin_gui_draw_text(28, 48, 0xF4F6FF, "Merlin GUI SDK");
    merlin_gui_draw_text(28, 82, 0xAEBBD1,
        "Independent window surface, composed by the kernel.");
    merlin_gui_fill_rect(28, 124, width - 56, 1, 0x33415D);

    merlin_gui_draw_text(28, 154, 0x71D5F5, "Live input counter");
    merlin_gui_draw_text(28, 190, 0xC6D0E2,
        "Click the teal button or press any key.");

    for (i = 0; i < 10; i++) {
        count_text[i] = '\0';
    }
    do {
        count_text[count++] = digits[value % 10];
        value /= 10;
    } while (value > 0 && count < 10);
    for (i = 0; i < count / 2; i++) {
        char swap = count_text[i];
        count_text[i] = count_text[count - 1 - i];
        count_text[count - 1 - i] = swap;
    }
    count_text[count] = '\0';
    merlin_gui_draw_text(28, 230, 0xF4F6FF, "Input events:");
    merlin_gui_draw_text(168, 230, 0xF0B75D, count_text);

    merlin_gui_fill_rect(28, height - 72, 190, 44, 0x1D6D78);
    merlin_gui_draw_text(54, height - 60, 0xFFFFFF, "Count a click");
    merlin_gui_draw_line(width - 96, height - 48,
        width - 36, height - 48, 0x71D5F5);
}

int main(void)
{
    merlin_display_info display;
    merlin_window_event event;
    int clicks = 0;
    int handle = merlin_window_open("Merlin SDK Demo", 620, 390);
    if (handle < 0 || merlin_gui_get_info(&display) < 0) {
        puts("Could not create a Merlin application window.");
        return 1;
    }

    draw_demo((int)display.width, (int)display.height, clicks);
    merlin_gui_present();

    for (;;) {
        int result = merlin_window_wait_event(&event);
        if (result < 0) {
            return 1;
        }
        if (event.type == MERLIN_EVENT_KEY_DOWN) {
            if (event.key == 27 || event.key == 'q' || event.key == 'Q') {
                merlin_window_close();
            }
            clicks++;
        } else if (event.type == MERLIN_EVENT_MOUSE_DOWN) {
            if (event.x >= 28 && event.x < 218 &&
                event.y >= (int)display.height - 72 &&
                event.y < (int)display.height - 28) {
                clicks++;
            }
        } else if (event.type == MERLIN_EVENT_RESIZE) {
            display.width = (unsigned int)event.x;
            display.height = (unsigned int)event.y;
            draw_demo((int)display.width, (int)display.height, clicks);
            merlin_gui_present();
            continue;
        } else {
            continue;
        }
        draw_demo((int)display.width, (int)display.height, clicks);
        merlin_gui_present();
    }
}
