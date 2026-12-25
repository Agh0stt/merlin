#include "merlin.h"
#include "trash_api.h"

#define TRASH_ROWS 9

static merlin_trash_entry g_entries[MERLIN_TRASH_CAPACITY];
static int g_count;
static int g_selected = -1;
static int g_scroll;
static int g_confirm_action;
static char g_status[88] = "Deleted items are kept for seven days";

static void set_status(const char *text)
{
    strncpy(g_status, text, sizeof(g_status) - 1);
    g_status[sizeof(g_status) - 1] = '\0';
}

static void refresh_trash(void)
{
    g_count = merlin_trash_list(g_entries, MERLIN_TRASH_CAPACITY);
    if (g_count < 0) {
        g_count = 0;
        set_status("Trash could not read the disk or real-time clock");
    } else if (g_count == 0) {
        g_selected = -1;
        g_scroll = 0;
        set_status("Trash is empty");
    } else {
        if (g_selected >= g_count) { g_selected = g_count - 1; }
        if (g_selected < 0) { g_selected = 0; }
        if (g_selected < g_scroll) { g_scroll = g_selected; }
        if (g_selected >= g_scroll + TRASH_ROWS) {
            g_scroll = g_selected - TRASH_ROWS + 1;
        }
    }
}

static void draw_button(int x, int y, int width, const char *label,
    int selected)
{
    int label_width = (int)strlen(label) * 8;
    unsigned int face = selected ? 0xD6E3F5 : 0xE2E4EA;
    merlin_gui_fill_rect(x, y, width, 34, face);
    merlin_gui_fill_rect(x, y, width, 1, 0xFFFFFF);
    merlin_gui_fill_rect(x, y, 1, 34, 0xFFFFFF);
    merlin_gui_fill_rect(x + 1, y + 32, width - 2, 1, 0x808080);
    merlin_gui_fill_rect(x + width - 1, y + 1, 1, 32, 0x808080);
    merlin_gui_draw_text(x + (width - label_width) / 2, y + 9,
        MERLIN_GUI_TEXT_PRIMARY, label);
}

static const char *display_name(const char *path)
{
    const char *name = path;
    unsigned int i;
    for (i = 0; path[i] != '\0'; i++) {
        if (path[i] == '/') { name = path + i + 1; }
    }
    return name;
}

static int days_left(const merlin_trash_entry *entry,
    const merlin_clock_time *now)
{
    int days = now->days_since_epoch - (int)entry->days_since_epoch;
    int total = 7 - days;
    if (now->seconds_today < (int)entry->seconds_today) { total++; }
    if (total < 0) { return 0; }
    if (total > 7) { return 7; }
    return total;
}

static void draw_trash(void)
{
    merlin_display_info display;
    merlin_clock_time now;
    int have_clock;
    int row;
    merlin_gui_get_info(&display);
    have_clock = merlin_clock_get(&now) == 0;
    merlin_gui_fill_rect(0, 0, (int)display.width, (int)display.height,
        0xF5F6FA);
    merlin_gui_fill_rect(0, 0, (int)display.width, 48, 0x252B3B);
    merlin_gui_draw_text(16, 13, 0xF2F4FB, "Trash");
    merlin_gui_draw_text(18, 59, MERLIN_GUI_TEXT_SECONDARY,
        "Items are automatically removed after 7 days");

    draw_button(18, 82, 112, "Restore", 0);
    draw_button(140, 82, 176, "Delete permanently", g_confirm_action == 1);
    draw_button(326, 82, 132, "Empty trash", g_confirm_action == 2);
    merlin_gui_fill_rect(14, 126, (int)display.width - 28, 1, 0xD8DCE5);

    if (g_count == 0) {
        merlin_gui_draw_text(24, 149, MERLIN_GUI_TEXT_SECONDARY,
            "Nothing here. Deleted files will appear in Trash.");
    }
    for (row = 0; row < TRASH_ROWS && row < g_count; row++) {
        int item = g_scroll + row;
        int y = 134 + row * 25;
        if (item >= g_count) { break; }
        if (item == g_selected) {
            merlin_gui_fill_rect(14, y, (int)display.width - 28, 24,
                0xDDE8F7);
        }
        merlin_gui_draw_text(22, y + 4, MERLIN_GUI_TEXT_PRIMARY,
            display_name(g_entries[item].original_path));
        if (have_clock) {
            char expiry[24] = "Expires in ";
            int days = days_left(&g_entries[item], &now);
            unsigned int digit_count = 1;
            if (days >= 10) { expiry[11] = (char)('0' + days / 10); digit_count++; }
            expiry[11 + digit_count - 1] = (char)('0' + days % 10);
            expiry[11 + digit_count] = 'd';
            expiry[12 + digit_count] = '\0';
            merlin_gui_draw_text((int)display.width - 134, y + 4,
                MERLIN_GUI_TEXT_SECONDARY, expiry);
        }
    }
    merlin_gui_fill_rect(0, (int)display.height - 34,
        (int)display.width, 34, 0xE8EAF1);
    merlin_gui_draw_text(18, (int)display.height - 27,
        MERLIN_GUI_TEXT_SECONDARY, g_status);
    merlin_gui_present();
}

static void restore_selected(void)
{
    int result;
    if (g_selected < 0 || g_selected >= g_count) {
        set_status("Select an item to restore");
        return;
    }
    result = merlin_trash_restore(g_entries[g_selected].id);
    if (result == 1) { set_status("Item restored to its original folder"); }
    else if (result == -2) { set_status("A file with that name already exists"); }
    else { set_status("Restore failed; the item remains in Trash"); }
    g_confirm_action = 0;
    refresh_trash();
}

static void delete_selected(void)
{
    if (g_selected < 0 || g_selected >= g_count) {
        set_status("Select an item first");
        return;
    }
    if (g_confirm_action != 1) {
        g_confirm_action = 1;
        set_status("Click Delete permanently again to confirm");
        return;
    }
    if (merlin_trash_delete(g_entries[g_selected].id) == 1) {
        set_status("Item deleted permanently");
    } else {
        set_status("Could not permanently delete the item");
    }
    g_confirm_action = 0;
    refresh_trash();
}

static void empty_trash(void)
{
    int removed;
    if (g_count == 0) { set_status("Trash is already empty"); return; }
    if (g_confirm_action != 2) {
        g_confirm_action = 2;
        set_status("Click Empty trash again to permanently delete everything");
        return;
    }
    removed = merlin_trash_empty();
    g_confirm_action = 0;
    if (removed >= 0) { set_status("Trash emptied permanently"); }
    else { set_status("Could not empty Trash"); }
    refresh_trash();
}

static void handle_click(int x, int y)
{
    if (y >= 82 && y < 116) {
        if (x >= 18 && x < 130) { restore_selected(); }
        else if (x >= 140 && x < 316) { delete_selected(); }
        else if (x >= 326 && x < 458) { empty_trash(); }
        else { g_confirm_action = 0; }
    } else if (y >= 134 && y < 134 + TRASH_ROWS * 25) {
        int item = g_scroll + (y - 134) / 25;
        if (item < g_count) { g_selected = item; }
        g_confirm_action = 0;
    } else {
        g_confirm_action = 0;
    }
}

int main(int argc, char **argv)
{
    merlin_window_event event;
    if (argc > 1 && argv[1] != 0 && strcmp(argv[1], "--service") == 0) {
        for (;;) {
            merlin_trash_reap();
            merlin_sleep_ms(60000);
        }
    }
    if (merlin_window_open("Merlin Trash", 560, 410) < 0) {
        puts("Trash could not create a window.");
        return 1;
    }
    refresh_trash();
    draw_trash();
    for (;;) {
        int result = merlin_window_wait_event(&event);
        if (result < 0) { return 1; }
        if (event.type == MERLIN_EVENT_KEY_DOWN) {
            if (event.key == 27) { return 0; }
            if ((event.scancode == 0xE048 || event.key == 'k' || event.key == 'K') &&
                g_selected > 0) { g_selected--; g_confirm_action = 0; }
            else if ((event.scancode == 0xE050 || event.key == 'j' || event.key == 'J') &&
                g_selected + 1 < g_count) { g_selected++; g_confirm_action = 0; }
            else if (event.key == 'r' || event.key == 'R' || event.key == 13) {
                restore_selected();
            } else if (event.key == 'd' || event.key == 'D') {
                delete_selected();
            } else if (event.key == 'e' || event.key == 'E') { empty_trash(); }
            if (g_selected >= 0 && g_selected < g_count) {
                if (g_selected < g_scroll) { g_scroll = g_selected; }
                if (g_selected >= g_scroll + TRASH_ROWS) {
                    g_scroll = g_selected - TRASH_ROWS + 1;
                }
            }
            draw_trash();
        } else if (event.type == MERLIN_EVENT_MOUSE_DOWN) {
            handle_click(event.x, event.y);
            draw_trash();
        } else if (event.type == MERLIN_EVENT_RESIZE) {
            draw_trash();
        }
    }
}
