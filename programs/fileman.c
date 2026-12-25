#include "merlin.h"
#include "trash_api.h"

#define ENTRY_CAPACITY 64
#define VISIBLE_ROWS 10
#define DOUBLE_CLICK_TICKS 40

static merlin_file_entry g_entries[ENTRY_CAPACITY];
static int g_count;
static int g_selected;
static int g_scroll;
static int g_mode;
static int g_last_click_item = -1;
static int g_last_click_ticks;
static char g_directory[32];
static char g_initial_path[32];
static char g_clipboard_path[32];
static int g_clipboard_move;
static char g_status[96];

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
    if (value == 0) {
        buffer[position++] = '0';
    } else {
        while (value > 0 && count < (int)sizeof(digits)) {
            digits[count++] = (char)('0' + value % 10u);
            value /= 10u;
        }
        for (i = count - 1; i >= 0; i--) { buffer[position++] = digits[i]; }
    }
    buffer[position] = '\0';
    return position;
}

static int make_path(const char *name, char *output)
{
    unsigned int directory_length = strlen(g_directory);
    unsigned int name_length = strlen(name);
    unsigned int length = directory_length + name_length +
        (directory_length == 1 ? 0u : 1u);
    unsigned int i;
    if (length >= 32) { return -1; }
    for (i = 0; i < directory_length; i++) { output[i] = g_directory[i]; }
    if (directory_length != 1) { output[i++] = '/'; }
    for (unsigned int j = 0; j < name_length; j++) { output[i++] = name[j]; }
    output[i] = '\0';
    return (int)i;
}

static void refresh_directory(void)
{
    g_count = merlin_fs_list(g_directory, g_entries, ENTRY_CAPACITY);
    if (g_count < 0) {
        g_count = 0;
        set_status("Disk unavailable or directory could not be read");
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

static int entry_is_directory(int index)
{
    return index >= 0 && index < g_count &&
        (g_entries[index].flags & MERLIN_FILE_DIRECTORY) != 0;
}

static int selected_path(char *path)
{
    if (g_selected < 0 || g_selected >= g_count) { return -1; }
    return make_path(g_entries[g_selected].name, path);
}

static int suffix_is(const char *path, const char *suffix)
{
    unsigned int path_length = strlen(path);
    unsigned int suffix_length = strlen(suffix);
    if (path_length < suffix_length) { return 0; }
    return strcmp(path + path_length - suffix_length, suffix) == 0;
}

static void go_up(void)
{
    unsigned int length = strlen(g_directory);
    if (length <= 1) { return; }
    while (length > 1 && g_directory[length - 1] != '/') { length--; }
    if (length > 1) { length--; }
    g_directory[length] = '\0';
    if (length == 0) { strcpy(g_directory, "/"); }
    g_last_click_item = -1;
    g_selected = 0;
    refresh_directory();
}

static void open_selected(void)
{
    char path[32];
    if (g_selected < 0 || selected_path(path) < 0) {
        set_status("Choose an item first");
        return;
    }
    if (entry_is_directory(g_selected)) {
        strcpy(g_directory, path);
        g_selected = 0;
        refresh_directory();
        return;
    }
    if (suffix_is(path, ".xf")) {
        if (merlin_spawn(path, 0) > 0) { set_status("Program launched"); }
        else { set_status("Could not launch this program"); }
    } else if (suffix_is(path, ".png")) {
        if (merlin_spawn("/bin/imageview.xf", path) > 0) {
            set_status("Image opened");
        } else {
            set_status("Could not open the PNG image");
        }
    } else {
        if (merlin_spawn("/bin/notepad.xf", path) > 0) {
            set_status("Text file opened in Notepad");
        } else {
            set_status("Could not open Notepad");
        }
    }
}

static void create_document(void)
{
    char path[32];
    char candidate[16];
    int suffix;
    int created;
    created = 0;
    for (suffix = 0; suffix < 10; suffix++) {
        candidate[0] = 'n'; candidate[1] = 'e'; candidate[2] = 'w';
        if (suffix == 0) {
            strcpy(candidate + 3, ".txt");
        } else {
            candidate[3] = (char)('0' + suffix);
            strcpy(candidate + 4, ".txt");
        }
        if (make_path(candidate, path) < 0) {
            set_status("This folder path is too long");
            return;
        }
        if (merlin_fs_type(path) < 0) {
            created = merlin_fs_write(path, "", 0);
            break;
        }
    }
    if (created > 0) {
        if (merlin_spawn("/bin/notepad.xf", path) > 0) {
            set_status("New document opened");
        } else {
            set_status("Document created; Notepad did not start");
        }
        refresh_directory();
    } else {
        set_status("Could not create new.txt (it may already exist)");
    }
}

static void delete_selected(void)
{
    char path[32];
    if (selected_path(path) < 0) {
        set_status("Choose an item first");
        return;
    }
    if (entry_is_directory(g_selected)) {
        set_status("Trash currently accepts files, not folders");
    } else if (merlin_trash_move(path) > 0) {
        set_status("Moved to Trash; it will auto-delete after 7 days");
        refresh_directory();
    } else {
        set_status("Could not move item to Trash; it remains here");
    }
}

static void create_folder(void)
{
    char path[32];
    char candidate[16];
    int suffix;
    for (suffix = 0; suffix < 10; suffix++) {
        candidate[0] = 'f'; candidate[1] = 'o'; candidate[2] = 'l';
        candidate[3] = 'd'; candidate[4] = 'e'; candidate[5] = 'r';
        if (suffix == 0) {
            candidate[6] = '\0';
        } else {
            candidate[6] = (char)('0' + suffix);
            candidate[7] = '\0';
        }
        if (make_path(candidate, path) < 0) {
            set_status("This folder path is too long");
            return;
        }
        if (merlin_fs_type(path) < 0) {
            if (merlin_fs_mkdir(path) > 0) {
                set_status("Folder created");
                refresh_directory();
            } else {
                set_status("Could not create folder");
            }
            return;
        }
    }
    set_status("folder through folder9 already exist");
}

static void mark_copy_or_move(int move)
{
    if (g_selected < 0 || g_selected >= g_count ||
        entry_is_directory(g_selected) || selected_path(g_clipboard_path) < 0) {
        set_status("Copy and move work with files; select a file first");
        return;
    }
    g_clipboard_move = move;
    set_status(move ? "Move selected: open destination folder and press V" :
        "Copy selected: open destination folder and press V");
}

static void paste_file(void)
{
    char destination[32];
    const char *name;
    unsigned int i;
    int result;
    if (g_clipboard_path[0] == '\0') {
        set_status("Select a file and press C or X first");
        return;
    }
    name = g_clipboard_path;
    for (i = 0; g_clipboard_path[i] != '\0'; i++) {
        if (g_clipboard_path[i] == '/') { name = g_clipboard_path + i + 1; }
    }
    if (make_path(name, destination) < 0) {
        set_status("Destination path is too long");
        return;
    }
    if (strcmp(g_clipboard_path, destination) == 0) {
        set_status("Source and destination are the same file");
        return;
    }
    result = g_clipboard_move ?
        merlin_fs_move(g_clipboard_path, destination) :
        merlin_fs_copy(g_clipboard_path, destination);
    if (result > 0) {
        set_status(g_clipboard_move ? "File moved" : "File copied");
        if (g_clipboard_move) { g_clipboard_path[0] = '\0'; }
        refresh_directory();
    } else {
        set_status("Copy or move failed; destination may exist");
    }
}

static void choose_selected(void)
{
    char path[32];
    int result;
    if (selected_path(path) < 0) {
        set_status("Choose an item first");
        return;
    }
    if (g_mode == 1) {
        result = merlin_desktop_add_icon(path);
        if (result == 0) {
            merlin_window_close();
        } else {
            set_status("Could not create shortcut for this item");
        }
    } else if (g_mode == 2) {
        if (entry_is_directory(g_selected) || !suffix_is(path, ".png")) {
            set_status("Choose a PNG file for the wallpaper");
            return;
        }
        result = merlin_desktop_set_wallpaper(path);
        if (result == 0) {
            merlin_window_close();
        } else {
            set_status("Could not set the PNG wallpaper");
        }
    }
}

static void draw_entry_icon(int x, int y, int index)
{
    if (entry_is_directory(index)) {
        merlin_gui_fill_rect(x + 1, y + 4, 15, 11, 0x725019);
        merlin_gui_fill_rect(x + 3, y + 2, 7, 4, 0x725019);
        merlin_gui_fill_rect(x + 2, y + 5, 13, 8, 0xE4B943);
        merlin_gui_fill_rect(x + 3, y + 6, 11, 1, 0xFFF0A0);
        merlin_gui_fill_rect(x + 3, y + 13, 11, 1, 0xA67D26);
        return;
    }
    merlin_gui_fill_rect(x + 3, y + 1, 12, 15, 0x535965);
    merlin_gui_fill_rect(x + 4, y + 2, 9, 12, 0xFFFFFF);
    merlin_gui_fill_rect(x + 11, y + 2, 2, 2, 0xD5D9E0);
    if (suffix_is(g_entries[index].name, ".png")) {
        merlin_gui_fill_rect(x + 5, y + 7, 7, 5, 0x72BCE4);
        merlin_gui_fill_rect(x + 6, y + 8, 2, 2, 0xFFE36B);
        merlin_gui_fill_rect(x + 5, y + 10, 7, 2, 0x4A9C52);
    } else if (suffix_is(g_entries[index].name, ".xf")) {
        merlin_gui_fill_rect(x + 5, y + 6, 7, 6, 0xD8DCE5);
        merlin_gui_fill_rect(x + 6, y + 7, 2, 1, 0x000080);
        merlin_gui_fill_rect(x + 9, y + 7, 2, 1, 0xC04050);
        merlin_gui_fill_rect(x + 7, y + 9, 3, 1, 0x303030);
    } else {
        merlin_gui_fill_rect(x + 6, y + 7, 6, 1, 0x687386);
        merlin_gui_fill_rect(x + 6, y + 9, 6, 1, 0x687386);
        merlin_gui_fill_rect(x + 6, y + 11, 4, 1, 0x687386);
    }
}

static void activate_selected(void)
{
    if ((g_mode == 1 || g_mode == 2) && !entry_is_directory(g_selected)) {
        choose_selected();
    } else {
        open_selected();
    }
}

static void select_or_activate_entry(int item)
{
    if (item < 0 || item >= g_count) { return; }
    g_selected = item;
    if (item == g_last_click_item && g_last_click_ticks < DOUBLE_CLICK_TICKS) {
        g_last_click_item = -1;
        activate_selected();
    } else if (entry_is_directory(item)) {
        g_last_click_item = item;
        g_last_click_ticks = 0;
    } else {
        g_last_click_item = -1;
    }
}

static void draw_file_manager(void)
{
    merlin_display_info display;
    char row_text[96];
    int row;
    merlin_gui_get_info(&display);
    merlin_gui_fill_rect(0, 0, (int)display.width, (int)display.height,
        0xF5F6FA);
    merlin_gui_fill_rect(0, 0, (int)display.width, 48, 0x252B3B);
    merlin_gui_draw_text(16, 13, 0xF2F4FB,
        g_mode == 1 ? "Choose an item for the desktop" :
        (g_mode == 2 ? "Choose a PNG wallpaper" : "Files"));

    merlin_gui_fill_rect(12, 54, (int)display.width - 24, 36, 0xE8EAF1);
    merlin_gui_draw_text(18, 62, MERLIN_GUI_TEXT_PRIMARY, "Up");
    merlin_gui_draw_text(64, 62, MERLIN_GUI_TEXT_PRIMARY, "New file");
    merlin_gui_draw_text(143, 62, MERLIN_GUI_TEXT_PRIMARY, "Folder");
    merlin_gui_draw_text(208, 62, MERLIN_GUI_TEXT_PRIMARY,
        g_mode == 2 ? "Apply" : "Open");
    if (g_mode == 0) {
        merlin_gui_draw_text(264, 62, MERLIN_GUI_TEXT_PRIMARY, "Trash");
    }
    if (g_mode == 1) {
        merlin_gui_draw_text(330, 62, 0x3547A0, "Create shortcut");
    } else if (g_mode == 2) {
        merlin_gui_draw_text(330, 62, 0x3547A0, "Use wallpaper");
    }
    merlin_gui_draw_text(18, 101, MERLIN_GUI_TEXT_SECONDARY, g_directory);
    merlin_gui_fill_rect(14, 128, (int)display.width - 28, 1, 0xD8DCE5);

    for (row = 0; row < VISIBLE_ROWS; row++) {
        int item = g_scroll + row;
        int y = 136 + row * 25;
        if (item >= g_count) { break; }
        if (item == g_selected) {
            merlin_gui_fill_rect(14, y, (int)display.width - 28, 25,
                0xDDE8F7);
        }
        strcpy(row_text, g_entries[item].name);
        if (entry_is_directory(item)) {
            unsigned int length = strlen(row_text);
            if (length < sizeof(row_text) - 1) {
                row_text[length] = '/';
                row_text[length + 1] = '\0';
            }
        }
        draw_entry_icon(20, y + 4, item);
        merlin_gui_draw_text(44, y + 3, MERLIN_GUI_TEXT_PRIMARY, row_text);
        if (!entry_is_directory(item)) {
            append_number(row_text, 0, g_entries[item].size);
            merlin_gui_draw_text((int)display.width - 108, y + 3,
                MERLIN_GUI_TEXT_SECONDARY, row_text);
        } else {
            merlin_gui_draw_text((int)display.width - 108, y + 3,
                MERLIN_GUI_TEXT_SECONDARY, "folder");
        }
    }

    merlin_gui_fill_rect(0, (int)display.height - 34,
        (int)display.width, 34, 0xE8EAF1);
    merlin_gui_draw_text(18, (int)display.height - 27,
        MERLIN_GUI_TEXT_SECONDARY,
        g_status);
    merlin_gui_present();
}

static void handle_click(int x, int y)
{
    if (y >= 54 && y < 90) {
        g_last_click_item = -1;
        if (x < 58) { go_up(); }
        else if (x < 138) { create_document(); }
        else if (x < 202) { create_folder(); }
        else if (x < 258) {
            if (g_mode == 2) { choose_selected(); }
            else { open_selected(); }
        }
        else if (x < 322 && g_mode == 0) { delete_selected(); }
        else if (g_mode != 0) { choose_selected(); }
        return;
    }
    if (y >= 136 && y < 136 + VISIBLE_ROWS * 25) {
        int row = (y - 136) / 25;
        int item = g_scroll + row;
        if (item < g_count) { select_or_activate_entry(item); }
    }
}

int main(int argc, char **argv)
{
    merlin_window_event event;
    int handle;
    strcpy(g_directory, "/");
    g_initial_path[0] = '\0';
    g_clipboard_path[0] = '\0';
    g_clipboard_move = 0;
    g_mode = 0;
    g_last_click_item = -1;
    g_last_click_ticks = 0;
    set_status("Arrows select | Enter open | N new file | G folder | C copy | X move | V paste");
    if (argc > 1 && argv[1] != 0) {
        if (strcmp(argv[1], "--pick-icon") == 0) {
            g_mode = 1;
            set_status("Select a file or folder, then Create shortcut");
        } else if (strcmp(argv[1], "--set-wallpaper") == 0) {
            g_mode = 2;
            set_status("Select PNG | Apply / Use wallpaper | Enter applies");
        } else if (argv[1][0] == '/') {
            unsigned int length = strlen(argv[1]);
            if (length < sizeof(g_initial_path)) {
                if (merlin_fs_type(argv[1]) == 2) {
                    strcpy(g_directory, argv[1]);
                } else {
                    strcpy(g_initial_path, argv[1]);
                    strcpy(g_directory, argv[1]);
                    go_up();
                }
            }
        }
    }
    g_selected = 0;
    g_scroll = 0;
    refresh_directory();
    if (g_initial_path[0] != '\0') {
        int i;
        for (i = 0; i < g_count; i++) {
            char path[32];
            if (make_path(g_entries[i].name, path) == (int)strlen(g_initial_path) &&
                strcmp(path, g_initial_path) == 0) {
                g_selected = i;
                break;
            }
        }
    }
    handle = merlin_window_open("Merlin File Manager", 660, 440);
    if (handle < 0) {
        puts("File Manager could not create a window.");
        return 1;
    }
    draw_file_manager();
    for (;;) {
        int result = merlin_window_poll_event(&event);
        if (result < 0) { return 1; }
        if (g_last_click_item >= 0) {
            g_last_click_ticks++;
            if (g_last_click_ticks >= DOUBLE_CLICK_TICKS) {
                g_last_click_item = -1;
            }
        }
        if (result == 0) {
            merlin_sleep_ms(10);
            continue;
        }
        if (event.type == MERLIN_EVENT_KEY_DOWN) {
            if (event.key == 27) { return 0; }
            if (event.scancode == 0xE048 && g_selected > 0) { g_selected--; }
            if (event.scancode == 0xE050 && g_selected + 1 < g_count) { g_selected++; }
            keep_selection_visible();
            if (event.scancode == 0x0E) { go_up(); }
            if ((event.scancode & 0xFF) == 0x1C || event.key == 10 ||
                event.key == 13) {
                g_last_click_item = -1;
                activate_selected();
            }
            if (event.key == 'n' || event.key == 'N') { create_document(); }
            if (event.key == 'g' || event.key == 'G') { create_folder(); }
            if (event.key == 'c' || event.key == 'C') { mark_copy_or_move(0); }
            if (event.key == 'x' || event.key == 'X') { mark_copy_or_move(1); }
            if (event.key == 'v' || event.key == 'V') { paste_file(); }
        } else if (event.type == MERLIN_EVENT_MOUSE_DOWN) {
            handle_click(event.x, event.y);
        }
        draw_file_manager();
        merlin_sleep_ms(10);
    }
}
