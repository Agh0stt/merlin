#include "merlin.h"
#include "stdio.h"

#define MERLIN_HEAP_BYTES 65536u
#define MERLIN_LINE_CAP 128u
#define MERLIN_NAME_CAP 32u

typedef struct merlin_falcon_name {
    unsigned int array_length;
    unsigned int array_type;
    int chars[MERLIN_NAME_CAP];
} merlin_falcon_name;

typedef struct merlin_heap_block {
    unsigned int size;
    unsigned int is_free;
    struct merlin_heap_block *next;
} merlin_heap_block;

typedef struct merlin_line_buffer {
    unsigned int falcon_array_length;
    unsigned int falcon_array_type;
    int values[MERLIN_LINE_CAP];
} merlin_line_buffer;

static unsigned char *g_heap_area;
static merlin_heap_block *g_heap_first;
static unsigned int g_heap_initialized;
static unsigned int g_heap_limit;
static merlin_line_buffer g_stdin_line;
static unsigned int g_stdin_pos;
static unsigned int g_stdin_length;
static unsigned int g_stdin_newline;

static int merlin_make_name(merlin_falcon_name *argument, const char *name)
{
    unsigned int length = strlen(name);
    unsigned int i;
    if (length == 0 || length >= MERLIN_NAME_CAP) {
        return -1;
    }
    argument->array_length = MERLIN_NAME_CAP;
    argument->array_type = 0;
    for (i = 0; i <= length; i++) {
        argument->chars[i] = (unsigned char)name[i];
    }
    return (int)length;
}

void *memcpy(void *destination, const void *source, unsigned int count)
{
    unsigned char *out = (unsigned char *)destination;
    const unsigned char *in = (const unsigned char *)source;
    unsigned int i;
    for (i = 0; i < count; i++) {
        out[i] = in[i];
    }
    return destination;
}

void *memmove(void *destination, const void *source, unsigned int count)
{
    unsigned char *out = (unsigned char *)destination;
    const unsigned char *in = (const unsigned char *)source;
    unsigned int i;
    if ((unsigned int)out <= (unsigned int)in) {
        for (i = 0; i < count; i++) {
            out[i] = in[i];
        }
    } else {
        i = count;
        while (i > 0) {
            i--;
            out[i] = in[i];
        }
    }
    return destination;
}

void *memset(void *destination, int value, unsigned int count)
{
    unsigned char *out = (unsigned char *)destination;
    unsigned int i;
    for (i = 0; i < count; i++) {
        out[i] = (unsigned char)value;
    }
    return destination;
}

int memcmp(const void *left, const void *right, unsigned int count)
{
    const unsigned char *a = (const unsigned char *)left;
    const unsigned char *b = (const unsigned char *)right;
    unsigned int i;
    for (i = 0; i < count; i++) {
        if (a[i] != b[i]) {
            return (int)a[i] - (int)b[i];
        }
    }
    return 0;
}

unsigned int strlen(const char *text)
{
    unsigned int length = 0;
    while (text[length] != '\0') {
        length++;
    }
    return length;
}

int strcmp(const char *left, const char *right)
{
    unsigned int i = 0;
    while ((unsigned char)left[i] == (unsigned char)right[i]) {
        if (left[i] == '\0') {
            return 0;
        }
        i++;
    }
    return (int)(unsigned char)left[i] - (int)(unsigned char)right[i];
}

char *strcpy(char *destination, const char *source)
{
    unsigned int i = 0;
    do {
        destination[i] = source[i];
    } while (source[i++] != '\0');
    return destination;
}

char *strncpy(char *destination, const char *source, unsigned int count)
{
    unsigned int i = 0;
    while (i < count && source[i] != '\0') {
        destination[i] = source[i];
        i++;
    }
    while (i < count) {
        destination[i++] = '\0';
    }
    return destination;
}

static void merlin_heap_init(void)
{
    int current;
    int requested;
    int result;
    if (g_heap_initialized) {
        return;
    }
    __asm__ volatile (
        "int $0x80"
        : "=a" (current)
        : "0" (34), "b" (0)
        : "memory"
    );
    if (current < 0 || current > 0x6F000000 - (int)MERLIN_HEAP_BYTES) {
        return;
    }
    requested = current + (int)MERLIN_HEAP_BYTES;
    __asm__ volatile (
        "int $0x80"
        : "=a" (result)
        : "0" (34), "b" (requested)
        : "memory"
    );
    if (result != requested) {
        return;
    }
    g_heap_area = (unsigned char *)current;
    g_heap_limit = (unsigned int)requested;
    g_heap_first = (merlin_heap_block *)g_heap_area;
    g_heap_first->size = MERLIN_HEAP_BYTES - sizeof(merlin_heap_block);
    g_heap_first->is_free = 1;
    g_heap_first->next = 0;
    g_heap_initialized = 1;
}

static int merlin_heap_grow(unsigned int minimum)
{
    int current;
    int requested;
    int result;
    unsigned int grow;
    merlin_heap_block *block;
    merlin_heap_block *last;
    __asm__ volatile (
        "int $0x80"
        : "=a" (current)
        : "0" (34), "b" (0)
        : "memory"
    );
    if (current < 0 || (unsigned int)current != g_heap_limit) {
        return 0;
    }
    grow = (minimum + sizeof(merlin_heap_block) + 4095u) & ~4095u;
    if (grow < MERLIN_HEAP_BYTES) {
        grow = MERLIN_HEAP_BYTES;
    }
    if (grow > 0x6F000000u - (unsigned int)current) {
        return 0;
    }
    requested = current + (int)grow;
    __asm__ volatile (
        "int $0x80"
        : "=a" (result)
        : "0" (34), "b" (requested)
        : "memory"
    );
    if (result != requested) {
        return 0;
    }
    block = (merlin_heap_block *)current;
    block->size = grow - sizeof(merlin_heap_block);
    block->is_free = 1;
    block->next = 0;
    if (g_heap_first == 0) {
        g_heap_first = block;
    } else {
        last = g_heap_first;
        while (last->next != 0) {
            last = last->next;
        }
        if (last->is_free &&
            (unsigned char *)(last + 1) + last->size == (unsigned char *)block) {
            last->size += sizeof(merlin_heap_block) + block->size;
        } else {
            last->next = block;
        }
    }
    g_heap_limit = (unsigned int)requested;
    return 1;
}

void *malloc(unsigned int size)
{
    merlin_heap_block *block;
    if (size == 0) {
        size = 1;
    }
    if (size > 0x6F000000u - sizeof(merlin_heap_block) - 3u) {
        return 0;
    }
    size = (size + 3u) & ~3u;
    merlin_heap_init();
    for (;;) {
        block = g_heap_first;
        while (block != 0) {
            if (block->is_free && block->size >= size) {
                if (block->size >= size + sizeof(merlin_heap_block) + 4u) {
                    merlin_heap_block *split = (merlin_heap_block *)
                        ((unsigned char *)(block + 1) + size);
                    split->size = block->size - size - sizeof(merlin_heap_block);
                    split->is_free = 1;
                    split->next = block->next;
                    block->next = split;
                    block->size = size;
                }
                block->is_free = 0;
                return (void *)(block + 1);
            }
            block = block->next;
        }
        if (!merlin_heap_grow(size)) {
            return 0;
        }
    }
}

void *calloc(unsigned int count, unsigned int size)
{
    unsigned int total;
    void *memory;
    if (size != 0 && count > 0xFFFFFFFFu / size) {
        return 0;
    }
    total = count * size;
    memory = malloc(total);
    if (memory != 0) {
        memset(memory, 0, total);
    }
    return memory;
}

void free(void *pointer)
{
    unsigned int address;
    unsigned int heap_start;
    unsigned int heap_end;
    merlin_heap_block *block;
    if (pointer == 0 || !g_heap_initialized) {
        return;
    }
    address = (unsigned int)pointer;
    heap_start = (unsigned int)g_heap_area;
    heap_end = g_heap_limit;
    if (address < heap_start + sizeof(merlin_heap_block) || address >= heap_end || (address & 3u) != 0) {
        return;
    }
    block = ((merlin_heap_block *)pointer) - 1;
    if (block->is_free) {
        return;
    }
    block->is_free = 1;

    block = g_heap_first;
    while (block != 0 && block->next != 0) {
        if (block->is_free && block->next->is_free) {
            block->size += sizeof(merlin_heap_block) + block->next->size;
            block->next = block->next->next;
        } else {
            block = block->next;
        }
    }
}

void *realloc(void *pointer, unsigned int size)
{
    merlin_heap_block *block;
    void *replacement;
    unsigned int old_size;
    if (pointer == 0) {
        return malloc(size);
    }
    if (size == 0) {
        free(pointer);
        return 0;
    }
    block = ((merlin_heap_block *)pointer) - 1;
    old_size = block->size;
    if (size <= old_size) {
        return pointer;
    }
    replacement = malloc(size);
    if (replacement == 0) {
        return 0;
    }
    memcpy(replacement, pointer, old_size);
    free(pointer);
    return replacement;
}

int merlin_write(const char *bytes, unsigned int length)
{
    int result;
    __asm__ volatile (
        "int $0x80"
        : "=a" (result)
        : "0" (3), "b" (bytes), "c" (length)
        : "memory"
    );
    return result;
}

int merlin_console_set_color(unsigned int attribute)
{
    int result;
    if (attribute > 255u) {
        return -1;
    }
    __asm__ volatile (
        "int $0x80"
        : "=a" (result)
        : "0" (54), "b" ((int)attribute)
        : "memory"
    );
    return result;
}

int merlin_console_set_cursor(unsigned int row, unsigned int column)
{
    int result;
    if (row >= 25u || column >= 80u) {
        return -1;
    }
    __asm__ volatile (
        "int $0x80"
        : "=a" (result)
        : "0" (55), "b" ((int)row), "c" ((int)column)
        : "memory"
    );
    return result;
}

void merlin_console_clear(void)
{
    int result;
    __asm__ volatile (
        "int $0x80"
        : "=a" (result)
        : "0" (5)
        : "memory"
    );
    (void)result;
}

static int merlin_read_line(merlin_line_buffer *buffer, unsigned int capacity)
{
    int result;
    __asm__ volatile (
        "int $0x80"
        : "=a" (result)
        : "0" (4), "b" (buffer), "c" (capacity)
        : "memory"
    );
    return result;
}

int putchar(int ch)
{
    char byte = (char)ch;
    if (merlin_write(&byte, 1) < 0) {
        return -1;
    }
    return (unsigned char)byte;
}

int getchar(void)
{
    int count;
    if (g_stdin_pos < g_stdin_length) {
        return g_stdin_line.values[g_stdin_pos++];
    }
    if (g_stdin_newline) {
        g_stdin_newline = 0;
        return '\n';
    }
    count = merlin_read_line(&g_stdin_line, MERLIN_LINE_CAP);
    if (count < 0) {
        return -1;
    }
    g_stdin_pos = 0;
    g_stdin_length = (unsigned int)count;
    if (g_stdin_length == 0) {
        return '\n';
    }
    g_stdin_newline = 1;
    return g_stdin_line.values[g_stdin_pos++];
}

int puts(const char *text)
{
    unsigned int length;
    if (text == 0) {
        return -1;
    }
    length = strlen(text);
    if (merlin_write(text, length) < 0 || merlin_write("\n", 1) < 0) {
        return -1;
    }
    return (int)(length + 1);
}

static int merlin_print_unsigned(unsigned int value, unsigned int base)
{
    char digits[16];
    unsigned int count = 0;
    unsigned int written = 0;
    do {
        unsigned int digit = value % base;
        digits[count++] = (char)(digit < 10 ? '0' + digit : 'a' + digit - 10);
        value /= base;
    } while (value != 0);
    while (count > 0) {
        if (putchar(digits[--count]) < 0) {
            return -1;
        }
        written++;
    }
    return (int)written;
}

static int merlin_printf_needs_extended_format(const char *format)
{
    while (*format != '\0') {
        if (*format++ != '%') { continue; }
        if (*format == '\0') { return 0; }
        if (*format != '%' && *format != 'c' && *format != 's' &&
            *format != 'd' && *format != 'u' && *format != 'x') {
            return 1;
        }
        format++;
    }
    return 0;
}

int printf(const char *format, ...)
{
    __builtin_va_list args;
    unsigned int written = 0;
    if (format == 0) {
        return -1;
    }
    if (merlin_printf_needs_extended_format(format)) {
        int formatted;
        __builtin_va_start(args, format);
        formatted = vprintf(format, args);
        __builtin_va_end(args);
        return formatted;
    }
    __builtin_va_start(args, format);
    while (*format != '\0') {
        int result;
        if (*format != '%') {
            result = putchar(*format++);
            if (result < 0) {
                __builtin_va_end(args);
                return -1;
            }
            written++;
            continue;
        }
        format++;
        if (*format == '\0') {
            break;
        }
        switch (*format++) {
        case '%':
            result = putchar('%') < 0 ? -1 : 1;
            break;
        case 'c':
            result = putchar(__builtin_va_arg(args, int)) < 0 ? -1 : 1;
            break;
        case 's': {
            const char *text = __builtin_va_arg(args, const char *);
            unsigned int i = 0;
            if (text == 0) {
                text = "(null)";
            }
            while (text[i] != '\0') {
                if (putchar(text[i++]) < 0) {
                    __builtin_va_end(args);
                    return -1;
                }
                written++;
            }
            result = 0;
            break;
        }
        case 'd': {
            int value = __builtin_va_arg(args, int);
            unsigned int magnitude;
            if (value < 0) {
                if (putchar('-') < 0) {
                    __builtin_va_end(args);
                    return -1;
                }
                written++;
                magnitude = 0u - (unsigned int)value;
            } else {
                magnitude = (unsigned int)value;
            }
            result = merlin_print_unsigned(magnitude, 10);
            break;
        }
        case 'u':
            result = merlin_print_unsigned(__builtin_va_arg(args, unsigned int), 10);
            break;
        case 'x':
            result = merlin_print_unsigned(__builtin_va_arg(args, unsigned int), 16);
            break;
        default:
            if (putchar('%') < 0 || putchar(format[-1]) < 0) {
                __builtin_va_end(args);
                return -1;
            }
            result = 2;
            break;
        }
        if (result < 0) {
            __builtin_va_end(args);
            return -1;
        }
        written += (unsigned int)result;
    }
    __builtin_va_end(args);
    return (int)written;
}

static int merlin_gui_submit(merlin_gui_request *request)
{
    int result;
    __asm__ volatile (
        "int $0x80"
        : "=a" (result)
        : "0" (41), "b" (request)
        : "ecx", "edx", "esi", "edi", "memory", "cc"
    );
    return result;
}

static void merlin_gui_request_init(merlin_gui_request *request,
    unsigned int operation)
{
    memset(request, 0, sizeof(*request));
    request->size = sizeof(*request);
    request->operation = operation;
}

int merlin_gui_get_info(merlin_display_info *info)
{
    merlin_gui_request request;
    int result;
    if (info == 0) {
        return -1;
    }
    merlin_gui_request_init(&request, 0);
    result = merlin_gui_submit(&request);
    if (result < 0) {
        return result;
    }
    info->width = request.screen_width;
    info->height = request.screen_height;
    info->pitch = request.pitch;
    info->bits_per_pixel = request.bits_per_pixel;
    info->flags = request.flags;
    return 0;
}

int merlin_gui_fill_rect(int x, int y, int width, int height,
    unsigned int color)
{
    merlin_gui_request request;
    merlin_gui_request_init(&request, 1);
    request.x = x;
    request.y = y;
    request.width = width;
    request.height = height;
    request.color = color;
    return merlin_gui_submit(&request);
}

int merlin_gui_draw_line(int x1, int y1, int x2, int y2,
    unsigned int color)
{
    merlin_gui_request request;
    merlin_gui_request_init(&request, 4);
    request.x = x1;
    request.y = y1;
    request.width = x2;
    request.height = y2;
    request.color = color;
    return merlin_gui_submit(&request);
}

int merlin_gui_draw_text(int x, int y, unsigned int color,
    const char *text)
{
    merlin_gui_request request;
    unsigned int length;
    if (text == 0) {
        return -1;
    }
    length = strlen(text);
    if (length > 256) {
        return -1;
    }
    merlin_gui_request_init(&request, 2);
    request.x = x;
    request.y = y;
    request.color = color;
    request.text = text;
    request.text_length = length;
    return merlin_gui_submit(&request);
}

static int merlin_button_contains(const NewButton *button,
    const merlin_window_event *event)
{
    return event->x >= button->x && event->y >= button->y &&
        event->x - button->x < button->width &&
        event->y - button->y < button->height;
}

static void merlin_button_draw_logo(int x, int y)
{
    merlin_gui_fill_rect(x, y, 16, 16, 0x000080);
    merlin_gui_draw_line(x + 3, y + 10, x + 12, y + 4, 0xFFFFFF);
    merlin_gui_draw_line(x + 4, y + 12, x + 13, y + 6, 0x60D8E8);
    merlin_gui_fill_rect(x + 7, y + 6, 4, 4, 0xF0D56A);
    merlin_gui_fill_rect(x + 3, y + 5, 2, 2, 0xFFFFFF);
    merlin_gui_fill_rect(x + 11, y + 10, 2, 2, 0xFFFFFF);
}

int merlin_gui_button_init(NewButton *button, int x, int y,
    int width, int height, const char *label, unsigned int flags)
{
    if (button == 0 || label == 0 || x < 0 || y < 0 ||
        width < 8 || height < 8 || x > 1024 || y > 768 ||
        width > 1024 || height > 768) {
        return -1;
    }
    button->x = x;
    button->y = y;
    button->width = width;
    button->height = height;
    button->label = label;
    button->flags = flags | MERLIN_BUTTON_EXTENDED;
    button->pressed = 0;
    button->type = MERLIN_BUTTON_TYPE_PUSH;
    button->state = MERLIN_BUTTON_STATE_IDLE;
    button->checked = 0;
    button->armed = 0;
    button->hovered = 0;
    button->group = 0;
    memset(&button->style, 0, sizeof(button->style));
    return 0;
}

int merlin_gui_button_set_style(NewButton *button,
    const MerlinUIStyle *style)
{
    if (button == 0 || style == 0 || style->padding < 0 ||
        style->padding > 256 || style->border_width < 0 ||
        style->border_width > 16 ||
        ((style->flags & MERLIN_STYLE_BGIMAGE) != 0 &&
         (style->bgimage == 0 || style->image_width != button->width ||
          style->image_height != button->height))) {
        return -1;
    }
    button->style = *style;
    button->flags |= MERLIN_BUTTON_STYLED;
    return 0;
}

int merlin_gui_button_set_type(NewButton *button, int type, int group)
{
    if (button == 0 || type < MERLIN_BUTTON_TYPE_PUSH ||
        type > MERLIN_BUTTON_TYPE_RADIO || group < 0) {
        return -1;
    }
    button->flags |= MERLIN_BUTTON_EXTENDED;
    button->type = type;
    button->group = group;
    if (type == MERLIN_BUTTON_TYPE_PUSH) { button->checked = 0; }
    return 0;
}

int merlin_gui_button_set_enabled(NewButton *button, int enabled)
{
    if (button == 0) { return -1; }
    if (enabled) {
        button->flags &= ~MERLIN_BUTTON_DISABLED;
        if (button->state == MERLIN_BUTTON_STATE_DISABLED) {
            button->state = MERLIN_BUTTON_STATE_IDLE;
        }
    } else {
        button->flags |= MERLIN_BUTTON_DISABLED;
        button->pressed = 0;
        button->armed = 0;
        button->state = MERLIN_BUTTON_STATE_DISABLED;
    }
    return 0;
}

int merlin_gui_button_set_clickable(NewButton *button, int clickable)
{
    if (button == 0) { return -1; }
    if (clickable) { button->flags &= ~MERLIN_BUTTON_NONCLICKABLE; }
    else {
        button->flags |= MERLIN_BUTTON_NONCLICKABLE;
        button->pressed = 0;
        button->armed = 0;
    }
    return 0;
}

int merlin_gui_button_set_held(NewButton *button, int held)
{
    if (button == 0) { return -1; }
    button->flags |= MERLIN_BUTTON_EXTENDED;
    button->pressed = held != 0;
    button->state = held ? MERLIN_BUTTON_STATE_HELD :
        (button->checked ? MERLIN_BUTTON_STATE_CHECKED :
        (button->hovered ? MERLIN_BUTTON_STATE_HOVER :
        MERLIN_BUTTON_STATE_IDLE));
    return 0;
}

int merlin_gui_button_set_checked(NewButton *button, int checked)
{
    if (button == 0 || !(button->flags & MERLIN_BUTTON_EXTENDED) ||
        button->type == MERLIN_BUTTON_TYPE_PUSH) {
        return -1;
    }
    button->checked = checked != 0;
    if (!button->pressed) {
        button->state = button->checked ? MERLIN_BUTTON_STATE_CHECKED :
            (button->hovered ? MERLIN_BUTTON_STATE_HOVER :
            MERLIN_BUTTON_STATE_IDLE);
    }
    return 0;
}

int merlin_gui_button_is_checked(const NewButton *button)
{
    if (button == 0 || !(button->flags & MERLIN_BUTTON_EXTENDED)) {
        return 0;
    }
    return button->checked != 0;
}

int merlin_gui_button_set_state(NewButton *button, int state)
{
    if (button == 0 || state < MERLIN_BUTTON_STATE_IDLE ||
        state > MERLIN_BUTTON_STATE_CHECKED) {
        return -1;
    }
    button->flags |= MERLIN_BUTTON_EXTENDED;
    if (state == MERLIN_BUTTON_STATE_DISABLED) {
        return merlin_gui_button_set_enabled(button, 0);
    }
    if (button->flags & MERLIN_BUTTON_DISABLED) {
        merlin_gui_button_set_enabled(button, 1);
    }
    if (state == MERLIN_BUTTON_STATE_CHECKED) {
        if (button->type == MERLIN_BUTTON_TYPE_PUSH) { return -1; }
        return merlin_gui_button_set_checked(button, 1);
    }
    button->state = state;
    button->hovered = state == MERLIN_BUTTON_STATE_HOVER;
    button->pressed = state == MERLIN_BUTTON_STATE_HELD;
    button->armed = 0;
    if (state == MERLIN_BUTTON_STATE_IDLE &&
        button->type != MERLIN_BUTTON_TYPE_PUSH) {
        button->checked = 0;
    }
    return 0;
}

int merlin_gui_button_get_state(const NewButton *button)
{
    if (button == 0 || !(button->flags & MERLIN_BUTTON_EXTENDED)) {
        return -1;
    }
    if (button->flags & MERLIN_BUTTON_DISABLED) {
        return MERLIN_BUTTON_STATE_DISABLED;
    }
    return button->state;
}

int merlin_gui_button_group_select(NewButton *buttons, unsigned int count,
    unsigned int selected)
{
    unsigned int i;
    int group;
    if (buttons == 0 || count == 0 || count > 64 || selected >= count ||
        !(buttons[selected].flags & MERLIN_BUTTON_EXTENDED) ||
        buttons[selected].type != MERLIN_BUTTON_TYPE_RADIO) {
        return -1;
    }
    group = buttons[selected].group;
    for (i = 0; i < count; i++) {
        if (!(buttons[i].flags & MERLIN_BUTTON_EXTENDED) ||
            buttons[i].type != MERLIN_BUTTON_TYPE_RADIO ||
            buttons[i].group != group) {
            continue;
        }
        buttons[i].checked = i == selected;
        buttons[i].state = buttons[i].checked ?
            MERLIN_BUTTON_STATE_CHECKED : MERLIN_BUTTON_STATE_IDLE;
    }
    return 0;
}

int merlin_gui_new_button(NewButton *button)
{
    int result;
    int text_x;
    int text_y;
    int text_color = 0x000000;
    int extended;
    int disabled;
    int held;
    int checked;
    int hover;
    int inner_width;
    int inner_height;
    int styled;
    unsigned int base_color;
    unsigned int label_length;
    unsigned int label_width;

    if (button == 0 || button->label == 0 || button->x < 0 ||
        button->y < 0 || button->x > 1024 || button->y > 768 ||
        button->width < 8 || button->height < 8 ||
        button->width > 1024 || button->height > 768) {
        return -1;
    }
    label_length = strlen(button->label);
    if (label_length > 256) { return -1; }
    label_width = label_length * 8;
    extended = (button->flags & MERLIN_BUTTON_EXTENDED) != 0;
    styled = (button->flags & MERLIN_BUTTON_STYLED) != 0;
    disabled = (button->flags & MERLIN_BUTTON_DISABLED) != 0;
    held = button->pressed != 0;
    checked = 0;
    hover = 0;
    if (extended) {
        held = held || button->state == MERLIN_BUTTON_STATE_HELD;
        checked = button->checked != 0;
        hover = button->hovered != 0 ||
            button->state == MERLIN_BUTTON_STATE_HOVER;
    }
    if (disabled) {
        text_color = 0x777777;
        checked = 0;
        hover = 0;
        held = 0;
    }

    base_color = disabled ? 0xD0D0D0 : (hover ? 0xDDEAF7 : 0xC0C0C0);
    if (styled && (button->style.flags & MERLIN_STYLE_SELECTION_BGCOLOR) && checked)
        base_color = button->style.selection_bgcolor;
    if (styled && (button->style.flags & MERLIN_STYLE_BGCOLOR))
        base_color = button->style.bgcolor;
    else if (styled && (button->style.flags & MERLIN_STYLE_CELLBG_COLOR))
        base_color = button->style.cellbg_color;
    if (styled && (button->style.flags & MERLIN_STYLE_BGIMAGE)) {
        result = merlin_gui_draw_pixels(button->x, button->y,
            button->style.image_width, button->style.image_height,
            button->style.bgimage);
    } else {
        result = merlin_gui_fill_rect(button->x, button->y,
            button->width, button->height, base_color);
    }
    if (result < 0) { return result; }

    if (held || (checked && (extended &&
        (button->type == MERLIN_BUTTON_TYPE_TOGGLE ||
        button->type == MERLIN_BUTTON_TYPE_CHECKBOX)))) {
        merlin_gui_fill_rect(button->x, button->y,
            button->width, 1, 0x808080);
        merlin_gui_fill_rect(button->x, button->y,
            1, button->height, 0x808080);
        merlin_gui_fill_rect(button->x, button->y + button->height - 1,
            button->width, 1, 0xFFFFFF);
        merlin_gui_fill_rect(button->x + button->width - 1, button->y,
            1, button->height, 0xFFFFFF);
    } else {
        merlin_gui_fill_rect(button->x, button->y,
            button->width, 1, 0xFFFFFF);
        merlin_gui_fill_rect(button->x, button->y,
            1, button->height, 0xFFFFFF);
        merlin_gui_fill_rect(button->x + 1, button->y + 1,
            button->width - 2, 1, 0xDFDFDF);
        merlin_gui_fill_rect(button->x + 1, button->y + 1,
            1, button->height - 2, 0xDFDFDF);
        merlin_gui_fill_rect(button->x + 1,
            button->y + button->height - 2,
            button->width - 2, 1, 0x808080);
        merlin_gui_fill_rect(button->x + button->width - 2,
            button->y + 1, 1, button->height - 2, 0x808080);
        merlin_gui_fill_rect(button->x,
            button->y + button->height - 1,
            button->width, 1, 0x000000);
        merlin_gui_fill_rect(button->x + button->width - 1,
            button->y, 1, button->height, 0x000000);
    }

    inner_width = button->width - 2 * ((styled && (button->style.flags & MERLIN_STYLE_PADDING)) ?
        button->style.padding : 4);
    inner_height = button->height - 2 * ((styled && (button->style.flags & MERLIN_STYLE_PADDING)) ?
        button->style.padding : 2);
    if (inner_width < 1) inner_width = 1;
    if (inner_height < 1) inner_height = 1;
    text_y = button->y + ((styled && (button->style.flags & MERLIN_STYLE_PADDING)) ?
        button->style.padding : 2) + (inner_height - 16) / 2;
    if (styled && (button->style.flags & MERLIN_STYLE_VERTICAL_ALIGN)) {
        if (button->style.vertical_align == MERLIN_VERTICAL_ALIGN_TOP)
            text_y = button->y + ((styled && (button->style.flags & MERLIN_STYLE_PADDING)) ? button->style.padding : 2);
        else if (button->style.vertical_align == MERLIN_VERTICAL_ALIGN_BOTTOM)
            text_y = button->y + button->height - ((styled && (button->style.flags & MERLIN_STYLE_PADDING)) ? button->style.padding : 2) - 16;
    }
    if ((button->flags & MERLIN_BUTTON_MERLIN_LOGO) != 0) {
        merlin_button_draw_logo(button->x + 3,
            button->y + (button->height - 16) / 2);
        text_x = button->x + 23;
    } else {
        text_x = button->x + ((styled && (button->style.flags & MERLIN_STYLE_PADDING)) ?
            button->style.padding : 4);
        if (styled && (button->style.flags & MERLIN_STYLE_TEXT_ALIGN)) {
            if (button->style.text_align == MERLIN_TEXT_ALIGN_CENTER)
                text_x += (inner_width - (int)label_width) / 2;
            else if (button->style.text_align == MERLIN_TEXT_ALIGN_RIGHT)
                text_x += inner_width - (int)label_width;
        } else {
            text_x += (inner_width - (int)label_width) / 2;
        }
    }
    if (extended && (button->type == MERLIN_BUTTON_TYPE_CHECKBOX ||
        button->type == MERLIN_BUTTON_TYPE_RADIO)) {
        int mark_x = button->x + 6;
        int mark_y = button->y + (button->height - 12) / 2;
        if (button->type == MERLIN_BUTTON_TYPE_RADIO) {
            merlin_gui_fill_rect(mark_x + 4, mark_y, 4, 1, 0x808080);
            merlin_gui_fill_rect(mark_x + 2, mark_y + 1, 8, 1, 0x808080);
            merlin_gui_fill_rect(mark_x + 1, mark_y + 2, 10, 1, 0x808080);
            merlin_gui_fill_rect(mark_x, mark_y + 4, 12, 4, 0x808080);
            merlin_gui_fill_rect(mark_x + 1, mark_y + 8, 10, 1, 0x808080);
            merlin_gui_fill_rect(mark_x + 2, mark_y + 9, 8, 1, 0xFFFFFF);
            merlin_gui_fill_rect(mark_x + 4, mark_y + 10, 4, 1, 0xFFFFFF);
            if (checked) {
                merlin_gui_fill_rect(mark_x + 4, mark_y + 4, 4, 4,
                    0x000080);
            }
        } else {
            merlin_gui_fill_rect(mark_x, mark_y, 12, 12, 0xFFFFFF);
            merlin_gui_fill_rect(mark_x, mark_y, 12, 1, 0x808080);
            merlin_gui_fill_rect(mark_x, mark_y, 1, 12, 0x808080);
            merlin_gui_fill_rect(mark_x + 11, mark_y, 1, 12, 0xFFFFFF);
            merlin_gui_fill_rect(mark_x, mark_y + 11, 12, 1, 0xFFFFFF);
            if (checked) {
                merlin_gui_draw_line(mark_x + 2, mark_y + 6,
                    mark_x + 5, mark_y + 9, 0x000080);
                merlin_gui_draw_line(mark_x + 5, mark_y + 9,
                    mark_x + 10, mark_y + 2, 0x000080);
            }
        }
        text_x = mark_x + 18;
    }
    if (styled && (button->style.flags & MERLIN_STYLE_TEXT_COLOR)) {
        text_color = (int)button->style.text_color;
    }
    if (styled && checked && (button->style.flags & MERLIN_STYLE_TEXT_HIGHLIGHT_COLOR))
        text_color = (int)button->style.text_highlight_color;
    else if (styled && checked && (button->style.flags & MERLIN_STYLE_CELL_TEXT_HIGHLIGHT_COLOR))
        text_color = (int)button->style.cell_text_highlight_color;
    if (disabled) text_color = 0x777777;
    if (styled && (button->style.flags & MERLIN_STYLE_BORDER_COLOR)) {
        int edge;
        int border = (styled && (button->style.flags & MERLIN_STYLE_BORDER_WIDTH)) ?
            button->style.border_width : 1;
        for (edge = 0; edge < border; edge++) {
            merlin_gui_draw_line(button->x + edge, button->y + edge,
                button->x + button->width - 1 - edge, button->y + edge,
                button->style.border_color);
            merlin_gui_draw_line(button->x + edge, button->y + edge,
                button->x + edge, button->y + button->height - 1 - edge,
                button->style.border_color);
            merlin_gui_draw_line(button->x + edge, button->y + button->height - 1 - edge,
                button->x + button->width - 1 - edge, button->y + button->height - 1 - edge,
                button->style.border_color);
            merlin_gui_draw_line(button->x + button->width - 1 - edge, button->y + edge,
                button->x + button->width - 1 - edge, button->y + button->height - 1 - edge,
                button->style.border_color);
        }
    }
    result = merlin_gui_draw_text(text_x, text_y, text_color, button->label);
    if (result < 0) return result;
    if (styled && (button->style.flags & MERLIN_STYLE_FONT_BOLD)) {
        return merlin_gui_draw_text(text_x + 1, text_y, text_color, button->label);
    }
    return 0;
}

int merlin_gui_button_event(NewButton *button,
    const merlin_window_event *event)
{
    int inside;
    if (button == 0 || event == 0 || button->x < 0 ||
        button->y < 0 || button->x > 1024 || button->y > 768 ||
        button->width < 8 || button->height < 8 ||
        button->width > 1024 || button->height > 768) {
        return -1;
    }
    inside = merlin_button_contains(button, event);
    if (event->type == MERLIN_EVENT_BLUR) {
        button->pressed = 0;
        if (button->flags & MERLIN_BUTTON_EXTENDED) {
            button->armed = 0;
            button->hovered = 0;
            button->state = (button->flags & MERLIN_BUTTON_DISABLED) ?
                MERLIN_BUTTON_STATE_DISABLED : (button->checked ?
                MERLIN_BUTTON_STATE_CHECKED : MERLIN_BUTTON_STATE_IDLE);
        }
        return 0;
    }
    if (event->type == MERLIN_EVENT_MOUSE_MOVE &&
        (button->flags & MERLIN_BUTTON_EXTENDED)) {
        button->hovered = inside;
        button->pressed = button->armed && inside &&
            (event->buttons & 1) != 0;
        button->state = (button->flags & MERLIN_BUTTON_DISABLED) ?
            MERLIN_BUTTON_STATE_DISABLED : (button->pressed ?
            MERLIN_BUTTON_STATE_HELD : (inside ? MERLIN_BUTTON_STATE_HOVER :
            (button->checked ? MERLIN_BUTTON_STATE_CHECKED :
            MERLIN_BUTTON_STATE_IDLE)));
        return 0;
    }
    if (event->type == MERLIN_EVENT_MOUSE_DOWN) {
        if ((button->flags & MERLIN_BUTTON_DISABLED) ||
            (button->flags & MERLIN_BUTTON_NONCLICKABLE)) {
            button->pressed = 0;
            if (button->flags & MERLIN_BUTTON_EXTENDED) {
                button->armed = 0;
            }
            return 0;
        }
        if (button->flags & MERLIN_BUTTON_EXTENDED) {
            button->hovered = inside;
            button->armed = inside && (event->buttons & 1) != 0;
            button->pressed = button->armed;
            button->state = button->pressed ? MERLIN_BUTTON_STATE_HELD :
                (inside ? MERLIN_BUTTON_STATE_HOVER :
                MERLIN_BUTTON_STATE_IDLE);
            return 0;
        }
        button->pressed = inside && (event->buttons & 1) != 0;
        return 0;
    }
    if (event->type == MERLIN_EVENT_MOUSE_UP) {
        if ((event->buttons & 1) != 0) { return 0; }
        if (button->flags & MERLIN_BUTTON_EXTENDED) {
            int clicked = button->armed && inside &&
                !(button->flags & MERLIN_BUTTON_DISABLED) &&
                !(button->flags & MERLIN_BUTTON_NONCLICKABLE);
            button->armed = 0;
            button->pressed = 0;
            button->hovered = inside;
            if (clicked) {
                if (button->type == MERLIN_BUTTON_TYPE_TOGGLE ||
                    button->type == MERLIN_BUTTON_TYPE_CHECKBOX) {
                    button->checked = !button->checked;
                } else if (button->type == MERLIN_BUTTON_TYPE_RADIO) {
                    button->checked = 1;
                }
            }
            button->state = (button->flags & MERLIN_BUTTON_DISABLED) ?
                MERLIN_BUTTON_STATE_DISABLED : (button->checked ?
                MERLIN_BUTTON_STATE_CHECKED : (inside ?
                MERLIN_BUTTON_STATE_HOVER : MERLIN_BUTTON_STATE_IDLE));
            return clicked;
        }
        inside = button->pressed && inside &&
            !(button->flags & MERLIN_BUTTON_DISABLED) &&
            !(button->flags & MERLIN_BUTTON_NONCLICKABLE);
        button->pressed = 0;
        return inside;
    }
    return 0;
}

int merlin_gui_present(void)
{
    merlin_gui_request request;
    merlin_gui_request_init(&request, 3);
    return merlin_gui_submit(&request);
}

int merlin_gui_reset_desktop(void)
{
    merlin_gui_request request;
    merlin_gui_request_init(&request, 5);
    return merlin_gui_submit(&request);
}

static int merlin_syscall4(int number, int a, int b, int c, int d)
{
    int result;
    __asm__ volatile (
        "int $0x80"
        : "=a" (result)
        : "0" (number), "b" (a), "c" (b), "d" (c), "S" (d)
        : "memory", "cc"
    );
    return result;
}

static int merlin_pack_path(merlin_falcon_name *name, const char *path)
{
    return merlin_make_name(name, path);
}

int merlin_fd_open(const char *path, int flags)
{
    unsigned int length;
    if (path == 0) { return -1; }
    length = strlen(path);
    if (length == 0 || length > 31u) { return -1; }
    return merlin_syscall4(50, (int)path, (int)length, flags, 0);
}

int merlin_fd_close(int fd)
{
    return merlin_syscall4(45, fd, 0, 0, 0);
}

int merlin_fd_read(int fd, void *buffer, unsigned int count)
{
    if ((buffer == 0 && count != 0) || count > 4096u) { return -1; }
    return merlin_syscall4(46, fd, (int)buffer, (int)count, 0);
}

int merlin_fd_write(int fd, const void *buffer, unsigned int count)
{
    if ((buffer == 0 && count != 0) || count > 4096u) { return -1; }
    return merlin_syscall4(47, fd, (int)buffer, (int)count, 0);
}

int merlin_fd_seek(int fd, int offset, int whence)
{
    if (whence < MERLIN_SEEK_SET || whence > MERLIN_SEEK_END) {
        return -1;
    }
    return merlin_syscall4(48, fd, offset, whence, 0);
}

int merlin_fd_stat(int fd, merlin_fd_info *info)
{
    if (info == 0) { return -1; }
    return merlin_syscall4(49, fd, (int)info, 0, 0);
}

typedef struct merlin_ota_request {
    unsigned int size;
    unsigned int operation;
    int slot;
    unsigned int offset;
    void *buffer;
    unsigned int length;
    int recovery_pending;
    int active_slot;
    unsigned int kernel_size;
} merlin_ota_request;

static int merlin_ota_call(merlin_ota_request *request)
{
    return merlin_syscall4(53, (int)request, 0, 0, 0);
}

int merlin_ota_boot_state(void)
{
    merlin_ota_request request;
    memset(&request, 0, sizeof(request));
    request.size = sizeof(request);
    request.operation = 1;
    return merlin_ota_call(&request);
}

int merlin_ota_boot_set_state(int recovery_pending, int active_slot,
    unsigned int kernel_size)
{
    merlin_ota_request request;
    if ((recovery_pending != 0 && recovery_pending != 1) ||
        (active_slot != 0 && active_slot != 1) || kernel_size == 0) {
        return -1;
    }
    memset(&request, 0, sizeof(request));
    request.size = sizeof(request);
    request.operation = 2;
    request.recovery_pending = recovery_pending;
    request.active_slot = active_slot;
    request.kernel_size = kernel_size;
    return merlin_ota_call(&request);
}

int merlin_ota_boot_trial_begin(int previous_slot, int active_slot,
    unsigned int previous_kernel_size, unsigned int kernel_size,
    unsigned int attempts)
{
    merlin_ota_request request;
    if ((previous_slot != 0 && previous_slot != 1) ||
        (active_slot != 0 && active_slot != 1) ||
        previous_slot == active_slot || previous_kernel_size == 0 ||
        kernel_size == 0 ||
        attempts == 0 || attempts > 2) { return -1; }
    memset(&request, 0, sizeof(request));
    request.size = sizeof(request);
    request.operation = 5;
    request.slot = previous_slot;
    request.offset = previous_kernel_size;
    request.length = attempts;
    request.active_slot = active_slot;
    request.kernel_size = kernel_size;
    return merlin_ota_call(&request);
}

static int merlin_ota_slot_transfer(unsigned int operation, int slot,
    unsigned int offset, void *buffer, unsigned int length)
{
    merlin_ota_request request;
    if (slot < 0 || slot > 2 || buffer == 0 || length == 0 ||
        length > 16384u) { return -1; }
    memset(&request, 0, sizeof(request));
    request.size = sizeof(request);
    request.operation = operation;
    request.slot = slot;
    request.offset = offset;
    request.buffer = buffer;
    request.length = length;
    return merlin_ota_call(&request);
}

int merlin_ota_boot_read(int slot, unsigned int offset, void *buffer,
    unsigned int length)
{
    return merlin_ota_slot_transfer(3, slot, offset, buffer, length);
}

int merlin_ota_boot_write(int slot, unsigned int offset,
    const void *buffer, unsigned int length)
{
    return merlin_ota_slot_transfer(4, slot, offset, (void *)buffer, length);
}

int merlin_reboot(void)
{
    return merlin_syscall4(13, 0, 0, 0, 0);
}

int merlin_fs_list(const char *path, merlin_file_entry *entries,
    unsigned int capacity)
{
    merlin_falcon_name name;
    int length;
    if (entries == 0 || capacity == 0 || capacity > 64) {
        return -1;
    }
    length = merlin_pack_path(&name, path);
    if (length < 0) {
        return -1;
    }
    return merlin_syscall4(42, (int)&name, length, (int)entries,
        (int)capacity);
}

int merlin_fs_read(const char *path, void *buffer, unsigned int capacity)
{
    merlin_falcon_name name;
    int length;
    if (buffer == 0 || capacity > 1048576) {
        return -1;
    }
    length = merlin_pack_path(&name, path);
    if (length < 0) {
        return -1;
    }
    return merlin_syscall4(9, (int)&name, length, (int)buffer,
        (int)capacity);
}

int merlin_fs_write(const char *path, const void *buffer,
    unsigned int length)
{
    merlin_falcon_name name;
    unsigned int *cells;
    unsigned int i;
    int path_length;
    int result;
    if ((buffer == 0 && length != 0) || length > 4096) {
        return -1;
    }
    path_length = merlin_pack_path(&name, path);
    if (path_length < 0) {
        return -1;
    }
    cells = (unsigned int *)malloc((length + 2u) * sizeof(unsigned int));
    if (cells == 0) {
        return -1;
    }
    cells[0] = length + 2u;
    cells[1] = 0;
    for (i = 0; i < length; i++) {
        cells[i + 2] = ((const unsigned char *)buffer)[i];
    }
    result = merlin_syscall4(8, (int)&name, path_length, (int)cells,
        (int)length);
    free(cells);
    return result;
}

int merlin_fs_mkdir(const char *path)
{
    merlin_falcon_name name;
    int length = merlin_pack_path(&name, path);
    if (length < 0) { return -1; }
    return merlin_syscall4(20, (int)&name, length, 0, 0);
}

int merlin_fs_remove(const char *path, int directory)
{
    merlin_falcon_name name;
    int length = merlin_pack_path(&name, path);
    if (length < 0) { return -1; }
    return merlin_syscall4(directory ? 22 : 21, (int)&name, length, 0, 0);
}

static int merlin_fs_copy_move(const char *source, const char *destination,
    int move)
{
    merlin_falcon_name source_name;
    merlin_falcon_name destination_name;
    int source_length = merlin_pack_path(&source_name, source);
    int destination_length = merlin_pack_path(&destination_name, destination);
    if (source_length < 0 || destination_length < 0) { return -1; }
    return merlin_syscall4(move ? 25 : 24, (int)&source_name, source_length,
        (int)&destination_name, destination_length);
}

int merlin_fs_copy(const char *source, const char *destination)
{
    return merlin_fs_copy_move(source, destination, 0);
}

int merlin_fs_move(const char *source, const char *destination)
{
    return merlin_fs_copy_move(source, destination, 1);
}

int merlin_fs_type(const char *path)
{
    merlin_falcon_name name;
    int length = merlin_pack_path(&name, path);
    if (length < 0) { return -1; }
    return merlin_syscall4(37, (int)&name, length, 0, 0);
}

int merlin_fs_statfs(merlin_fs_statfs_info *info)
{
    if (info == 0) { return -1; }
    return merlin_syscall4(58, (int)info, 0, 0, 0);
}

int merlin_fsck(merlin_fsck_report *report)
{
    if (report == 0) { return -1; }
    return merlin_syscall4(59, (int)report, 0, 0, 0);
}

int merlin_fsck_repair(merlin_fsck_repair_result *result)
{
    if (result == 0) { return -1; }
    result->backup_number = 0xFFFFFFFFu;
    return merlin_syscall4(60, (int)result, 0, 0, 0);
}

int merlin_process_info(int slot, merlin_process_snapshot *snapshot)
{
    if (snapshot == 0 || slot < 0 || slot >= 32) { return -1; }
    snapshot->array_length = 37;
    snapshot->array_type = 0;
    return merlin_syscall4(33, slot, (int)snapshot, 0, 0);
}

int merlin_process_kill(int pid)
{
    return merlin_syscall4(32, pid, 0, 0, 0);
}

int merlin_uptime_seconds(void)
{
    return merlin_syscall4(10, 0, 0, 0, 0);
}

int merlin_network_info_get(merlin_network_info *info)
{
    if (info == 0) { return -1; }
    info->array_length = 20;
    info->array_type = 0;
    return merlin_syscall4(38, (int)info, 0, 0, 0);
}

int merlin_network_dhcp(void)
{
    return merlin_syscall4(39, 0, 0, 0, 0);
}

int merlin_network_ping(const char *ipv4, merlin_ping_result *result)
{
    struct merlin_text_cells {
        unsigned int length;
        unsigned int type;
        int cells[31];
    } text;
    unsigned int length;
    unsigned int i;
    if (ipv4 == 0 || result == 0) { return -1; }
    length = strlen(ipv4);
    if (length == 0 || length > 31) { return -1; }
    text.length = length;
    text.type = 0;
    for (i = 0; i < length; i++) { text.cells[i] = (unsigned char)ipv4[i]; }
    result->array_length = 4;
    result->array_type = 0;
    return merlin_syscall4(40, (int)&text, (int)length, (int)result, 0);
}

int merlin_network_tcp_exchange(const char *host, unsigned int port,
    const void *request, unsigned int request_length,
    void *response, unsigned int response_capacity)
{
    struct merlin_tcp_request {
        unsigned int struct_size;
        const char *host;
        unsigned int host_length;
        unsigned int port;
        const void *send_data;
        unsigned int send_length;
        void *receive_data;
        unsigned int receive_capacity;
    } call;
    unsigned int host_length;
    if (host == 0 || request == 0 || response == 0 || port == 0 ||
        port > 65535u || request_length == 0 || request_length > 480u ||
        response_capacity == 0 || response_capacity > 1048576u) {
        return -1;
    }
    host_length = strlen(host);
    if (host_length == 0 || host_length > 253u) { return -1; }
    call.struct_size = sizeof(call);
    call.host = host;
    call.host_length = host_length;
    call.port = port;
    call.send_data = request;
    call.send_length = request_length;
    call.receive_data = response;
    call.receive_capacity = response_capacity;
    return merlin_syscall4(51, (int)&call, 0, 0, 0);
}

static int merlin_network_tcp_stream_call(int operation, const char *host,
    unsigned int port, void *buffer, unsigned int length,
    unsigned int timeout_ms)
{
    struct merlin_tcp_stream_request {
        unsigned int struct_size;
        unsigned int operation;
        const char *host;
        unsigned int host_length;
        unsigned int port;
        void *buffer;
        unsigned int length;
        unsigned int timeout_ms;
    } call;
    call.struct_size = sizeof(call);
    call.operation = (unsigned int)operation;
    call.host = host;
    call.host_length = host != 0 ? (unsigned int)strlen(host) : 0u;
    call.port = port;
    call.buffer = buffer;
    call.length = length;
    call.timeout_ms = timeout_ms;
    return merlin_syscall4(52, (int)&call, 0, 0, 0);
}

int merlin_network_tcp_connect(const char *host, unsigned int port)
{
    unsigned int length;
    if (host == 0 || port == 0 || port > 65535u) { return -1; }
    length = (unsigned int)strlen(host);
    if (length == 0 || length > 253u) { return -1; }
    return merlin_network_tcp_stream_call(1, host, port, 0, 0, 0);
}

int merlin_network_tcp_send(int handle, const void *data, unsigned int length)
{
    if (handle != 1 || data == 0 || length == 0 || length > 480u) { return -1; }
    return merlin_network_tcp_stream_call(2, 0, 0, (void *)data, length, 0);
}

int merlin_network_tcp_receive(int handle, void *data, unsigned int capacity,
    unsigned int timeout_ms)
{
    if (handle != 1 || data == 0 || capacity == 0 || capacity > 16384u ||
        timeout_ms > 30000u) { return -1; }
    return merlin_network_tcp_stream_call(3, 0, 0, data, capacity, timeout_ms);
}

int merlin_network_tcp_close(int handle)
{
    if (handle != 1) { return -1; }
    return merlin_network_tcp_stream_call(4, 0, 0, 0, 0, 0);
}

int merlin_clock_get(merlin_clock_time *time)
{
    if (time == 0) { return -1; }
    time->array_length = 2;
    time->array_type = 0;
    return merlin_syscall4(43, (int)time, 0, 0, 0);
}

int merlin_spawn(const char *program, const char *argument)
{
    struct merlin_argv_cells {
        unsigned int length;
        unsigned int type;
        int cells[512];
    } argv;
    unsigned int words = 0;
    unsigned int i;
    unsigned int program_length;
    unsigned int argument_length = 0;
    int argc = 1;
    if (program == 0) { return -1; }
    program_length = strlen(program);
    if (program_length == 0 || program_length > 120) { return -1; }
    if (argument != 0 && argument[0] != '\0') {
        argument_length = strlen(argument);
        if (argument_length > 120) { return -1; }
        argc = 2;
    }
    if (program_length + argument_length + (unsigned int)argc > 512) {
        return -1;
    }
    argv.length = program_length + argument_length + (unsigned int)argc;
    argv.type = 0;
    for (i = 0; i < program_length; i++) {
        argv.cells[words++] = (unsigned char)program[i];
    }
    argv.cells[words++] = 0;
    if (argc == 2) {
        for (i = 0; i < argument_length; i++) {
            argv.cells[words++] = (unsigned char)argument[i];
        }
        argv.cells[words++] = 0;
    }
    return merlin_syscall4(26, (int)&argv, (int)words, argc, 2);
}

int merlin_spawn_service(const char *program, const char *log_path)
{
    unsigned int program_length;
    unsigned int log_length;
    if (program == 0 || log_path == 0) { return -1; }
    program_length = strlen(program);
    log_length = strlen(log_path);
    if (program_length == 0 || program_length > 31u ||
        log_length == 0 || log_length > 31u) { return -1; }
    return merlin_syscall4(56, (int)program, (int)program_length,
        (int)log_path, (int)log_length);
}

int merlin_spawn_waitable(const char *program, const char *argument)
{
    struct merlin_argv_cells {
        unsigned int length;
        unsigned int type;
        int cells[512];
    } argv;
    unsigned int words = 0;
    unsigned int i;
    unsigned int program_length;
    unsigned int argument_length = 0;
    int argc = 1;
    if (program == 0) { return -1; }
    program_length = strlen(program);
    if (program_length == 0 || program_length > 120u) { return -1; }
    if (argument != 0 && argument[0] != '\0') {
        argument_length = strlen(argument);
        if (argument_length > 120u) { return -1; }
        argc = 2;
    }
    if (program_length + argument_length + (unsigned int)argc > 512u) {
        return -1;
    }
    argv.length = program_length + argument_length + (unsigned int)argc;
    argv.type = 0;
    for (i = 0; i < program_length; i++) {
        argv.cells[words++] = (unsigned char)program[i];
    }
    argv.cells[words++] = 0;
    if (argc == 2) {
        for (i = 0; i < argument_length; i++) {
            argv.cells[words++] = (unsigned char)argument[i];
        }
        argv.cells[words++] = 0;
    }
    return merlin_syscall4(26, (int)&argv, (int)words, argc, 1);
}

int merlin_waitpid(int pid, int *exit_status)
{
    int status = 0;
    int result;
    if (pid <= 0) { return -1; }
    result = merlin_syscall4(27, pid, (int)&status, 0, 0);
    if (result > 0 && exit_status != 0) { *exit_status = status; }
    return result;
}

int merlin_gui_draw_pixels(int x, int y, int width, int height,
    const unsigned int *rgb_pixels)
{
    merlin_gui_request request;
    if (rgb_pixels == 0 || width <= 0 || height <= 0 ||
        width > 1024 || height > 768 || width * height > 786432) {
        return -1;
    }
    merlin_gui_request_init(&request, 9);
    request.x = x;
    request.y = y;
    request.width = width;
    request.height = height;
    request.text = (const char *)rgb_pixels;
    request.text_length = (unsigned int)(width * height * 4);
    return merlin_gui_submit(&request);
}

static int merlin_gui_path_request(unsigned int operation, const char *path)
{
    merlin_gui_request request;
    unsigned int length;
    if (path == 0) { return -1; }
    length = strlen(path);
    if (length == 0 || length > 31) { return -1; }
    merlin_gui_request_init(&request, operation);
    request.text = path;
    request.text_length = length;
    return merlin_gui_submit(&request);
}

int merlin_desktop_add_icon(const char *path)
{
    return merlin_gui_path_request(10, path);
}

int merlin_desktop_set_wallpaper(const char *png_path)
{
    return merlin_gui_path_request(11, png_path);
}

int merlin_desktop_set_theme(int theme)
{
    merlin_gui_request request;
    if (theme < 0 || theme > 1) { return -1; }
    merlin_gui_request_init(&request, 12);
    request.x = theme;
    return merlin_gui_submit(&request);
}

int merlin_window_open(const char *title, int width, int height)
{
    merlin_gui_request request;
    unsigned int length;
    if (title == 0 || width <= 0 || height <= 0) {
        return -1;
    }
    length = strlen(title);
    if (length == 0 || length > 31) {
        return -1;
    }
    merlin_gui_request_init(&request, 6);
    request.x = width;
    request.y = height;
    request.text = title;
    request.text_length = length;
    return merlin_gui_submit(&request);
}

int merlin_window_poll_event(merlin_window_event *event)
{
    merlin_gui_request request;
    if (event == 0) {
        return -1;
    }
    merlin_gui_request_init(&request, 7);
    request.text = (const char *)event;
    return merlin_gui_submit(&request);
}

int merlin_window_wait_event(merlin_window_event *event)
{
    int result;
    if (event == 0) {
        return -1;
    }
    do {
        result = merlin_window_poll_event(event);
        if (result != 0) {
            return result;
        }
        merlin_sleep_ms(10);
    } while (1);
}

int merlin_window_close(void)
{
    merlin_gui_request request;
    merlin_gui_request_init(&request, 8);
    return merlin_gui_submit(&request);
}

void merlin_yield(void)
{
    int result;
    __asm__ volatile (
        "int $0x80"
        : "=a" (result)
        : "0" (30)
        : "memory", "cc"
    );
    (void)result;
}

int merlin_sleep_ms(unsigned int milliseconds)
{
    int result;
    __asm__ volatile (
        "int $0x80"
        : "=a" (result)
        : "0" (31), "b" ((int)milliseconds)
        : "memory", "cc"
    );
    return result;
}

void *merlin_dlopen(const char *filename)
{
    merlin_falcon_name argument;
    int length = merlin_make_name(&argument, filename);
    int result;
    if (length < 0) {
        return 0;
    }
    __asm__ volatile (
        "int $0x80"
        : "=a" (result)
        : "0" (15), "b" (&argument), "c" (length)
        : "memory"
    );
    return result < 0 ? 0 : (void *)result;
}

void *merlin_dlsym(void *handle, const char *symbol)
{
    merlin_falcon_name argument;
    int length = merlin_make_name(&argument, symbol);
    int result;
    if (length < 0) {
        return 0;
    }
    __asm__ volatile (
        "int $0x80"
        : "=a" (result)
        : "0" (16), "b" (&argument), "c" (length), "d" (handle)
        : "memory"
    );
    return result < 0 ? 0 : (void *)result;
}

int merlin_dlclose(void *handle)
{
    int result;
    __asm__ volatile (
        "int $0x80"
        : "=a" (result)
        : "0" (17), "b" (handle)
        : "memory"
    );
    return result;
}
