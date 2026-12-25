#include "merlin.h"

#define TEXT_CAPACITY 4096
#define VIEW_COLUMNS 72
#define VIEW_ROWS 16

static char g_text[TEXT_CAPACITY + 1];
static char g_path[32];
static char g_status[96];
static int g_length;
static int g_cursor;
static int g_scroll_line;
static int g_read_only;

static void set_status(const char *text)
{
    strncpy(g_status, text, sizeof(g_status) - 1);
    g_status[sizeof(g_status) - 1] = '\0';
}

static int line_start(int line_number)
{
    int position = 0;
    int line = 0;
    while (position < g_length && line < line_number) {
        if (g_text[position++] == '\n') {
            line++;
        }
    }
    return position;
}

static int cursor_line_number(void)
{
    int position;
    int line = 0;
    for (position = 0; position < g_cursor; position++) {
        if (g_text[position] == '\n') {
            line++;
        }
    }
    return line;
}

static int cursor_column(void)
{
    int position = g_cursor;
    while (position > 0 && g_text[position - 1] != '\n') {
        position--;
    }
    return g_cursor - position;
}

static int append_number(char *buffer, int position, int value)
{
    char digits[12];
    int count = 0;
    int i;
    if (value == 0) {
        buffer[position++] = '0';
    } else {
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

static void draw_editor(void)
{
    merlin_display_info display;
    char line[VIEW_COLUMNS + 2];
    char position_text[48];
    int row;
    int start;
    int cursor_line = cursor_line_number();
    int cursor_col = cursor_column();

    if (cursor_line < g_scroll_line) {
        g_scroll_line = cursor_line;
    }
    if (cursor_line >= g_scroll_line + VIEW_ROWS) {
        g_scroll_line = cursor_line - VIEW_ROWS + 1;
    }
    merlin_gui_get_info(&display);
    merlin_gui_fill_rect(0, 0, (int)display.width, (int)display.height,
        0xF5F6FA);
    merlin_gui_fill_rect(0, 0, (int)display.width, 48, 0x252B3B);
    merlin_gui_draw_text(18, 13, 0xF2F4FB,
        g_path[0] ? g_path : "Untitled document");
    merlin_gui_fill_rect(14, 55, (int)display.width - 28, 1, 0xD5D8E2);

    for (row = 0; row < VIEW_ROWS; row++) {
        int logical_line = g_scroll_line + row;
        int pos = line_start(logical_line);
        int count = 0;
        int column = 0;
        int is_cursor_line = logical_line == cursor_line;
        while (pos < g_length && g_text[pos] != '\n' && count < VIEW_COLUMNS) {
            if (is_cursor_line && column == cursor_col && count < VIEW_COLUMNS) {
                line[count++] = '|';
            }
            line[count++] = g_text[pos++];
            column++;
        }
        if (is_cursor_line && column == cursor_col && count < VIEW_COLUMNS) {
            line[count++] = '|';
        }
        line[count] = '\0';
        if (count > 0) {
            merlin_gui_draw_text(18, 68 + row * 22,
                MERLIN_GUI_TEXT_PRIMARY, line);
        }
    }

    merlin_gui_fill_rect(0, (int)display.height - 34,
        (int)display.width, 34, 0xE8EAF1);
    merlin_gui_draw_text(18, (int)display.height - 27,
        MERLIN_GUI_TEXT_SECONDARY,
        g_status);
    strcpy(position_text, "Ln ");
    start = append_number(position_text, 3, cursor_line + 1);
    strcpy(position_text + start, ", Col ");
    start = append_number(position_text, start + 6, cursor_col + 1);
    merlin_gui_draw_text((int)display.width - 150,
        (int)display.height - 27, MERLIN_GUI_TEXT_SECONDARY, position_text);
    merlin_gui_present();
}

static void save_document(void)
{
    int result;
    if (g_read_only) {
        set_status("Read-only: this file could not be loaded safely");
        return;
    }
    if (g_path[0] == '\0') {
        strcpy(g_path, "/home/untitled.txt");
    }
    result = merlin_fs_write(g_path, g_text, (unsigned int)g_length);
    if (result > 0) {
        set_status("Saved");
    } else {
        set_status("Save failed: check the disk and path");
    }
}

static int previous_line_position(int cursor, int column)
{
    int line_start_pos = cursor;
    int target;
    while (line_start_pos > 0 && g_text[line_start_pos - 1] != '\n') {
        line_start_pos--;
    }
    if (line_start_pos == 0) {
        return cursor;
    }
    target = line_start_pos - 1;
    while (target > 0 && g_text[target - 1] != '\n') {
        target--;
    }
    while (target < line_start_pos - 1 && column > 0) {
        target++;
        column--;
    }
    return target;
}

static int next_line_position(int cursor, int column)
{
    int line_end = cursor;
    int next;
    while (line_end < g_length && g_text[line_end] != '\n') {
        line_end++;
    }
    if (line_end >= g_length) {
        return cursor;
    }
    next = line_end + 1;
    while (next < g_length && g_text[next] != '\n' && column > 0) {
        next++;
        column--;
    }
    return next;
}

static void handle_key(const merlin_window_event *event)
{
    int key = event->key;
    if (g_read_only) { return; }
    if ((event->modifiers & MERLIN_MOD_CTRL) != 0 &&
        (key == 's' || key == 'S')) {
        save_document();
        return;
    }
    if (event->scancode == 0xE04B) {
        if (g_cursor > 0) { g_cursor--; }
    } else if (event->scancode == 0xE04D) {
        if (g_cursor < g_length) { g_cursor++; }
    } else if (event->scancode == 0xE048) {
        g_cursor = previous_line_position(g_cursor, cursor_column());
    } else if (event->scancode == 0xE050) {
        g_cursor = next_line_position(g_cursor, cursor_column());
    } else if (event->scancode == 0x0E || key == 8) {
        if (g_cursor > 0) {
            memmove(g_text + g_cursor - 1, g_text + g_cursor,
                (unsigned int)(g_length - g_cursor + 1));
            g_cursor--;
            g_length--;
            set_status("Modified");
        }
    } else if (event->scancode == 0x1C || key == 10 || key == 13) {
        key = '\n';
    }
    if (key >= 32 && key <= 126) {
        if (g_length < TEXT_CAPACITY) {
            memmove(g_text + g_cursor + 1, g_text + g_cursor,
                (unsigned int)(g_length - g_cursor + 1));
            g_text[g_cursor++] = (char)key;
            g_length++;
            set_status("Modified");
        } else {
            set_status("Document is full (4 KiB)");
        }
    } else if (key == '\n') {
        if (g_length < TEXT_CAPACITY) {
            memmove(g_text + g_cursor + 1, g_text + g_cursor,
                (unsigned int)(g_length - g_cursor + 1));
            g_text[g_cursor++] = '\n';
            g_length++;
            set_status("Modified");
        }
    }
}

int main(int argc, char **argv)
{
    merlin_window_event event;
    int handle;
    g_text[0] = '\0';
    g_length = 0;
    g_path[0] = '\0';
    g_read_only = 0;
    set_status("Ctrl+S saves  |  arrows move the cursor  |  Esc closes");
    if (argc > 1 && argv[1] != 0 && argv[1][0] != '\0') {
        unsigned int path_length = strlen(argv[1]);
        if (path_length >= sizeof(g_path)) {
            set_status("Path is too long");
        } else {
            strcpy(g_path, argv[1]);
            int read_count = merlin_fs_read(g_path, g_text, TEXT_CAPACITY);
            if (read_count >= 0) {
                g_length = read_count;
                g_text[g_length] = '\0';
                set_status("Opened  |  Ctrl+S saves changes");
            } else if (read_count == -2) {
                g_length = 0;
                g_text[0] = '\0';
                set_status("New file  |  Ctrl+S creates it");
            } else {
                g_read_only = 1;
                g_length = 0;
                g_text[0] = '\0';
                set_status("Read failed or file exceeds 4 KiB; opened read-only");
            }
        }
    }
    g_cursor = g_length;
    handle = merlin_window_open("Merlin Notepad", 700, 480);
    if (handle < 0) {
        puts("Notepad could not create a window.");
        return 1;
    }
    draw_editor();
    for (;;) {
        int result = merlin_window_wait_event(&event);
        if (result < 0) { return 1; }
        if (event.type == MERLIN_EVENT_KEY_DOWN) {
            if (event.key == 27) { return 0; }
            handle_key(&event);
            draw_editor();
        } else if (event.type == MERLIN_EVENT_RESIZE) {
            draw_editor();
        }
    }
}
