#include "merlin.h"

#define APP_CAPACITY 64
#define APP_VISIBLE_ROWS 10

static merlin_file_entry g_apps[APP_CAPACITY];
static NewButton g_run_button;
static NewButton g_setup_button;
static NewButton g_remove_button;
static NewButton g_refresh_button;
static int g_app_count;
static int g_selected;
static int g_scroll;
static int g_remove_armed;
static int g_width;
static int g_height;
static char g_status[96];

static void set_status(const char *message)
{
    unsigned int length = strlen(message);
    if (length >= sizeof(g_status)) { length = sizeof(g_status) - 1; }
    memcpy(g_status, message, length);
    g_status[length] = '\0';
}

static int has_suffix(const char *name, const char *suffix)
{
    unsigned int name_length = strlen(name);
    unsigned int suffix_length = strlen(suffix);
    if (name_length < suffix_length) { return 0; }
    return strcmp(name + name_length - suffix_length, suffix) == 0;
}

static void refresh_apps(void)
{
    merlin_file_entry entries[APP_CAPACITY];
    int count = merlin_fs_list("/bin", entries, APP_CAPACITY);
    int i;
    g_app_count = 0;
    g_remove_armed = 0;
    if (count < 0) {
        set_status("Could not read /bin. Check that the filesystem is mounted.");
        return;
    }
    if (count > APP_CAPACITY) { count = APP_CAPACITY; }
    for (i = 0; i < count; i++) {
        if ((entries[i].flags & MERLIN_FILE_DIRECTORY) != 0) { continue; }
        if (!has_suffix(entries[i].name, ".xf") &&
            !has_suffix(entries[i].name, ".xins")) { continue; }
        g_apps[g_app_count++] = entries[i];
    }
    if (g_app_count == 0) { g_selected = -1; g_scroll = 0; }
    else {
        if (g_selected < 0) { g_selected = 0; }
        if (g_selected >= g_app_count) { g_selected = g_app_count - 1; }
        if (g_selected < g_scroll) { g_scroll = g_selected; }
        if (g_selected >= g_scroll + APP_VISIBLE_ROWS) {
            g_scroll = g_selected - APP_VISIBLE_ROWS + 1;
        }
    }
    set_status("Select an app, then choose Run or Setup.");
}

static int make_path(int index, char *path, unsigned int capacity)
{
    unsigned int name_length;
    if (index < 0 || index >= g_app_count || path == 0 || capacity < 7) {
        return -1;
    }
    name_length = strlen(g_apps[index].name);
    if (name_length == 0 || name_length + 5 > 31 || name_length + 6 > capacity) {
        return -1;
    }
    memcpy(path, "/bin/", 5);
    memcpy(path + 5, g_apps[index].name, name_length + 1);
    return 0;
}

static int is_protected_app(const char *name)
{
    static const char *protected_names[] = {
        "appmanager.xf", "fileman.xf", "notepad.xf", "processes.xf",
        "trash.xf", "settings.xf", "network.xf", "sysinfo.xf",
        "calculator.xf", "hello.xf", "hello_c.xf", "hello_dl.xf",
        "hello_auto.xf", "hello_falcon.xf"
    };
    unsigned int i;
    for (i = 0; i < sizeof(protected_names) / sizeof(protected_names[0]); i++) {
        if (strcmp(name, protected_names[i]) == 0) { return 1; }
    }
    return 0;
}

static void launch_selected(int setup_only)
{
    char path[32];
    int installer;
    if (g_selected < 0 || make_path(g_selected, path, sizeof(path)) < 0) {
        set_status("Select a valid application first.");
        return;
    }
    installer = has_suffix(g_apps[g_selected].name, ".xins");
    if (setup_only && !installer) {
        set_status("Setup applies to .xins installer packages.");
        return;
    }
    if (merlin_spawn(path, 0) < 1) {
        set_status("Could not start the selected program.");
        return;
    }
    set_status(installer ? "Started the installer wizard." :
        "Started the selected application.");
}

static void remove_selected(void)
{
    char path[32];
    if (g_selected < 0 || make_path(g_selected, path, sizeof(path)) < 0) {
        set_status("Select a package first.");
        return;
    }
    if (is_protected_app(g_apps[g_selected].name)) {
        set_status("This built-in Merlin app is protected.");
        g_remove_armed = 0;
        return;
    }
    if (!g_remove_armed) {
        g_remove_armed = 1;
        set_status("Click Remove again to permanently uninstall this package.");
        return;
    }
    if (merlin_fs_remove(path, 0) != 1) {
        set_status("Could not remove the selected package.");
        g_remove_armed = 0;
        return;
    }
    set_status("Package uninstalled.");
    refresh_apps();
}

static void place_buttons(void)
{
    int y = g_height - 52;
    int width = 96;
    g_run_button.x = 18; g_run_button.y = y;
    g_run_button.width = width; g_run_button.height = 34;
    g_setup_button.x = 122; g_setup_button.y = y;
    g_setup_button.width = width; g_setup_button.height = 34;
    g_remove_button.x = 226; g_remove_button.y = y;
    g_remove_button.width = width; g_remove_button.height = 34;
    g_refresh_button.x = 330; g_refresh_button.y = y;
    g_refresh_button.width = width; g_refresh_button.height = 34;
}

static void draw_manager(void)
{
    int row;
    merlin_gui_fill_rect(0, 0, g_width, g_height, 0xF4F6FA);
    merlin_gui_fill_rect(0, 0, g_width, 50, 0x26324A);
    merlin_gui_draw_text(18, 17, 0xFFFFFF, "Installed applications");
    merlin_gui_draw_text(22, 64, 0x505B6D,
        "Applications in /bin  |  .xins files open setup wizards");
    merlin_gui_fill_rect(18, 88, g_width - 36, 1, 0xB7BECA);
    for (row = 0; row < APP_VISIBLE_ROWS; row++) {
        int index = g_scroll + row;
        int y = 98 + row * 27;
        if (index >= g_app_count) { break; }
        if (index == g_selected) {
            merlin_gui_fill_rect(20, y, g_width - 40, 25, 0xD8E6F9);
        }
        if (has_suffix(g_apps[index].name, ".xins")) {
            merlin_gui_fill_rect(28, y + 6, 12, 12, 0xE58B32);
            merlin_gui_draw_line(30, y + 9, 37, y + 9, 0xFFFFFF);
            merlin_gui_draw_line(30, y + 12, 37, y + 12, 0xFFFFFF);
        } else {
            merlin_gui_fill_rect(28, y + 6, 12, 12, 0x000080);
            merlin_gui_draw_line(31, y + 10, 38, y + 10, 0xFFFFFF);
            merlin_gui_draw_line(31, y + 13, 36, y + 13, 0x60D8E8);
        }
        merlin_gui_draw_text(50, y + 5, 0x202938, g_apps[index].name);
        merlin_gui_draw_text(g_width - 130, y + 5, 0x667085,
            has_suffix(g_apps[index].name, ".xins") ? "Installer" : "Program");
    }
    if (g_app_count == 0) {
        merlin_gui_draw_text(24, 112, 0x667085,
            "No .xf programs or .xins installers were found in /bin.");
    }
    merlin_gui_fill_rect(18, g_height - 72, g_width - 36, 1, 0xB7BECA);
    if (g_status[0] != '\0') {
        merlin_gui_draw_text(20, g_height - 68, 0x4B5563, g_status);
    }
    g_run_button.label = "Run";
    g_setup_button.label = "Setup";
    g_remove_button.label = g_remove_armed ? "Confirm" : "Remove";
    g_refresh_button.label = "Refresh";
    merlin_gui_new_button(&g_run_button);
    merlin_gui_new_button(&g_setup_button);
    merlin_gui_new_button(&g_remove_button);
    merlin_gui_new_button(&g_refresh_button);
    merlin_gui_present();
}

int main(void)
{
    merlin_display_info display;
    merlin_window_event event;
    if (merlin_window_open("Merlin App Manager", 680, 420) < 0 ||
        merlin_gui_get_info(&display) < 0) {
        puts("Could not open the App Manager window.");
        return 1;
    }
    g_width = (int)display.width;
    g_height = (int)display.height;
    g_selected = 0;
    merlin_gui_button_init(&g_run_button, 18, 0, 96, 34, "Run", 0);
    merlin_gui_button_init(&g_setup_button, 122, 0, 96, 34, "Setup", 0);
    merlin_gui_button_init(&g_remove_button, 226, 0, 96, 34, "Remove", 0);
    merlin_gui_button_init(&g_refresh_button, 330, 0, 96, 34, "Refresh", 0);
    place_buttons();
    refresh_apps();
    draw_manager();

    for (;;) {
        int result = merlin_window_wait_event(&event);
        int changed = 0;
        if (result < 0) { return 1; }
        if (event.type == MERLIN_EVENT_RESIZE) {
            if (event.x < 460 || event.y < 280) { continue; }
            g_width = event.x;
            g_height = event.y;
            place_buttons();
            changed = 1;
        } else if (event.type == MERLIN_EVENT_KEY_DOWN) {
            if (event.key == 27 || event.key == 'q' || event.key == 'Q') {
                return 0;
            }
            if (event.scancode == 0x48 && g_selected > 0) {
                g_selected--;
                if (g_selected < g_scroll) { g_scroll = g_selected; }
                g_remove_armed = 0;
                changed = 1;
            } else if (event.scancode == 0x50 &&
                g_selected + 1 < g_app_count) {
                g_selected++;
                if (g_selected >= g_scroll + APP_VISIBLE_ROWS) {
                    g_scroll = g_selected - APP_VISIBLE_ROWS + 1;
                }
                g_remove_armed = 0;
                changed = 1;
            } else if (event.key == 13) {
                launch_selected(g_selected >= 0 &&
                    has_suffix(g_apps[g_selected].name, ".xins"));
                changed = 1;
            } else if (event.scancode == 0x53) {
                remove_selected();
                changed = 1;
            } else if (event.scancode == 0x3F) {
                refresh_apps();
                changed = 1;
            }
        } else if (event.type == MERLIN_EVENT_MOUSE_DOWN ||
            event.type == MERLIN_EVENT_MOUSE_UP ||
            event.type == MERLIN_EVENT_MOUSE_MOVE ||
            event.type == MERLIN_EVENT_BLUR) {
            if (event.type == MERLIN_EVENT_MOUSE_DOWN && event.y >= 98 &&
                event.y < 98 + APP_VISIBLE_ROWS * 27 && event.x >= 20 &&
                event.x < g_width - 20) {
                int row = (event.y - 98) / 27;
                int index = g_scroll + row;
                if (index >= 0 && index < g_app_count) {
                    g_selected = index;
                    g_remove_armed = 0;
                    changed = 1;
                }
            }
            if (merlin_gui_button_event(&g_run_button, &event) == 1) {
                launch_selected(0); changed = 1;
            }
            if (merlin_gui_button_event(&g_setup_button, &event) == 1) {
                launch_selected(1); changed = 1;
            }
            if (merlin_gui_button_event(&g_remove_button, &event) == 1) {
                remove_selected(); changed = 1;
            }
            if (merlin_gui_button_event(&g_refresh_button, &event) == 1) {
                refresh_apps(); changed = 1;
            }
            if (event.type == MERLIN_EVENT_MOUSE_MOVE) { changed = 1; }
        }
        if (changed) { draw_manager(); }
    }
}
