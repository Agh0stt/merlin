/* Example companion for: xml2code -use-direct-gen demo.xml -o demo */
#include "demo_ui.h"

static demoUI *g_ui;

void on_hello_click(void)
{
    if (g_ui != 0) {
        demo_ui_set_status(g_ui, "Hello from the generated callback!");
    }
}

int main(void)
{
    demoUI ui;
    merlin_window_event event;
    int result;
    g_ui = &ui;
    if (merlin_window_open("XML2Code Demo", 640, 420) < 0 ||
        demo_ui_init(&ui) < 0) {
        return 1;
    }
    demo_ui_add_items(&ui, "First item", 1);
    demo_ui_add_items(&ui, "Second item", 2);
    demo_ui_add_theme(&ui, "Classic", 0);
    demo_ui_add_theme(&ui, "Sunset", 1);
    demo_ui_draw(&ui);
    for (;;) {
        result = merlin_window_wait_event(&event);
        if (result < 0) { demo_ui_destroy(&ui); return 1; }
        if (event.type == MERLIN_EVENT_KEY_DOWN &&
            (event.key == 27 || event.key == 'q' || event.key == 'Q')) {
            demo_ui_destroy(&ui);
            merlin_window_close();
            return 0;
        }
        demo_ui_handle_event(&ui, &event);
        demo_ui_draw(&ui);
    }
}
