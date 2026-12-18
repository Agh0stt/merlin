/* Small Merlin GUI example compiled by ECC itself during `make all`. */
extern int merlin_window_open(const char *title, int width, int height);
extern int merlin_gui_fill_rect(int x, int y, int width, int height,
    unsigned int color);
extern int merlin_gui_draw_text(int x, int y, unsigned int color,
    const char *text);
extern int merlin_gui_present(void);
extern int merlin_window_wait_event(int *event);
extern int merlin_window_close(void);

int main(void)
{
    int window;
    int event_dropped;
    int event_scancode;
    int event_modifiers;
    int event_key;
    int event_buttons;
    int event_y;
    int event_x;
    int event_type;

    window = merlin_window_open("ECC GUI Demo", 440, 260);
    if (window < 0) {
        return 1;
    }

    merlin_gui_fill_rect(0, 0, 440, 260, 0xF2F4F8);
    merlin_gui_fill_rect(0, 0, 440, 42, 0x26344A);
    merlin_gui_fill_rect(20, 56, 400, 3, 0xBF600C);
    merlin_gui_draw_text(20, 14, 0xFFFFFF, "ECC GUI Demo");
    merlin_gui_draw_text(24, 82, 0x202A38,
        "This window was compiled by ECC.");
    merlin_gui_draw_text(24, 112, 0x46566B,
        "Click inside or press a key to try input.");
    merlin_gui_fill_rect(24, 158, 190, 42, 0xBF600C);
    merlin_gui_draw_text(48, 172, 0xFFFFFF, "Merlin GUI SDK");
    merlin_gui_draw_text(24, 224, 0x46566B, "Press Q or Esc to close.");
    merlin_gui_present();

    /* The SDK writes an eight-word event record. Locals are laid out down
       the stack, so event_type is deliberately the last declared word. */
    while (1) {
        if (merlin_window_wait_event(&event_type) < 0) {
            return 1;
        }
        if (event_type == 1 &&
            (event_key == 27 || event_key == 'q' || event_key == 'Q')) {
            merlin_window_close();
            return 0;
        }
        if (event_type == 1 || event_type == 4) {
            merlin_gui_fill_rect(24, 204, 390, 22, 0xF2F4F8);
            if (event_type == 4) {
                merlin_gui_draw_text(24, 208, 0x202A38,
                    "Mouse click received.");
            } else {
                merlin_gui_draw_text(24, 208, 0x202A38,
                    "Keyboard input received.");
            }
            merlin_gui_present();
        }
    }
}
