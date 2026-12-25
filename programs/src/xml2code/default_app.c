/* Example companion for: xml2code demo.xml -o demo */
#include "demo_ui.h"

void on_hello_click(void)
{
    demo_ui_set_status("Hello from the generated button callback!");
}

void on_name_change(void)
{
    /* Read the current value with demo_ui_get_name() if needed. */
}

int main(void)
{
    return demo_ui_run();
}
