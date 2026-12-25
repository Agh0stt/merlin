#include "merlin.h"

#define PROCESS_SLOTS 32
#define VISIBLE_ROWS 12

static int g_slots[PROCESS_SLOTS];
static int g_count;
static int g_selected;
static int g_scroll;
static char g_status[80];

static int append_number(char *buffer, int position, int value)
{
    char digits[12];
    int count = 0;
    int i;
    if (value == 0) {
        buffer[position++] = '0';
    } else {
        if (value < 0) {
            buffer[position++] = '-';
            value = -value;
        }
        while (value > 0 && count < (int)sizeof(digits)) {
            digits[count++] = (char)('0' + value % 10);
            value /= 10;
        }
        for (i = count - 1; i >= 0; i--) {
            buffer[position++] = digits[i];
        }
    }
    buffer[position] = '\0';
    return position;
}

static const char *state_name(int state)
{
    if (state == MERLIN_PROCESS_READY) { return "Ready"; }
    if (state == MERLIN_PROCESS_RUNNING) { return "Running"; }
    if (state == MERLIN_PROCESS_BLOCKED_READ) { return "Waiting for input"; }
    if (state == MERLIN_PROCESS_BLOCKED_WAIT) { return "Waiting for child"; }
    if (state == MERLIN_PROCESS_SLEEPING) { return "Sleeping"; }
    if (state == MERLIN_PROCESS_ZOMBIE) { return "Exited"; }
    return "Unknown";
}

static void refresh_processes(void)
{
    int slot;
    g_count = 0;
    for (slot = 0; slot < PROCESS_SLOTS; slot++) {
        merlin_process_snapshot snapshot;
        if (merlin_process_info(slot, &snapshot) == 1) {
            g_slots[g_count++] = slot;
        }
    }
    if (g_count == 0) {
        g_selected = -1;
        g_scroll = 0;
    } else {
        if (g_selected < 0) { g_selected = 0; }
        if (g_selected >= g_count) { g_selected = g_count - 1; }
        if (g_scroll > g_selected) { g_scroll = g_selected; }
        if (g_selected >= g_scroll + VISIBLE_ROWS) {
            g_scroll = g_selected - VISIBLE_ROWS + 1;
        }
    }
}

static void keep_selection_visible(void)
{
    if (g_selected < 0) { return; }
    if (g_selected < g_scroll) { g_scroll = g_selected; }
    if (g_selected >= g_scroll + VISIBLE_ROWS) {
        g_scroll = g_selected - VISIBLE_ROWS + 1;
    }
}

static void draw_processes(void)
{
    merlin_display_info display;
    int row;
    merlin_gui_get_info(&display);
    merlin_gui_fill_rect(0, 0, (int)display.width, (int)display.height,
        0xF5F6FA);
    merlin_gui_fill_rect(0, 0, (int)display.width, 54, 0x252B3B);
    merlin_gui_draw_text(18, 16, 0xF3F5FC, "Processes");
    merlin_gui_draw_text(160, 18, 0xB8C1D4,
        "Live view of MerlinOS tasks");

    merlin_gui_fill_rect(14, 64, (int)display.width - 28, 30, 0xE7EAF1);
    merlin_gui_draw_text(24, 70, MERLIN_GUI_TEXT_SECONDARY, "PID");
    merlin_gui_draw_text(100, 70, MERLIN_GUI_TEXT_SECONDARY, "Process");
    merlin_gui_draw_text(355, 70, MERLIN_GUI_TEXT_SECONDARY, "State");
    merlin_gui_draw_text(520, 70, MERLIN_GUI_TEXT_SECONDARY, "Parent");

    for (row = 0; row < VISIBLE_ROWS; row++) {
        int item = g_scroll + row;
        int y = 98 + row * 25;
        if (item >= g_count) { break; }
        merlin_process_snapshot snapshot;
        char pid_text[20];
        char parent_text[20];
        char name[33];
        int i;
        if (merlin_process_info(g_slots[item], &snapshot) != 1) { continue; }
        if (item == g_selected) {
            merlin_gui_fill_rect(14, y, (int)display.width - 28, 25,
                0xDDE8F7);
        }
        append_number(pid_text, 0, snapshot.pid);
        append_number(parent_text, 0, snapshot.parent_pid);
        for (i = 0; i < 32; i++) {
            name[i] = (char)snapshot.name_cells[i];
            if (name[i] == '\0') { break; }
        }
        name[32] = '\0';
        merlin_gui_draw_text(24, y + 3, MERLIN_GUI_TEXT_PRIMARY, pid_text);
        merlin_gui_draw_text(100, y + 3, MERLIN_GUI_TEXT_PRIMARY, name);
        merlin_gui_draw_text(355, y + 3, MERLIN_GUI_TEXT_SECONDARY,
            state_name(snapshot.state));
        merlin_gui_draw_text(520, y + 3, MERLIN_GUI_TEXT_SECONDARY,
            parent_text);
    }

    merlin_gui_fill_rect(0, (int)display.height - 40,
        (int)display.width, 40, 0xE8EAF1);
    merlin_gui_fill_rect(18, (int)display.height - 34, 98, 28, 0xD9576F);
    merlin_gui_draw_text(42, (int)display.height - 27, 0xFFFFFF,
        "End task");
    merlin_gui_draw_text(136, (int)display.height - 27,
        MERLIN_GUI_TEXT_SECONDARY,
        g_status);
    merlin_gui_present();
}

static void end_selected_process(void)
{
    merlin_process_snapshot snapshot;
    if (g_selected < 0 || g_selected >= g_count ||
        merlin_process_info(g_slots[g_selected], &snapshot) != 1) {
        strcpy(g_status, "Select a process first");
        return;
    }
    if (merlin_process_kill(snapshot.pid) == 0) {
        strcpy(g_status, "End signal sent");
    } else {
        strcpy(g_status, "Cannot end this process");
    }
    merlin_sleep_ms(50);
    refresh_processes();
}

int main(void)
{
    merlin_window_event event;
    int handle = merlin_window_open("Merlin Processes", 650, 460);
    unsigned int refresh_ms = 0;
    if (handle < 0) {
        puts("Processes could not create a window.");
        return 1;
    }
    g_selected = 0;
    g_scroll = 0;
    strcpy(g_status, "Select a task and choose End task");
    refresh_processes();
    draw_processes();
    for (;;) {
        int result = merlin_window_poll_event(&event);
        if (result < 0) { return 1; }
        if (result == 0) {
            merlin_sleep_ms(100);
            refresh_ms += 100;
            if (refresh_ms >= 1000) {
                refresh_ms = 0;
                refresh_processes();
                draw_processes();
            }
            continue;
        }
        if (event.type == MERLIN_EVENT_KEY_DOWN) {
            if (event.key == 27) { return 0; }
            if (event.scancode == 0xE048 && g_selected > 0) { g_selected--; }
            if (event.scancode == 0xE050 && g_selected + 1 < g_count) { g_selected++; }
            keep_selection_visible();
            if (event.scancode == 0x53 || event.key == 127) {
                end_selected_process();
            }
        } else if (event.type == MERLIN_EVENT_MOUSE_DOWN) {
            if (event.y >= 98 && event.y < 98 + VISIBLE_ROWS * 25) {
                int row = (event.y - 98) / 25;
                int item = g_scroll + row;
                if (item < g_count) { g_selected = item; }
            } else if (event.y >= 0) {
                merlin_display_info display;
                merlin_gui_get_info(&display);
                if (event.y >= (int)display.height - 40 &&
                    event.x >= 18 && event.x < 116) {
                    end_selected_process();
                }
            }
        } else if (event.type == MERLIN_EVENT_RESIZE) {
            refresh_processes();
        }
        draw_processes();
    }
}
