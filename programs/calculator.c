#include "merlin.h"

#define INT_MAX_VALUE 2147483647
#define INT_MIN_VALUE (-2147483647 - 1)

static char g_input[16] = "0";
static int g_accumulator;
static char g_operation;
static int g_replace_input = 1;
static int g_error;
static char g_status[64] = "Integer calculator  |  keyboard supported";

static void set_status(const char *text)
{
    strncpy(g_status, text, sizeof(g_status) - 1);
    g_status[sizeof(g_status) - 1] = '\0';
}

static int parse_input(int *value)
{
    unsigned int magnitude = 0;
    unsigned int limit = 2147483647u;
    int negative = g_input[0] == '-';
    unsigned int i = (unsigned int)negative;
    if (g_input[i] == '\0') { return 0; }
    if (negative) { limit = 2147483648u; }
    while (g_input[i] != '\0') {
        unsigned int digit;
        if (g_input[i] < '0' || g_input[i] > '9') { return 0; }
        digit = (unsigned int)(g_input[i] - '0');
        if (magnitude > (limit - digit) / 10u) { return 0; }
        magnitude = magnitude * 10u + digit;
        i++;
    }
    if (negative) {
        if (magnitude == 2147483648u) { *value = INT_MIN_VALUE; }
        else { *value = -(int)magnitude; }
    } else {
        *value = (int)magnitude;
    }
    return 1;
}

static void format_value(int value, char *output)
{
    char digits[12];
    unsigned int magnitude;
    int count = 0;
    int out = 0;
    if (value < 0) {
        output[out++] = '-';
        magnitude = 0u - (unsigned int)value;
    } else {
        magnitude = (unsigned int)value;
    }
    do {
        digits[count++] = (char)('0' + magnitude % 10u);
        magnitude /= 10u;
    } while (magnitude != 0 && count < (int)sizeof(digits));
    while (count > 0) { output[out++] = digits[--count]; }
    output[out] = '\0';
}

static int calculate(int left, int right, char operation, int *result)
{
    if (operation == '+') {
        if ((right > 0 && left > INT_MAX_VALUE - right) ||
            (right < 0 && left < INT_MIN_VALUE - right)) { return 0; }
        *result = left + right;
    } else if (operation == '-') {
        if ((right < 0 && left > INT_MAX_VALUE + right) ||
            (right > 0 && left < INT_MIN_VALUE + right)) { return 0; }
        *result = left - right;
    } else if (operation == '*') {
        if (left == 0 || right == 0) {
            *result = 0;
            return 1;
        }
        if ((left == -1 && right == INT_MIN_VALUE) ||
            (right == -1 && left == INT_MIN_VALUE)) { return 0; }
        if (left > 0) {
            if ((right > 0 && left > INT_MAX_VALUE / right) ||
                (right < 0 && right < INT_MIN_VALUE / left)) { return 0; }
        } else {
            if ((right > 0 && left < INT_MIN_VALUE / right) ||
                (right < 0 && left < INT_MAX_VALUE / right)) { return 0; }
        }
        *result = left * right;
    } else if (operation == '/') {
        if (right == 0 || (left == INT_MIN_VALUE && right == -1)) {
            return 0;
        }
        *result = left / right;
    } else if (operation == '%') {
        if (right == 0 || (left == INT_MIN_VALUE && right == -1)) {
            return 0;
        }
        *result = left % right;
    } else {
        return 0;
    }
    return 1;
}

static void show_error(const char *message)
{
    strcpy(g_input, "Error");
    g_error = 1;
    g_operation = 0;
    g_replace_input = 1;
    set_status(message);
}

static void enter_digit(char digit)
{
    unsigned int length;
    if (g_error || g_replace_input) {
        g_input[0] = digit;
        g_input[1] = '\0';
        g_error = 0;
        g_replace_input = 0;
        return;
    }
    length = strlen(g_input);
    if (length >= 10) { return; }
    if (length == 1 && g_input[0] == '0') {
        g_input[0] = digit;
        g_input[1] = '\0';
    } else if (length == 2 && g_input[0] == '-' && g_input[1] == '0') {
        g_input[1] = digit;
        g_input[2] = '\0';
    } else {
        g_input[length] = digit;
        g_input[length + 1] = '\0';
    }
}

static void clear_entry(void)
{
    strcpy(g_input, "0");
    g_error = 0;
    g_replace_input = 1;
    set_status("Entry cleared");
}

static void backspace(void)
{
    unsigned int length;
    if (g_error || g_replace_input) { clear_entry(); return; }
    length = strlen(g_input);
    if (length > 1) { g_input[length - 1] = '\0'; }
    else { strcpy(g_input, "0"); }
}

static void toggle_sign(void)
{
    unsigned int length;
    if (g_error) { clear_entry(); }
    length = strlen(g_input);
    if (g_input[0] == '-') {
        memmove(g_input, g_input + 1, length);
    } else if (length < sizeof(g_input) - 1 && !(length == 1 && g_input[0] == '0')) {
        memmove(g_input + 1, g_input, length + 1);
        g_input[0] = '-';
    }
    g_replace_input = 0;
}

static void choose_operation(char operation)
{
    int current;
    if (!parse_input(&current)) { show_error("Number is outside the supported range"); return; }
    if (g_operation != 0 && !g_replace_input) {
        int result;
        if (!calculate(g_accumulator, current, g_operation, &result)) {
            show_error("Invalid operation or integer overflow");
            return;
        }
        g_accumulator = result;
        format_value(result, g_input);
    } else {
        g_accumulator = current;
    }
    g_operation = operation;
    g_replace_input = 1;
    set_status("Choose the next number, then press =");
}

static void equals(void)
{
    int right;
    int result;
    if (g_operation == 0 || !parse_input(&right)) { return; }
    if (!calculate(g_accumulator, right, g_operation, &result)) {
        show_error("Divide by zero or integer overflow");
        return;
    }
    format_value(result, g_input);
    g_accumulator = result;
    g_operation = 0;
    g_replace_input = 1;
    set_status("Result");
}

static const char *button_label(int index)
{
    if (index == 0) { return "C"; }
    if (index == 1) { return "Del"; }
    if (index == 2) { return "/"; }
    if (index == 3) { return "*"; }
    if (index == 4) { return "7"; }
    if (index == 5) { return "8"; }
    if (index == 6) { return "9"; }
    if (index == 7) { return "-"; }
    if (index == 8) { return "4"; }
    if (index == 9) { return "5"; }
    if (index == 10) { return "6"; }
    if (index == 11) { return "+"; }
    if (index == 12) { return "1"; }
    if (index == 13) { return "2"; }
    if (index == 14) { return "3"; }
    if (index == 15) { return "="; }
    if (index == 16) { return "+/-"; }
    if (index == 17) { return "0"; }
    if (index == 18) { return "%"; }
    return "AC";
}

static void click_button(int index)
{
    if (index >= 4 && index <= 6) { enter_digit((char)('7' + (index - 4))); }
    else if (index >= 8 && index <= 10) { enter_digit((char)('4' + (index - 8))); }
    else if (index >= 12 && index <= 14) { enter_digit((char)('1' + (index - 12))); }
    else if (index == 17) { enter_digit('0'); }
    else if (index == 0 || index == 19) {
        strcpy(g_input, "0");
        g_operation = 0;
        g_accumulator = 0;
        g_error = 0;
        g_replace_input = 1;
        set_status("Cleared");
    } else if (index == 1) { backspace(); }
    else if (index == 2) { choose_operation('/'); }
    else if (index == 3) { choose_operation('*'); }
    else if (index == 7) { choose_operation('-'); }
    else if (index == 11) { choose_operation('+'); }
    else if (index == 15) { equals(); }
    else if (index == 16) { toggle_sign(); }
    else if (index == 18) { choose_operation('%'); }
}

static void draw_button(int x, int y, const char *label, int primary)
{
    int i;
    merlin_gui_fill_rect(x, y, 84, 50, primary ? 0xD6E3F5 : 0xE2E4EA);
    merlin_gui_fill_rect(x, y, 84, 1, 0xFFFFFF);
    merlin_gui_fill_rect(x, y, 1, 50, 0xFFFFFF);
    merlin_gui_fill_rect(x + 1, y + 1, 82, 1, 0xF8F8FA);
    merlin_gui_fill_rect(x + 1, y + 48, 82, 1, 0x808080);
    merlin_gui_fill_rect(x + 83, y + 1, 1, 48, 0x808080);
    i = (int)strlen(label);
    merlin_gui_draw_text(x + (84 - i * 8) / 2, y + 17,
        MERLIN_GUI_TEXT_PRIMARY, label);
}

static void draw_calculator(void)
{
    merlin_display_info display;
    char display_text[16];
    int row;
    int col;
    merlin_gui_get_info(&display);
    merlin_gui_fill_rect(0, 0, (int)display.width, (int)display.height,
        0xF5F6FA);
    merlin_gui_fill_rect(0, 0, (int)display.width, 48, 0x252B3B);
    merlin_gui_draw_text(18, 13, 0xF2F4FB, "Merlin Calculator");
    merlin_gui_fill_rect(18, 62, 386, 38, 0xFFFFFF);
    merlin_gui_fill_rect(18, 62, 386, 1, 0xA0A5B0);
    merlin_gui_fill_rect(18, 62, 1, 38, 0xA0A5B0);
    strcpy(display_text, g_input);
    merlin_gui_draw_text(30, 72, MERLIN_GUI_TEXT_PRIMARY, display_text);
    for (row = 0; row < 5; row++) {
        for (col = 0; col < 4; col++) {
            int index = row * 4 + col;
            draw_button(18 + col * 92, 108 + row * 58,
                button_label(index), index == 15);
        }
    }
    merlin_gui_draw_text(18, (int)display.height - 27,
        MERLIN_GUI_TEXT_SECONDARY, g_status);
    merlin_gui_present();
}

static void handle_key(int key)
{
    if (key >= '0' && key <= '9') { enter_digit((char)key); }
    else if (key == 8) { backspace(); }
    else if (key == 27) { return; }
    else if (key == 13 || key == '=') { equals(); }
    else if (key == '+' || key == '-' || key == '*' || key == '/' || key == '%') {
        choose_operation((char)key);
    } else if (key == 'c' || key == 'C') {
        strcpy(g_input, "0");
        g_operation = 0;
        g_accumulator = 0;
        g_error = 0;
        g_replace_input = 1;
        set_status("Cleared");
    }
}

int main(void)
{
    merlin_window_event event;
    if (merlin_window_open("Merlin Calculator", 420, 440) < 0) {
        puts("Calculator could not create a window.");
        return 1;
    }
    draw_calculator();
    for (;;) {
        int result = merlin_window_wait_event(&event);
        if (result < 0) { return 1; }
        if (event.type == MERLIN_EVENT_KEY_DOWN) {
            if (event.key == 27) { return 0; }
            handle_key(event.key);
            draw_calculator();
        } else if (event.type == MERLIN_EVENT_MOUSE_DOWN) {
            if (event.x >= 18 && event.x < 386 &&
                event.y >= 108 && event.y < 398) {
                int col = (event.x - 18) / 92;
                int row = (event.y - 108) / 58;
                int local_x = (event.x - 18) % 92;
                int local_y = (event.y - 108) % 58;
                if (col < 4 && row < 5 && local_x < 84 && local_y < 50) {
                    click_button(row * 4 + col);
                    draw_calculator();
                }
            }
        } else if (event.type == MERLIN_EVENT_RESIZE) {
            draw_calculator();
        }
    }
}
