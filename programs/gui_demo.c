#include "merlin.h"

static NewButton g_count_button;
static NewButton g_toggle_button;
static NewButton g_disabled_button;
static NewButton g_radio_buttons[2];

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
        "Try either button or press any key.");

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

    g_count_button.x = 230;
    g_count_button.y = height - 72;
    g_count_button.width = 190;
    g_count_button.height = 44;
    g_count_button.label = "NewButton";
    g_count_button.flags = MERLIN_BUTTON_MERLIN_LOGO;
    merlin_gui_new_button(&g_count_button);
    merlin_gui_new_button(&g_toggle_button);
    merlin_gui_new_button(&g_disabled_button);
    merlin_gui_new_button(&g_radio_buttons[0]);
    merlin_gui_new_button(&g_radio_buttons[1]);
    merlin_gui_draw_text(28, height - 153, 0xC6D0E2, "Button states:");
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

    merlin_gui_button_init(&g_toggle_button, 28, (int)display.height - 132,
        150, 34, "Toggle", 0);
    merlin_gui_button_set_type(&g_toggle_button,
        MERLIN_BUTTON_TYPE_TOGGLE, 0);
    merlin_gui_button_init(&g_disabled_button, 190,
        (int)display.height - 132, 150, 34, "Disabled", 0);
    merlin_gui_button_set_enabled(&g_disabled_button, 0);
    merlin_gui_button_init(&g_radio_buttons[0], 350,
        (int)display.height - 132, 100, 34, "Choice A", 0);
    merlin_gui_button_set_type(&g_radio_buttons[0],
        MERLIN_BUTTON_TYPE_RADIO, 1);
    merlin_gui_button_init(&g_radio_buttons[1], 458,
        (int)display.height - 132, 110, 34, "Choice B", 0);
    merlin_gui_button_set_type(&g_radio_buttons[1],
        MERLIN_BUTTON_TYPE_RADIO, 1);
    merlin_gui_button_set_checked(&g_radio_buttons[0], 1);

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
        } else if (event.type == MERLIN_EVENT_MOUSE_DOWN ||
            event.type == MERLIN_EVENT_MOUSE_UP ||
            event.type == MERLIN_EVENT_MOUSE_MOVE ||
            event.type == MERLIN_EVENT_BLUR) {
            if (event.type == MERLIN_EVENT_MOUSE_DOWN &&
                event.x >= 28 && event.x < 218 &&
                event.y >= (int)display.height - 72 &&
                event.y < (int)display.height - 28) {
                clicks++;
            }
            int button_event = merlin_gui_button_event(&g_count_button,
                &event);
            if (button_event < 0) { return 1; }
            if (button_event == 1) { clicks++; }
            button_event = merlin_gui_button_event(&g_toggle_button, &event);
            if (button_event < 0) { return 1; }
            if (button_event == 1) { clicks++; }
            button_event = merlin_gui_button_event(&g_disabled_button, &event);
            if (button_event < 0) { return 1; }
            for (int i = 0; i < 2; i++) {
                button_event = merlin_gui_button_event(&g_radio_buttons[i],
                    &event);
                if (button_event < 0) { return 1; }
                if (button_event == 1) {
                    merlin_gui_button_group_select(g_radio_buttons, 2,
                        (unsigned int)i);
                    clicks++;
                }
            }
        } else if (event.type == MERLIN_EVENT_RESIZE) {
            display.width = (unsigned int)event.x;
            display.height = (unsigned int)event.y;
            g_toggle_button.y = (int)display.height - 132;
            g_disabled_button.y = (int)display.height - 132;
            g_radio_buttons[0].y = (int)display.height - 132;
            g_radio_buttons[1].y = (int)display.height - 132;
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
