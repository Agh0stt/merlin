#include "merlin.h"

#define PROCESS_SLOTS 32
#define ROOT_ENTRY_CAPACITY 32

static void append_unsigned(char *buffer, int position, unsigned int value)
{
    char digits[12];
    int count = 0;
    int i;
    if (value == 0) { buffer[position++] = '0'; }
    else {
        while (value != 0 && count < (int)sizeof(digits)) {
            digits[count++] = (char)('0' + value % 10u);
            value /= 10u;
        }
        for (i = count - 1; i >= 0; i--) { buffer[position++] = digits[i]; }
    }
    buffer[position] = '\0';
}

static void draw_info(void)
{
    merlin_display_info display;
    merlin_network_info network;
    merlin_file_entry root_entries[ROOT_ENTRY_CAPACITY];
    char line[96];
    int running = 0;
    int slot;
    int root_count;
    int uptime;
    merlin_gui_get_info(&display);
    for (slot = 0; slot < PROCESS_SLOTS; slot++) {
        merlin_process_snapshot snapshot;
        if (merlin_process_info(slot, &snapshot) == 1) { running++; }
    }
    root_count = merlin_fs_list("/", root_entries, ROOT_ENTRY_CAPACITY);
    if (root_count < 0) { root_count = 0; }
    uptime = merlin_uptime_seconds();
    memset(&network, 0, sizeof(network));
    merlin_network_info_get(&network);

    merlin_gui_fill_rect(0, 0, (int)display.width, (int)display.height,
        0xF5F6FA);
    merlin_gui_fill_rect(0, 0, (int)display.width, 48, 0x252B3B);
    merlin_gui_draw_text(18, 13, 0xF2F4FB, "System Information");
    merlin_gui_draw_text(22, 66, MERLIN_GUI_TEXT_PRIMARY, "Operating system");
    merlin_gui_draw_text(244, 66, MERLIN_GUI_TEXT_SECONDARY,
        "MerlinOS  |  Kestrel");
    merlin_gui_draw_text(22, 103, MERLIN_GUI_TEXT_PRIMARY, "Display");
    line[0] = '\0';
    append_unsigned(line, 0, display.width);
    strcpy(line + strlen(line), " x ");
    append_unsigned(line, (int)strlen(line), display.height);
    strcpy(line + strlen(line), "  |  ");
    append_unsigned(line, (int)strlen(line), display.bits_per_pixel);
    strcpy(line + strlen(line), " bpp");
    merlin_gui_draw_text(244, 103, MERLIN_GUI_TEXT_SECONDARY, line);
    merlin_gui_draw_text(22, 140, MERLIN_GUI_TEXT_PRIMARY, "Uptime");
    line[0] = '\0';
    append_unsigned(line, 0, uptime < 0 ? 0u : (unsigned int)uptime);
    strcpy(line + strlen(line), " seconds");
    merlin_gui_draw_text(244, 140, MERLIN_GUI_TEXT_SECONDARY, line);
    merlin_gui_draw_text(22, 177, MERLIN_GUI_TEXT_PRIMARY, "Live processes");
    line[0] = '\0';
    append_unsigned(line, 0, (unsigned int)running);
    merlin_gui_draw_text(244, 177, MERLIN_GUI_TEXT_SECONDARY, line);
    merlin_gui_draw_text(22, 214, MERLIN_GUI_TEXT_PRIMARY,
        "Root filesystem entries");
    line[0] = '\0';
    append_unsigned(line, 0, (unsigned int)root_count);
    merlin_gui_draw_text(244, 214, MERLIN_GUI_TEXT_SECONDARY, line);
    merlin_gui_draw_text(22, 251, MERLIN_GUI_TEXT_PRIMARY, "Network adapter");
    merlin_gui_draw_text(244, 251, MERLIN_GUI_TEXT_SECONDARY,
        network.adapter_ready ? "RTL8139 ready" : "Not detected");
    merlin_gui_draw_text(22, 288, MERLIN_GUI_TEXT_PRIMARY, "IPv4");
    if (network.configured) {
        line[0] = '\0';
        append_unsigned(line, 0, (unsigned int)network.ipv4[0]);
        strcpy(line + strlen(line), ".");
        append_unsigned(line, (int)strlen(line), (unsigned int)network.ipv4[1]);
        strcpy(line + strlen(line), ".");
        append_unsigned(line, (int)strlen(line), (unsigned int)network.ipv4[2]);
        strcpy(line + strlen(line), ".");
        append_unsigned(line, (int)strlen(line), (unsigned int)network.ipv4[3]);
    } else { strcpy(line, "Not configured"); }
    merlin_gui_draw_text(244, 288, MERLIN_GUI_TEXT_SECONDARY, line);
    merlin_gui_draw_text(22, (int)display.height - 27,
        MERLIN_GUI_TEXT_MUTED, "Live values  |  press R to refresh");
    merlin_gui_present();
}

int main(void)
{
    merlin_window_event event;
    if (merlin_window_open("Merlin System Info", 560, 380) < 0) {
        puts("System Information could not create a window.");
        return 1;
    }
    draw_info();
    for (;;) {
        int result = merlin_window_wait_event(&event);
        if (result < 0) { return 1; }
        if (event.type == MERLIN_EVENT_KEY_DOWN) {
            if (event.key == 27) { return 0; }
            if (event.key == 'r' || event.key == 'R') { draw_info(); }
        } else if (event.type == MERLIN_EVENT_MOUSE_DOWN) {
            draw_info();
        } else if (event.type == MERLIN_EVENT_RESIZE) {
            draw_info();
        }
    }
}
