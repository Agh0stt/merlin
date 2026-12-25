#include "merlin.h"

static merlin_network_info g_info;
static merlin_ping_result g_ping;
static char g_status[72] = "Network status ready";

static void set_status(const char *text)
{
    strncpy(g_status, text, sizeof(g_status) - 1);
    g_status[sizeof(g_status) - 1] = '\0';
}

static int append_number(char *buffer, int position, unsigned int value)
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
    return position;
}

static void append_ip(char *buffer, int position, const int address[4])
{
    int i;
    for (i = 0; i < 4; i++) {
        position = append_number(buffer, position, (unsigned int)address[i]);
        if (i != 3) { buffer[position++] = '.'; buffer[position] = '\0'; }
    }
}

static void refresh_info(void)
{
    if (merlin_network_info_get(&g_info) != 0) {
        memset(&g_info, 0, sizeof(g_info));
        set_status("Could not read network status");
    }
}

static void draw_button(int x, int y, int width, const char *label)
{
    int label_width = (int)strlen(label) * 8;
    merlin_gui_fill_rect(x, y, width, 38, 0xE2E4EA);
    merlin_gui_fill_rect(x, y, width, 1, 0xFFFFFF);
    merlin_gui_fill_rect(x, y, 1, 38, 0xFFFFFF);
    merlin_gui_fill_rect(x + 1, y + 36, width - 2, 1, 0x808080);
    merlin_gui_fill_rect(x + width - 1, y + 1, 1, 36, 0x808080);
    merlin_gui_draw_text(x + (width - label_width) / 2, y + 11,
        MERLIN_GUI_TEXT_PRIMARY, label);
}

static void draw_network(void)
{
    merlin_display_info display;
    char value[64];
    int i;
    merlin_gui_get_info(&display);
    refresh_info();
    merlin_gui_fill_rect(0, 0, (int)display.width, (int)display.height,
        0xF5F6FA);
    merlin_gui_fill_rect(0, 0, (int)display.width, 48, 0x252B3B);
    merlin_gui_draw_text(18, 13, 0xF2F4FB, "Network");
    merlin_gui_draw_text(20, 68, MERLIN_GUI_TEXT_PRIMARY, "Adapter");
    merlin_gui_draw_text(190, 68, MERLIN_GUI_TEXT_SECONDARY,
        g_info.adapter_ready ? "RTL8139 ready" : "No supported adapter");
    merlin_gui_draw_text(20, 104, MERLIN_GUI_TEXT_PRIMARY, "IPv4 address");
    value[0] = '\0';
    if (g_info.configured) { append_ip(value, 0, g_info.ipv4); }
    else { strcpy(value, "Not configured"); }
    merlin_gui_draw_text(190, 104, MERLIN_GUI_TEXT_SECONDARY, value);
    merlin_gui_draw_text(20, 140, MERLIN_GUI_TEXT_PRIMARY, "Subnet mask");
    value[0] = '\0';
    append_ip(value, 0, g_info.netmask);
    merlin_gui_draw_text(190, 140, MERLIN_GUI_TEXT_SECONDARY, value);
    merlin_gui_draw_text(20, 176, MERLIN_GUI_TEXT_PRIMARY, "Gateway");
    value[0] = '\0';
    append_ip(value, 0, g_info.gateway);
    merlin_gui_draw_text(190, 176, MERLIN_GUI_TEXT_SECONDARY, value);
    merlin_gui_draw_text(20, 212, MERLIN_GUI_TEXT_PRIMARY, "MAC address");
    value[0] = '\0';
    for (i = 0; i < 6; i++) {
        int pos = (int)strlen(value);
        if (g_info.mac[i] < 16) { value[pos++] = '0'; }
        pos = append_number(value, pos, (unsigned int)g_info.mac[i]);
        if (i != 5) { value[pos++] = ':'; value[pos] = '\0'; }
    }
    merlin_gui_draw_text(190, 212, MERLIN_GUI_TEXT_SECONDARY, value);
    draw_button(20, 272, 170, "Get address (DHCP)");
    draw_button(204, 272, 170, "Ping 8.8.8.8");
    merlin_gui_draw_text(20, (int)display.height - 27,
        MERLIN_GUI_TEXT_SECONDARY, g_status);
    merlin_gui_present();
}

static void request_dhcp(void)
{
    int result = merlin_network_dhcp();
    if (result == 1) { set_status("DHCP lease acquired"); }
    else if (!g_info.adapter_ready) { set_status("No network adapter detected"); }
    else { set_status("No DHCP response; check QEMU network settings"); }
}

static void ping_gateway(void)
{
    int result = merlin_network_ping("8.8.8.8", &g_ping);
    if (result == 1) {
        char message[72] = "Reply: ";
        int pos = (int)strlen(message);
        pos = append_number(message, pos, g_ping.bytes);
        strcpy(message + pos, " bytes, ");
        pos += 8;
        pos = append_number(message, pos, g_ping.time_ms);
        strcpy(message + pos, " ms");
        set_status(message);
    } else if (result == 0) { set_status("Ping timed out"); }
    else if (result == -2) { set_status("Invalid IPv4 address"); }
    else { set_status("Ping failed; acquire a DHCP lease first"); }
}

int main(void)
{
    merlin_window_event event;
    if (merlin_window_open("Merlin Network", 520, 380) < 0) {
        puts("Network app could not create a window.");
        return 1;
    }
    refresh_info();
    draw_network();
    for (;;) {
        int result = merlin_window_wait_event(&event);
        if (result < 0) { return 1; }
        if (event.type == MERLIN_EVENT_KEY_DOWN) {
            if (event.key == 27) { return 0; }
            if (event.key == 'd' || event.key == 'D') { request_dhcp(); }
            else if (event.key == 'p' || event.key == 'P') { ping_gateway(); }
            draw_network();
        } else if (event.type == MERLIN_EVENT_MOUSE_DOWN) {
            if (event.y >= 272 && event.y < 310 &&
                event.x >= 20 && event.x < 190) { request_dhcp(); }
            else if (event.y >= 272 && event.y < 310 &&
                event.x >= 204 && event.x < 374) { ping_gateway(); }
            draw_network();
        } else if (event.type == MERLIN_EVENT_RESIZE) {
            draw_network();
        }
    }
}
