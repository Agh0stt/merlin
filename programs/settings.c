#include "merlin.h"

#define HOME_ENTRY_CAPACITY 32
#define WALLPAPER_ROWS 8

static merlin_file_entry g_entries[HOME_ENTRY_CAPACITY];
static int g_count;
static int g_selected = -1;
static int g_theme;
static int g_scroll;
static char g_status[72] = "Choose an appearance or wallpaper";

static void set_status(const char *text)
{
    strncpy(g_status, text, sizeof(g_status) - 1);
    g_status[sizeof(g_status) - 1] = '\0';
}

static int is_png(const char *name)
{
    unsigned int length = strlen(name);
    return length >= 4 && name[length - 4] == '.' &&
        name[length - 3] == 'p' && name[length - 2] == 'n' &&
        name[length - 1] == 'g';
}

static void load_theme(void)
{
    char config[128];
    int size = merlin_fs_read("/etc/desktop.cfg", config, sizeof(config) - 1);
    int i;
    g_theme = 0;
    if (size < 0) { return; }
    config[size] = '\0';
    for (i = 0; i + 6 < size; i++) {
        if (config[i] == 't' && config[i + 1] == 'h' &&
            config[i + 2] == 'e' && config[i + 3] == 'm' &&
            config[i + 4] == 'e' && config[i + 5] == '=' &&
            (config[i + 6] == '0' || config[i + 6] == '1')) {
            g_theme = config[i + 6] - '0';
            return;
        }
    }
}

static void refresh_home(void)
{
    int count = merlin_fs_list("/home", g_entries, HOME_ENTRY_CAPACITY);
    int i;
    g_count = count < 0 ? 0 : count;
    if (g_count > HOME_ENTRY_CAPACITY) { g_count = HOME_ENTRY_CAPACITY; }
    g_selected = -1;
    for (i = 0; i < g_count; i++) {
        if (is_png(g_entries[i].name) &&
            (g_entries[i].flags & MERLIN_FILE_DIRECTORY) == 0) {
            g_selected = i;
            break;
        }
    }
    g_scroll = 0;
}

static int selected_png_path(char *path)
{
    unsigned int name_length;
    unsigned int i;
    if (g_selected < 0 || g_selected >= g_count ||
        !is_png(g_entries[g_selected].name)) { return 0; }
    name_length = strlen(g_entries[g_selected].name);
    if (name_length + 6 > 31) { return 0; }
    strcpy(path, "/home/");
    for (i = 0; i <= name_length; i++) {
        path[6 + i] = g_entries[g_selected].name[i];
    }
    return 1;
}

static void draw_button(int x, int y, int width, const char *label,
    int active)
{
    int label_width = (int)strlen(label) * 8;
    unsigned int face = active ? 0xD6E3F5 : 0xE2E4EA;
    merlin_gui_fill_rect(x, y, width, 34, face);
    merlin_gui_fill_rect(x, y, width, 1, 0xFFFFFF);
    merlin_gui_fill_rect(x, y, 1, 34, 0xFFFFFF);
    merlin_gui_fill_rect(x + 1, y + 32, width - 2, 1, 0x808080);
    merlin_gui_fill_rect(x + width - 1, y + 1, 1, 32, 0x808080);
    merlin_gui_draw_text(x + (width - label_width) / 2, y + 9,
        MERLIN_GUI_TEXT_PRIMARY, label);
}

static void draw_settings(void)
{
    merlin_display_info display;
    int row;
    merlin_gui_get_info(&display);
    merlin_gui_fill_rect(0, 0, (int)display.width, (int)display.height,
        0xF5F6FA);
    merlin_gui_fill_rect(0, 0, (int)display.width, 48, 0x252B3B);
    merlin_gui_draw_text(18, 13, 0xF2F4FB, "Settings");
    merlin_gui_draw_text(18, 61, MERLIN_GUI_TEXT_PRIMARY, "Appearance");
    draw_button(18, 84, 150, "Classic", g_theme == 0);
    draw_button(178, 84, 150, "Sunset", g_theme == 1);
    merlin_gui_draw_text(18, 132, MERLIN_GUI_TEXT_PRIMARY,
        "Desktop wallpaper  |  /home PNG files");
    merlin_gui_fill_rect(18, 158, (int)display.width - 36, 1, 0xC8CDD7);
    for (row = 0; row < WALLPAPER_ROWS; row++) {
        int item = g_scroll + row;
        int y = 168 + row * 25;
        if (item >= g_count) { break; }
        if (item == g_selected) {
            merlin_gui_fill_rect(18, y, (int)display.width - 36, 24,
                0xD6E3F5);
        }
        if (is_png(g_entries[item].name) &&
            (g_entries[item].flags & MERLIN_FILE_DIRECTORY) == 0) {
            merlin_gui_draw_text(26, y + 4,
                MERLIN_GUI_TEXT_PRIMARY, g_entries[item].name);
        }
    }
    draw_button((int)display.width - 174, (int)display.height - 48,
        156, "Apply wallpaper", 0);
    merlin_gui_draw_text(18, (int)display.height - 27,
        MERLIN_GUI_TEXT_SECONDARY, g_status);
    merlin_gui_present();
}

static void apply_theme(int theme)
{
    if (merlin_desktop_set_theme(theme) == 0) {
        g_theme = theme;
        set_status(theme == 0 ? "Classic theme applied and saved" :
            "Sunset theme applied and saved");
    } else {
        set_status("Could not change the desktop theme");
    }
}

static void apply_wallpaper(void)
{
    char path[32];
    if (!selected_png_path(path)) {
        set_status("Select a PNG with a path that fits in MerlinFS");
    } else if (merlin_desktop_set_wallpaper(path) == 0) {
        set_status("Wallpaper applied and saved");
    } else {
        set_status("Could not apply this PNG wallpaper");
    }
}

static void handle_click(int x, int y)
{
    if (y >= 84 && y < 118 && x >= 18 && x < 168) {
        apply_theme(0);
    } else if (y >= 84 && y < 118 && x >= 178 && x < 328) {
        apply_theme(1);
    } else if (y >= 168 && y < 168 + WALLPAPER_ROWS * 25) {
        int item = g_scroll + (y - 168) / 25;
        if (item < g_count && is_png(g_entries[item].name)) {
            g_selected = item;
            set_status("Selected wallpaper");
        }
    } else if (y >= 0 && x >= 0) {
        merlin_display_info display;
        merlin_gui_get_info(&display);
        if (x >= (int)display.width - 174 &&
            y >= (int)display.height - 48) { apply_wallpaper(); }
    }
}

int main(void)
{
    merlin_window_event event;
    load_theme();
    refresh_home();
    if (merlin_window_open("Merlin Settings", 620, 420) < 0) {
        puts("Settings could not create a window.");
        return 1;
    }
    if (g_count == 0) { set_status("No files found in /home yet"); }
    draw_settings();
    for (;;) {
        int result = merlin_window_wait_event(&event);
        if (result < 0) { return 1; }
        if (event.type == MERLIN_EVENT_KEY_DOWN) {
            if (event.key == 27) { return 0; }
            if (event.key == 'c' || event.key == 'C') { apply_theme(0); }
            else if (event.key == 's' || event.key == 'S') { apply_theme(1); }
            else if (event.key == 13) { apply_wallpaper(); }
            else if (event.key == 'r' || event.key == 'R') {
                refresh_home();
                set_status("Wallpaper list refreshed");
            }
            draw_settings();
        } else if (event.type == MERLIN_EVENT_MOUSE_DOWN) {
            handle_click(event.x, event.y);
            draw_settings();
        } else if (event.type == MERLIN_EVENT_RESIZE) {
            draw_settings();
        }
    }
}
