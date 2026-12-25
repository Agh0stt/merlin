#include "merlin.h"

#define CONTROL_MAX_ITEMS 64
#define CONTROL_LABEL_CAPACITY 64
#define CONTROL_TEXT_MAX_CAPACITY MERLIN_UI_TEXT_MAX_CAPACITY
#define CONTROL_ROW_HEIGHT 20
#define CONTROL_COMBO_HEIGHT 24
#define CONTROL_COMBO_VISIBLE_ROWS 6
#define CONTROL_GAP 8

#define COLOR_FACE 0xC0C0C0
#define COLOR_WHITE 0xFFFFFF
#define COLOR_LIGHT 0xDFDFDF
#define COLOR_DARK 0x808080
#define COLOR_BLACK 0x000000
#define COLOR_HIGHLIGHT 0x000080

typedef struct ControlItem {
    char label[CONTROL_LABEL_CAPACITY];
    int value;
    int enabled;
} ControlItem;

struct MerlinTextField {
    char *text;
    unsigned int capacity;
    unsigned int length;
    unsigned int cursor;
    unsigned int scroll;
    int x;
    int y;
    int width;
    int height;
    int enabled;
    int read_only;
    int focused;
    MerlinUIStyle style;
    int styled;
};

struct MerlinListBox {
    ControlItem items[CONTROL_MAX_ITEMS];
    int item_count;
    int selected;
    int scroll;
    int x;
    int y;
    int width;
    int height;
    int enabled;
    MerlinUIStyle style;
    int styled;
};

struct MerlinComboBox {
    ControlItem items[CONTROL_MAX_ITEMS];
    int item_count;
    int selected;
    int scroll;
    int x;
    int y;
    int width;
    int enabled;
    int open;
    MerlinUIStyle style;
    int styled;
};

enum ControlType {
    CONTROL_BUTTON = 1,
    CONTROL_TEXT_FIELD = 2,
    CONTROL_LIST_BOX = 3,
    CONTROL_COMBO_BOX = 4
};

typedef struct UIControl {
    enum ControlType type;
    void *widget;
} UIControl;

struct MerlinUIContext {
    UIControl controls[MERLIN_UI_MAX_CONTROLS];
    int count;
    int focus;
};

static int control_copy(char *destination, unsigned int capacity,
    const char *source)
{
    unsigned int length;
    if (destination == 0 || source == 0 || capacity == 0) { return -1; }
    length = strlen(source);
    if (length >= capacity) { return -1; }
    memcpy(destination, source, length + 1);
    return 0;
}

static int control_is_single_line(const char *text)
{
    if (text == 0) { return 0; }
    while (*text != '\0') {
        if (*text == '\r' || *text == '\n') { return 0; }
        text++;
    }
    return 1;
}

static int control_valid_bounds(int x, int y, int width, int height)
{
    return x >= 0 && y >= 0 && width >= 8 && height >= 8 &&
        x <= 4096 && y <= 4096 && width <= 4096 && height <= 4096;
}

static int point_in_rect(int x, int y, int rx, int ry, int width, int height)
{
    return x >= rx && y >= ry && x - rx < width && y - ry < height;
}

static void draw_bevel(int x, int y, int width, int height, int sunken)
{
    if (width < 2 || height < 2) { return; }
    merlin_gui_fill_rect(x, y, width, height, COLOR_DARK);
    merlin_gui_fill_rect(x, y, width - 1, 1,
        sunken ? COLOR_DARK : COLOR_WHITE);
    merlin_gui_fill_rect(x, y, 1, height - 1,
        sunken ? COLOR_DARK : COLOR_WHITE);
    if (width > 3 && height > 3) {
        merlin_gui_fill_rect(x + 1, y + 1, width - 3, 1,
            sunken ? COLOR_DARK : COLOR_LIGHT);
        merlin_gui_fill_rect(x + 1, y + 1, 1, height - 3,
            sunken ? COLOR_DARK : COLOR_LIGHT);
        merlin_gui_fill_rect(x + 1, y + height - 2, width - 2, 1,
            sunken ? COLOR_WHITE : COLOR_DARK);
        merlin_gui_fill_rect(x + width - 2, y + 1, 1, height - 2,
            sunken ? COLOR_WHITE : COLOR_DARK);
    }
}

static void draw_custom_border(int x, int y, int width, int height,
    const MerlinUIStyle *style)
{
    int edge;
    int thickness;
    if (style == 0 || !(style->flags & MERLIN_STYLE_BORDER_COLOR)) return;
    thickness = (style->flags & MERLIN_STYLE_BORDER_WIDTH) ?
        style->border_width : 1;
    for (edge = 0; edge < thickness && edge * 2 < width && edge * 2 < height;
        edge++) {
        merlin_gui_draw_line(x + edge, y + edge,
            x + width - 1 - edge, y + edge, style->border_color);
        merlin_gui_draw_line(x + edge, y + edge,
            x + edge, y + height - 1 - edge, style->border_color);
        merlin_gui_draw_line(x + edge, y + height - 1 - edge,
            x + width - 1 - edge, y + height - 1 - edge, style->border_color);
        merlin_gui_draw_line(x + width - 1 - edge, y + edge,
            x + width - 1 - edge, y + height - 1 - edge,
            style->border_color);
    }
}

static int draw_control_background(int x, int y, int width, int height,
    unsigned int fallback, const MerlinUIStyle *style)
{
    if (style != 0 && (style->flags & MERLIN_STYLE_BGIMAGE)) {
        if (style->bgimage == 0 || style->image_width != width ||
            style->image_height != height) return -1;
        return merlin_gui_draw_pixels(x, y, width, height, style->bgimage);
    }
    if (style != 0 && (style->flags & MERLIN_STYLE_BGCOLOR))
        fallback = style->bgcolor;
    else if (style != 0 && (style->flags & MERLIN_STYLE_CELLBG_COLOR))
        fallback = style->cellbg_color;
    return merlin_gui_fill_rect(x, y, width, height, fallback);
}

static void draw_focus_rect(int x, int y, int width, int height,
    unsigned int color)
{
    int i;
    if (width < 2 || height < 2) { return; }
    for (i = 0; i < width; i += 2) {
        merlin_gui_fill_rect(x + i, y, 1, 1, color);
        merlin_gui_fill_rect(x + i, y + height - 1, 1, 1, color);
    }
    for (i = 0; i < height; i += 2) {
        merlin_gui_fill_rect(x, y + i, 1, 1, color);
        merlin_gui_fill_rect(x + width - 1, y + i, 1, 1, color);
    }
}

static void draw_clipped_text(int x, int y, unsigned int color,
    const char *text, unsigned int length)
{
    char clipped[129];
    unsigned int i;
    if (text == 0 || length == 0) { return; }
    if (length >= sizeof(clipped)) { length = sizeof(clipped) - 1; }
    for (i = 0; i < length; i++) { clipped[i] = text[i]; }
    clipped[length] = '\0';
    merlin_gui_draw_text(x, y, color, clipped);
}

static int visible_rows(int height)
{
    int rows = (height - 4) / CONTROL_ROW_HEIGHT;
    return rows < 1 ? 1 : rows;
}

static int item_find_enabled(const ControlItem *items, int count, int start,
    int direction)
{
    int index = start;
    int attempt;
    if (items == 0 || count <= 0 || direction == 0) { return -1; }
    for (attempt = 0; attempt < count; attempt++) {
        index += direction;
        if (index < 0) { index = count - 1; }
        if (index >= count) { index = 0; }
        if (items[index].enabled) { return index; }
    }
    return -1;
}

static int item_step(ControlItem *items, int count, int *selected,
    int direction, int amount)
{
    int current;
    int moved = 0;
    int steps;
    if (items == 0 || selected == 0 || count <= 0) { return 0; }
    current = *selected;
    for (steps = 0; steps < amount; steps++) {
        int next = item_find_enabled(items, count, current, direction);
        if (next < 0 || next == current) { break; }
        current = next;
        moved++;
    }
    if (moved != 0) { *selected = current; }
    return moved != 0;
}

static void list_keep_selection_visible(MerlinListBox *list)
{
    int rows;
    if (list == 0) { return; }
    rows = visible_rows(list->height);
    if (list->selected >= 0 && list->selected < list->item_count) {
        if (list->selected < list->scroll) { list->scroll = list->selected; }
        if (list->selected >= list->scroll + rows) {
            list->scroll = list->selected - rows + 1;
        }
    }
    if (list->scroll < 0) { list->scroll = 0; }
    if (list->scroll > list->item_count - rows) {
        list->scroll = list->item_count - rows;
    }
    if (list->scroll < 0) { list->scroll = 0; }
}

static void combo_keep_selection_visible(MerlinComboBox *combo)
{
    int rows = CONTROL_COMBO_VISIBLE_ROWS;
    if (combo == 0) { return; }
    if (combo->selected >= 0 && combo->selected < combo->item_count) {
        if (combo->selected < combo->scroll) { combo->scroll = combo->selected; }
        if (combo->selected >= combo->scroll + rows) {
            combo->scroll = combo->selected - rows + 1;
        }
    }
    if (combo->scroll < 0) { combo->scroll = 0; }
    if (combo->scroll > combo->item_count - rows) {
        combo->scroll = combo->item_count - rows;
    }
    if (combo->scroll < 0) { combo->scroll = 0; }
}

MerlinTextField *NewTextField(int x, int y, int width, int height,
    const char *initial_value, unsigned int capacity)
{
    MerlinTextField *field;
    unsigned int length;
    if (!control_valid_bounds(x, y, width, height) || width < 24 ||
        height < 20 || initial_value == 0 ||
        !control_is_single_line(initial_value) ||
        capacity < 2 || capacity > CONTROL_TEXT_MAX_CAPACITY) { return 0; }
    length = strlen(initial_value);
    if (length >= capacity) { return 0; }
    field = (MerlinTextField *)calloc(1, sizeof(*field));
    if (field == 0) { return 0; }
    field->text = (char *)malloc(capacity);
    if (field->text == 0) { free(field); return 0; }
    memcpy(field->text, initial_value, length + 1);
    field->capacity = capacity;
    field->length = length;
    field->cursor = length;
    field->x = x;
    field->y = y;
    field->width = width;
    field->height = height;
    field->enabled = 1;
    return field;
}

int TextFieldSetValue(MerlinTextField *field, const char *value)
{
    unsigned int length;
    if (field == 0 || field->text == 0 || value == 0 ||
        !control_is_single_line(value)) { return -1; }
    length = strlen(value);
    if (length >= field->capacity) { return -1; }
    memcpy(field->text, value, length + 1);
    field->length = length;
    field->cursor = length;
    field->scroll = 0;
    return 0;
}

const char *TextFieldGetValue(const MerlinTextField *field)
{
    return field == 0 ? 0 : field->text;
}

int TextFieldSetReadOnly(MerlinTextField *field, int read_only)
{
    if (field == 0) { return -1; }
    field->read_only = read_only != 0;
    return 0;
}

int TextFieldSetEnabled(MerlinTextField *field, int enabled)
{
    if (field == 0) { return -1; }
    field->enabled = enabled != 0;
    if (!field->enabled) { field->focused = 0; }
    return 0;
}

int TextFieldSetBounds(MerlinTextField *field, int x, int y,
    int width, int height)
{
    if (field == 0 || !control_valid_bounds(x, y, width, height) ||
        width < 24 || height < 20) {
        return -1;
    }
    field->x = x; field->y = y; field->width = width; field->height = height;
    return 0;
}

int TextFieldSetStyle(MerlinTextField *field, const MerlinUIStyle *style)
{
    if (field == 0 || style == 0 || style->padding < 0 ||
        style->padding > 256 || style->border_width < 0 ||
        style->border_width > 16 ||
        ((style->flags & MERLIN_STYLE_BGIMAGE) &&
         (style->bgimage == 0 || style->image_width != field->width ||
          style->image_height != field->height))) return -1;
    field->style = *style;
    field->styled = 1;
    return 0;
}

int TextFieldDraw(MerlinTextField *field)
{
    unsigned int first;
    unsigned int chars;
    unsigned int max_chars;
    int text_y;
    int text_x;
    int inner_width;
    int text_padding;
    unsigned int text_color;
    if (field == 0 || field->text == 0 ||
        !control_valid_bounds(field->x, field->y, field->width,
            field->height)) { return -1; }
    if (field->styled && (field->style.flags & MERLIN_STYLE_BGIMAGE)) {
        if (merlin_gui_draw_pixels(field->x, field->y, field->width,
            field->height, field->style.bgimage) < 0) return -1;
    } else {
        draw_bevel(field->x, field->y, field->width, field->height, 1);
        draw_control_background(field->x + 2, field->y + 2,
            field->width - 4, field->height - 4, COLOR_WHITE,
            field->styled ? &field->style : 0);
    }
    draw_custom_border(field->x, field->y, field->width, field->height,
        field->styled ? &field->style : 0);
    text_padding = field->styled && (field->style.flags & MERLIN_STYLE_PADDING) ?
        field->style.padding : 6;
    inner_width = field->width - 2 * text_padding;
    if (inner_width < 8) inner_width = 8;
    max_chars = (unsigned int)(inner_width / 8);
    if (max_chars == 0) { max_chars = 1; }
    if (max_chars > 128) { max_chars = 128; }
    if (field->focused && field->cursor < field->scroll) {
        field->scroll = field->cursor;
    }
    if (field->focused && field->cursor > field->scroll + max_chars) {
        field->scroll = field->cursor - max_chars;
    }
    if (field->scroll > field->length) { field->scroll = field->length; }
    first = field->scroll;
    chars = field->length - first;
    if (chars > max_chars) { chars = max_chars; }
    text_y = field->y + (field->height - 16) / 2;
    text_x = field->x + text_padding;
    if (field->styled && (field->style.flags & MERLIN_STYLE_VERTICAL_ALIGN)) {
        if (field->style.vertical_align == MERLIN_VERTICAL_ALIGN_TOP)
            text_y = field->y + 3;
        else if (field->style.vertical_align == MERLIN_VERTICAL_ALIGN_BOTTOM)
            text_y = field->y + field->height - 19;
    }
    if (!field->focused && field->styled &&
        (field->style.flags & MERLIN_STYLE_TEXT_ALIGN)) {
        int text_width = (int)chars * 8;
        if (field->style.text_align == MERLIN_TEXT_ALIGN_CENTER)
            text_x += (inner_width - text_width) / 2;
        else if (field->style.text_align == MERLIN_TEXT_ALIGN_RIGHT)
            text_x += inner_width - text_width;
    }
    if (text_x < field->x + 2) text_x = field->x + 2;
    text_color = field->enabled ? COLOR_BLACK : COLOR_DARK;
    if (field->styled && field->enabled &&
        (field->style.flags & MERLIN_STYLE_TEXT_COLOR))
        text_color = field->style.text_color;
    draw_clipped_text(text_x, text_y, text_color, field->text + first, chars);
    if (field->styled && (field->style.flags & MERLIN_STYLE_FONT_BOLD))
        draw_clipped_text(text_x + 1, text_y, text_color,
            field->text + first, chars);
    if (field->focused && field->enabled && !field->read_only) {
        int caret_x = field->x + text_padding + (int)(field->cursor - first) * 8;
        if (caret_x >= field->x + 4 && caret_x < field->x + field->width - 4) {
            merlin_gui_fill_rect(caret_x, field->y + 5, 1,
                field->height - 10, COLOR_BLACK);
        }
    }
    return 0;
}

void TextFieldDestroy(MerlinTextField *field)
{
    if (field != 0) {
        free(field->text);
        free(field);
    }
}

MerlinListBox *NewListBox(int x, int y, int width, int height)
{
    MerlinListBox *list;
    if (!control_valid_bounds(x, y, width, height) || width < 24 ||
        height < 24) { return 0; }
    list = (MerlinListBox *)calloc(1, sizeof(*list));
    if (list == 0) { return 0; }
    list->x = x; list->y = y; list->width = width; list->height = height;
    list->enabled = 1;
    list->selected = -1;
    return list;
}

int ListBoxAddItem(MerlinListBox *list, const char *label, int value)
{
    ControlItem *item;
    if (list == 0 || label == 0 || label[0] == '\0' ||
        list->item_count >= CONTROL_MAX_ITEMS ||
        strlen(label) >= CONTROL_LABEL_CAPACITY) { return -1; }
    item = &list->items[list->item_count];
    if (control_copy(item->label, sizeof(item->label), label) < 0) {
        return -1;
    }
    item->value = value;
    item->enabled = 1;
    if (list->selected < 0) { list->selected = list->item_count; }
    list->item_count++;
    return list->item_count - 1;
}

int ListBoxSetItemEnabled(MerlinListBox *list, unsigned int index,
    int enabled)
{
    if (list == 0 || index >= (unsigned int)list->item_count) { return -1; }
    list->items[index].enabled = enabled != 0;
    if (!list->items[index].enabled && list->selected == (int)index) {
        list->selected = item_find_enabled(list->items, list->item_count,
            list->selected, 1);
        list_keep_selection_visible(list);
    }
    return 0;
}

int ListBoxSetSelected(MerlinListBox *list, int index)
{
    if (list == 0 || index < -1 || index >= list->item_count ||
        (index >= 0 && !list->items[index].enabled)) { return -1; }
    list->selected = index;
    list_keep_selection_visible(list);
    return 0;
}

int ListBoxGetSelectedIndex(const MerlinListBox *list)
{
    return list == 0 ? -1 : list->selected;
}

int ListBoxGetSelectedValue(const MerlinListBox *list, int *value)
{
    if (list == 0 || value == 0 || list->selected < 0 ||
        list->selected >= list->item_count) { return -1; }
    *value = list->items[list->selected].value;
    return 0;
}

int ListBoxSetEnabled(MerlinListBox *list, int enabled)
{
    if (list == 0) { return -1; }
    list->enabled = enabled != 0;
    return 0;
}

int ListBoxSetBounds(MerlinListBox *list, int x, int y,
    int width, int height)
{
    if (list == 0 || !control_valid_bounds(x, y, width, height) ||
        width < 24 || height < 24) { return -1; }
    list->x = x; list->y = y; list->width = width; list->height = height;
    list_keep_selection_visible(list);
    return 0;
}

int ListBoxSetStyle(MerlinListBox *list, const MerlinUIStyle *style)
{
    if (list == 0 || style == 0 || style->padding < 0 ||
        style->padding > 256 || style->border_width < 0 ||
        style->border_width > 16 ||
        ((style->flags & MERLIN_STYLE_BGIMAGE) &&
         (style->bgimage == 0 || style->image_width != list->width ||
          style->image_height != list->height))) return -1;
    list->style = *style;
    list->styled = 1;
    return 0;
}

int ListBoxScroll(MerlinListBox *list, int rows)
{
    int max_scroll;
    if (list == 0) { return -1; }
    max_scroll = list->item_count - visible_rows(list->height);
    if (max_scroll < 0) { max_scroll = 0; }
    if (rows > max_scroll - list->scroll) { list->scroll = max_scroll; }
    else if (rows < -list->scroll) { list->scroll = 0; }
    else { list->scroll += rows; }
    if (list->scroll < 0) { list->scroll = 0; }
    if (list->scroll > max_scroll) { list->scroll = max_scroll; }
    return 0;
}

int ListBoxDraw(MerlinListBox *list)
{
    int rows;
    int row;
    int text_padding;
    if (list == 0 || !control_valid_bounds(list->x, list->y,
        list->width, list->height)) { return -1; }
    if (list->styled && (list->style.flags & MERLIN_STYLE_BGIMAGE)) {
        if (merlin_gui_draw_pixels(list->x, list->y, list->width,
            list->height, list->style.bgimage) < 0) return -1;
    } else {
        draw_bevel(list->x, list->y, list->width, list->height, 1);
        draw_control_background(list->x + 2, list->y + 2,
            list->width - 4, list->height - 4, COLOR_WHITE,
            list->styled ? &list->style : 0);
    }
    draw_custom_border(list->x, list->y, list->width, list->height,
        list->styled ? &list->style : 0);
    rows = visible_rows(list->height);
    text_padding = list->styled && (list->style.flags & MERLIN_STYLE_PADDING) ?
        list->style.padding : 7;
    for (row = 0; row < rows; row++) {
        int index = list->scroll + row;
        int y = list->y + 2 + row * CONTROL_ROW_HEIGHT;
        int selected = index == list->selected;
        unsigned int color;
        if (y + CONTROL_ROW_HEIGHT > list->y + list->height - 2) { break; }
        if (index >= list->item_count) { break; }
        color = selected && list->enabled ? COLOR_WHITE :
            (list->items[index].enabled && list->enabled ? COLOR_BLACK : COLOR_DARK);
        if (selected && list->enabled) {
            merlin_gui_fill_rect(list->x + 3, y, list->width - 6,
                CONTROL_ROW_HEIGHT,
                list->styled && (list->style.flags & MERLIN_STYLE_SELECTION_BGCOLOR) ?
                    list->style.selection_bgcolor :
                (list->styled && (list->style.flags & MERLIN_STYLE_CELLBG_COLOR) ?
                    list->style.cellbg_color : COLOR_HIGHLIGHT));
            if (list->styled && (list->style.flags & MERLIN_STYLE_TEXT_HIGHLIGHT_COLOR))
                color = list->style.text_highlight_color;
            else if (list->styled && (list->style.flags & MERLIN_STYLE_CELL_TEXT_HIGHLIGHT_COLOR))
                color = list->style.cell_text_highlight_color;
        }
        {
        unsigned int max_text = (unsigned int)((list->width - 2 * text_padding) / 8);
        unsigned int text_length = (unsigned int)strlen(list->items[index].label);
        int text_x = list->x + text_padding;
        int text_y = y + 2;
        if (text_length > max_text) text_length = max_text;
        if (list->styled && (list->style.flags & MERLIN_STYLE_TEXT_ALIGN)) {
            int text_width = (int)text_length * 8;
            if (list->style.text_align == MERLIN_TEXT_ALIGN_CENTER)
                text_x += ((int)max_text * 8 - text_width) / 2;
            else if (list->style.text_align == MERLIN_TEXT_ALIGN_RIGHT)
                text_x += (int)max_text * 8 - text_width;
        }
        if (list->styled && (list->style.flags & MERLIN_STYLE_VERTICAL_ALIGN)) {
            if (list->style.vertical_align == MERLIN_VERTICAL_ALIGN_TOP) text_y = y;
            else if (list->style.vertical_align == MERLIN_VERTICAL_ALIGN_BOTTOM) text_y = y + CONTROL_ROW_HEIGHT - 16;
        }
        draw_clipped_text(text_x, text_y,
            list->styled && !selected && (list->style.flags & MERLIN_STYLE_TEXT_COLOR) ?
                list->style.text_color : color,
            list->items[index].label,
            text_length);
        if (list->styled && (list->style.flags & MERLIN_STYLE_FONT_BOLD))
            draw_clipped_text(text_x + 1, text_y, color,
                list->items[index].label,
                text_length);
        }
    }
    return 0;
}

void ListBoxDestroy(MerlinListBox *list)
{
    if (list != 0) { free(list); }
}

MerlinComboBox *NewComboBox(int x, int y, int width)
{
    MerlinComboBox *combo;
    if (!control_valid_bounds(x, y, width, CONTROL_COMBO_HEIGHT) || width < 40) {
        return 0;
    }
    combo = (MerlinComboBox *)calloc(1, sizeof(*combo));
    if (combo == 0) { return 0; }
    combo->x = x; combo->y = y; combo->width = width;
    combo->enabled = 1;
    combo->selected = -1;
    return combo;
}

int ComboBoxAddItem(MerlinComboBox *combo, const char *label, int value)
{
    ControlItem *item;
    if (combo == 0 || label == 0 || label[0] == '\0' ||
        combo->item_count >= CONTROL_MAX_ITEMS ||
        strlen(label) >= CONTROL_LABEL_CAPACITY) { return -1; }
    item = &combo->items[combo->item_count];
    if (control_copy(item->label, sizeof(item->label), label) < 0) { return -1; }
    item->value = value;
    item->enabled = 1;
    if (combo->selected < 0) { combo->selected = combo->item_count; }
    combo->item_count++;
    return combo->item_count - 1;
}

int ComboBoxSetItemEnabled(MerlinComboBox *combo, unsigned int index,
    int enabled)
{
    if (combo == 0 || index >= (unsigned int)combo->item_count) { return -1; }
    combo->items[index].enabled = enabled != 0;
    if (!combo->items[index].enabled && combo->selected == (int)index) {
        combo->selected = item_find_enabled(combo->items, combo->item_count,
            combo->selected, 1);
    }
    return 0;
}

int ComboBoxSetSelected(MerlinComboBox *combo, int index)
{
    if (combo == 0 || index < -1 || index >= combo->item_count ||
        (index >= 0 && !combo->items[index].enabled)) { return -1; }
    combo->selected = index;
    combo_keep_selection_visible(combo);
    return 0;
}

int ComboBoxGetSelectedIndex(const MerlinComboBox *combo)
{
    return combo == 0 ? -1 : combo->selected;
}

int ComboBoxGetSelectedValue(const MerlinComboBox *combo, int *value)
{
    if (combo == 0 || value == 0 || combo->selected < 0 ||
        combo->selected >= combo->item_count) { return -1; }
    *value = combo->items[combo->selected].value;
    return 0;
}

int ComboBoxSetEnabled(MerlinComboBox *combo, int enabled)
{
    if (combo == 0) { return -1; }
    combo->enabled = enabled != 0;
    if (!combo->enabled) { combo->open = 0; }
    return 0;
}

int ComboBoxSetBounds(MerlinComboBox *combo, int x, int y, int width)
{
    if (combo == 0 || !control_valid_bounds(x, y, width,
        CONTROL_COMBO_HEIGHT) || width < 40) { return -1; }
    combo->x = x; combo->y = y; combo->width = width;
    return 0;
}

int ComboBoxSetStyle(MerlinComboBox *combo, const MerlinUIStyle *style)
{
    if (combo == 0 || style == 0 || style->padding < 0 ||
        style->padding > 256 || style->border_width < 0 ||
        style->border_width > 16 ||
        ((style->flags & MERLIN_STYLE_BGIMAGE) &&
         (style->bgimage == 0 || style->image_width != combo->width ||
          style->image_height != CONTROL_COMBO_HEIGHT))) return -1;
    combo->style = *style;
    combo->styled = 1;
    return 0;
}

static int combo_dropdown_geometry(const MerlinComboBox *combo,
    int *x, int *y, int *height, int *rows)
{
    merlin_display_info display;
    int count;
    if (combo == 0 || x == 0 || y == 0 || height == 0 || rows == 0 ||
        merlin_gui_get_info(&display) < 0) { return -1; }
    count = combo->item_count - combo->scroll;
    if (count > CONTROL_COMBO_VISIBLE_ROWS) { count = CONTROL_COMBO_VISIBLE_ROWS; }
    if (count <= 0) { return -1; }
    *rows = count;
    *height = count * CONTROL_ROW_HEIGHT + 4;
    *x = combo->x;
    *y = combo->y + CONTROL_COMBO_HEIGHT;
    if (*y + *height > (int)display.height) {
        *y = combo->y - *height;
    }
    if (*y < 0) { *y = 0; }
    if (*x + combo->width > (int)display.width) {
        *x = (int)display.width - combo->width;
    }
    if (*x < 0) { *x = 0; }
    return 0;
}

int ComboBoxDraw(MerlinComboBox *combo)
{
    const char *label = "";
    int arrow_width = 20;
    int text_chars;
    int text_x;
    int text_y;
    if (combo == 0 || !control_valid_bounds(combo->x, combo->y,
        combo->width, CONTROL_COMBO_HEIGHT)) { return -1; }
    if (combo->selected >= 0 && combo->selected < combo->item_count) {
        label = combo->items[combo->selected].label;
    }
    draw_bevel(combo->x, combo->y, combo->width, CONTROL_COMBO_HEIGHT,
        combo->open);
    if (combo->styled && (combo->style.flags & MERLIN_STYLE_BGIMAGE))
        merlin_gui_draw_pixels(combo->x, combo->y, combo->width,
            CONTROL_COMBO_HEIGHT, combo->style.bgimage);
    if (!(combo->styled && (combo->style.flags & MERLIN_STYLE_BGIMAGE)))
        merlin_gui_fill_rect(combo->x + 2, combo->y + 2,
            combo->width - arrow_width - 3, CONTROL_COMBO_HEIGHT - 4,
            combo->styled && (combo->style.flags & MERLIN_STYLE_BGCOLOR) ?
                combo->style.bgcolor :
            (combo->styled && (combo->style.flags & MERLIN_STYLE_CELLBG_COLOR) ?
                combo->style.cellbg_color : COLOR_WHITE));
    merlin_gui_fill_rect(combo->x + combo->width - arrow_width - 1,
        combo->y + 2, arrow_width - 2, CONTROL_COMBO_HEIGHT - 4, COLOR_FACE);
    text_chars = (combo->width - arrow_width - 12) / 8;
    if (text_chars < 0) { text_chars = 0; }
    text_x = combo->x + (combo->styled && (combo->style.flags & MERLIN_STYLE_PADDING) ?
        combo->style.padding : 6);
    text_y = combo->y + (CONTROL_COMBO_HEIGHT - 16) / 2;
    if (combo->styled && (combo->style.flags & MERLIN_STYLE_TEXT_ALIGN)) {
        int label_width = (int)strlen(label) * 8;
        int available = combo->width - arrow_width - 2 * (text_x - combo->x) - 4;
        if (label_width > available) label_width = available;
        if (combo->style.text_align == MERLIN_TEXT_ALIGN_CENTER)
            text_x += (available - label_width) / 2;
        else if (combo->style.text_align == MERLIN_TEXT_ALIGN_RIGHT)
            text_x += available - label_width;
    }
    if (combo->styled && (combo->style.flags & MERLIN_STYLE_VERTICAL_ALIGN)) {
        if (combo->style.vertical_align == MERLIN_VERTICAL_ALIGN_TOP) text_y = combo->y + 2;
        else if (combo->style.vertical_align == MERLIN_VERTICAL_ALIGN_BOTTOM)
            text_y = combo->y + CONTROL_COMBO_HEIGHT - 18;
    }
    draw_clipped_text(text_x, text_y,
        combo->enabled && combo->styled && (combo->style.flags & MERLIN_STYLE_TEXT_COLOR) ?
            combo->style.text_color : (combo->enabled ? COLOR_BLACK : COLOR_DARK), label,
        (unsigned int)text_chars);
    if (combo->styled && (combo->style.flags & MERLIN_STYLE_FONT_BOLD))
        draw_clipped_text(text_x + 1, text_y,
            combo->enabled && (combo->style.flags & MERLIN_STYLE_TEXT_COLOR) ?
                combo->style.text_color : COLOR_BLACK, label,
            (unsigned int)text_chars);
    draw_custom_border(combo->x, combo->y, combo->width,
        CONTROL_COMBO_HEIGHT, combo->styled ? &combo->style : 0);
    merlin_gui_draw_line(combo->x + combo->width - 15, combo->y + 9,
        combo->x + combo->width - 7, combo->y + 9, COLOR_BLACK);
    merlin_gui_draw_line(combo->x + combo->width - 14, combo->y + 10,
        combo->x + combo->width - 8, combo->y + 10, COLOR_BLACK);
    merlin_gui_draw_line(combo->x + combo->width - 13, combo->y + 11,
        combo->x + combo->width - 9, combo->y + 11, COLOR_BLACK);
    if (combo->open) {
        int x, y, height, rows, row;
        if (combo_dropdown_geometry(combo, &x, &y, &height, &rows) < 0) {
            combo->open = 0;
            return 0;
        }
        draw_bevel(x, y, combo->width, height, 0);
        merlin_gui_fill_rect(x + 2, y + 2, combo->width - 4,
            height - 4, combo->styled && (combo->style.flags & MERLIN_STYLE_BGCOLOR) ?
                combo->style.bgcolor :
            (combo->styled && (combo->style.flags & MERLIN_STYLE_CELLBG_COLOR) ?
                combo->style.cellbg_color : COLOR_WHITE));
        for (row = 0; row < rows; row++) {
            int index = combo->scroll + row;
            int row_y = y + 2 + row * CONTROL_ROW_HEIGHT;
            unsigned int color = combo->items[index].enabled ? COLOR_BLACK : COLOR_DARK;
            if (index == combo->selected && combo->enabled) {
                merlin_gui_fill_rect(x + 2, row_y, combo->width - 4,
                    CONTROL_ROW_HEIGHT,
                    combo->styled && (combo->style.flags & MERLIN_STYLE_SELECTION_BGCOLOR) ?
                        combo->style.selection_bgcolor :
                    (combo->styled && (combo->style.flags & MERLIN_STYLE_CELLBG_COLOR) ?
                        combo->style.cellbg_color : COLOR_HIGHLIGHT));
                color = combo->styled && (combo->style.flags & MERLIN_STYLE_TEXT_HIGHLIGHT_COLOR) ?
                    combo->style.text_highlight_color : COLOR_WHITE;
                if (combo->styled && (combo->style.flags & MERLIN_STYLE_CELL_TEXT_HIGHLIGHT_COLOR))
                    color = combo->style.cell_text_highlight_color;
            }
            {
            int item_x = x + (combo->styled && (combo->style.flags & MERLIN_STYLE_PADDING) ?
                combo->style.padding : 6);
            int item_y = row_y + 2;
            unsigned int max_item_chars = (unsigned int)((combo->width -
                2 * (item_x - x) - 4) / 8);
            unsigned int item_chars = (unsigned int)strlen(combo->items[index].label);
            if (item_chars > max_item_chars) item_chars = max_item_chars;
            if (combo->styled && (combo->style.flags & MERLIN_STYLE_TEXT_ALIGN)) {
                int item_width = (int)item_chars * 8;
                if (combo->style.text_align == MERLIN_TEXT_ALIGN_CENTER)
                    item_x += ((int)max_item_chars * 8 - item_width) / 2;
                else if (combo->style.text_align == MERLIN_TEXT_ALIGN_RIGHT)
                    item_x += (int)max_item_chars * 8 - item_width;
            }
            if (combo->styled && (combo->style.flags & MERLIN_STYLE_VERTICAL_ALIGN)) {
                if (combo->style.vertical_align == MERLIN_VERTICAL_ALIGN_TOP) item_y = row_y;
                else if (combo->style.vertical_align == MERLIN_VERTICAL_ALIGN_BOTTOM)
                    item_y = row_y + CONTROL_ROW_HEIGHT - 16;
            }
            draw_clipped_text(item_x, item_y,
                combo->styled && index != combo->selected &&
                    (combo->style.flags & MERLIN_STYLE_TEXT_COLOR) ?
                    combo->style.text_color : color,
                combo->items[index].label,
                item_chars);
            if (combo->styled && (combo->style.flags & MERLIN_STYLE_FONT_BOLD))
                draw_clipped_text(item_x + 1, item_y, color,
                    combo->items[index].label,
                    item_chars);
            }
        }
    }
    return 0;
}

void ComboBoxDestroy(MerlinComboBox *combo)
{
    if (combo != 0) { free(combo); }
}

MerlinUIContext *NewUIContext(void)
{
    MerlinUIContext *context = (MerlinUIContext *)calloc(1, sizeof(*context));
    if (context != 0) { context->focus = -1; }
    return context;
}

static int ui_add_control(MerlinUIContext *context, enum ControlType type,
    void *widget)
{
    int i;
    if (context == 0 || widget == 0 || context->count >= MERLIN_UI_MAX_CONTROLS) {
        return -1;
    }
    for (i = 0; i < context->count; i++) {
        if (context->controls[i].widget == widget) { return -1; }
    }
    context->controls[context->count].type = type;
    context->controls[context->count].widget = widget;
    return context->count++;
}

int UIAddButton(MerlinUIContext *context, NewButton *button)
{
    if (button == 0 || button->label == 0 || button->width < 8 ||
        button->height < 8) { return -1; }
    return ui_add_control(context, CONTROL_BUTTON, button);
}

int UIAddTextField(MerlinUIContext *context, MerlinTextField *field)
{
    return ui_add_control(context, CONTROL_TEXT_FIELD, field);
}

int UIAddListBox(MerlinUIContext *context, MerlinListBox *list)
{
    return ui_add_control(context, CONTROL_LIST_BOX, list);
}

int UIAddComboBox(MerlinUIContext *context, MerlinComboBox *combo)
{
    return ui_add_control(context, CONTROL_COMBO_BOX, combo);
}

static int control_is_enabled(const UIControl *control)
{
    if (control == 0 || control->widget == 0) { return 0; }
    switch (control->type) {
    case CONTROL_BUTTON: {
        const NewButton *button = (const NewButton *)control->widget;
        return !(button->flags & (MERLIN_BUTTON_DISABLED |
            MERLIN_BUTTON_NONCLICKABLE));
    }
    case CONTROL_TEXT_FIELD:
        return ((const MerlinTextField *)control->widget)->enabled;
    case CONTROL_LIST_BOX:
        return ((const MerlinListBox *)control->widget)->enabled;
    case CONTROL_COMBO_BOX:
        return ((const MerlinComboBox *)control->widget)->enabled;
    default:
        return 0;
    }
}

int UISetFocus(MerlinUIContext *context, int control_index)
{
    int old_focus;
    if (context == 0 || control_index < -1 || control_index >= context->count ||
        (control_index >= 0 && !control_is_enabled(&context->controls[control_index]))) {
        return -1;
    }
    old_focus = context->focus;
    if (old_focus >= 0 && old_focus < context->count &&
        context->controls[old_focus].type == CONTROL_TEXT_FIELD) {
        ((MerlinTextField *)context->controls[old_focus].widget)->focused = 0;
    }
    context->focus = control_index;
    if (old_focus != control_index) {
        int i;
        for (i = 0; i < context->count; i++) {
            if (i != control_index &&
                context->controls[i].type == CONTROL_COMBO_BOX) {
                ((MerlinComboBox *)context->controls[i].widget)->open = 0;
            }
        }
    }
    if (control_index >= 0 &&
        context->controls[control_index].type == CONTROL_TEXT_FIELD) {
        ((MerlinTextField *)context->controls[control_index].widget)->focused = 1;
    }
    return 0;
}

int UIGetFocus(const MerlinUIContext *context)
{
    return context == 0 ? -1 : context->focus;
}

static int ui_focus_step(MerlinUIContext *context, int direction)
{
    int index;
    int attempt;
    if (context == 0 || context->count == 0) { return -1; }
    index = context->focus;
    for (attempt = 0; attempt < context->count; attempt++) {
        index += direction;
        if (index < 0) { index = context->count - 1; }
        if (index >= context->count) { index = 0; }
        if (control_is_enabled(&context->controls[index])) {
            if (index == context->focus) { return -1; }
            UISetFocus(context, index);
            return index;
        }
    }
    return -1;
}

static int control_hit_test(const UIControl *control, int x, int y)
{
    if (control == 0 || control->widget == 0) { return 0; }
    switch (control->type) {
    case CONTROL_BUTTON: {
        const NewButton *b = (const NewButton *)control->widget;
        return point_in_rect(x, y, b->x, b->y, b->width, b->height);
    }
    case CONTROL_TEXT_FIELD: {
        const MerlinTextField *f = (const MerlinTextField *)control->widget;
        return point_in_rect(x, y, f->x, f->y, f->width, f->height);
    }
    case CONTROL_LIST_BOX: {
        const MerlinListBox *l = (const MerlinListBox *)control->widget;
        return point_in_rect(x, y, l->x, l->y, l->width, l->height);
    }
    case CONTROL_COMBO_BOX: {
        const MerlinComboBox *c = (const MerlinComboBox *)control->widget;
        int dx, dy, height, rows;
        if (point_in_rect(x, y, c->x, c->y, c->width, CONTROL_COMBO_HEIGHT)) {
            return 1;
        }
        return c->open && combo_dropdown_geometry(c, &dx, &dy, &height, &rows) == 0 &&
            point_in_rect(x, y, dx, dy, c->width, height);
    }
    default:
        return 0;
    }
}

static int field_handle_key(MerlinTextField *field,
    const merlin_window_event *event)
{
    unsigned int cursor;
    int key;
    if (field == 0 || event == 0 || !field->enabled) { return 0; }
    key = event->key;
    cursor = field->cursor;
    if (event->scancode == 0x4B || key == 37) {
        if (field->cursor > 0) { field->cursor--; return 1; }
        return 0;
    }
    if (event->scancode == 0x4D || key == 39) {
        if (field->cursor < field->length) { field->cursor++; return 1; }
        return 0;
    }
    if (event->scancode == 0x47 || key == 36) {
        field->cursor = 0; return cursor != 0;
    }
    if (event->scancode == 0x4F || key == 35) {
        field->cursor = field->length; return cursor != field->cursor;
    }
    if (field->read_only) { return 0; }
    if ((key == 8 || event->scancode == 0x0E) && field->cursor > 0) {
        memmove(field->text + field->cursor - 1, field->text + field->cursor,
            field->length - field->cursor + 1);
        field->cursor--; field->length--;
        return 1;
    }
    if ((key == 127 || event->scancode == 0x53) && field->cursor < field->length) {
        memmove(field->text + field->cursor, field->text + field->cursor + 1,
            field->length - field->cursor);
        field->length--;
        return 1;
    }
    if ((event->modifiers & (MERLIN_MOD_CTRL | MERLIN_MOD_ALT)) == 0 &&
        key >= 32 && key <= 126 && field->length + 1 < field->capacity) {
        memmove(field->text + field->cursor + 1, field->text + field->cursor,
            field->length - field->cursor + 1);
        field->text[field->cursor++] = (char)key;
        field->length++;
        return 1;
    }
    return 0;
}

static int list_row_at(const MerlinListBox *list, int x, int y)
{
    int row;
    int index;
    if (list == 0 || !point_in_rect(x, y, list->x + 3, list->y + 2,
        list->width - 6, list->height - 4)) { return -1; }
    row = (y - (list->y + 2)) / CONTROL_ROW_HEIGHT;
    index = list->scroll + row;
    if (row >= visible_rows(list->height) || index >= list->item_count ||
        index < 0 || !list->items[index].enabled) { return -1; }
    return index;
}

static int combo_row_at(const MerlinComboBox *combo, int x, int y)
{
    int dx, dy, height, rows;
    int row;
    int index;
    if (combo == 0 || !combo->open ||
        combo_dropdown_geometry(combo, &dx, &dy, &height, &rows) < 0 ||
        !point_in_rect(x, y, dx + 2, dy + 2, combo->width - 4, height - 4)) {
        return -1;
    }
    row = (y - (dy + 2)) / CONTROL_ROW_HEIGHT;
    if (row < 0 || row >= rows) { return -1; }
    index = combo->scroll + row;
    if (index >= combo->item_count || !combo->items[index].enabled) { return -1; }
    return index;
}

static int ui_activate_button(MerlinUIContext *context, int index)
{
    NewButton *button;
    int i;
    if (context == 0 || index < 0 || index >= context->count ||
        context->controls[index].type != CONTROL_BUTTON) { return -1; }
    button = (NewButton *)context->controls[index].widget;
    if (!control_is_enabled(&context->controls[index])) { return 0; }
    if ((button->flags & MERLIN_BUTTON_EXTENDED) != 0) {
        if (button->type == MERLIN_BUTTON_TYPE_TOGGLE ||
            button->type == MERLIN_BUTTON_TYPE_CHECKBOX) {
            merlin_gui_button_set_checked(button, !button->checked);
        } else if (button->type == MERLIN_BUTTON_TYPE_RADIO) {
            for (i = 0; i < context->count; i++) {
                NewButton *other;
                if (context->controls[i].type != CONTROL_BUTTON) { continue; }
                other = (NewButton *)context->controls[i].widget;
                if ((other->flags & MERLIN_BUTTON_EXTENDED) != 0 &&
                    other->type == MERLIN_BUTTON_TYPE_RADIO &&
                    other->group == button->group) {
                    merlin_gui_button_set_checked(other, other == button);
                }
            }
        }
        button->hovered = 0;
        button->pressed = 0;
        button->state = button->checked ? MERLIN_BUTTON_STATE_CHECKED :
            MERLIN_BUTTON_STATE_IDLE;
    }
    return 1;
}

static void ui_select_radio(MerlinUIContext *context, int index)
{
    NewButton *selected;
    int i;
    if (context == 0 || index < 0 || index >= context->count ||
        context->controls[index].type != CONTROL_BUTTON) { return; }
    selected = (NewButton *)context->controls[index].widget;
    if ((selected->flags & MERLIN_BUTTON_EXTENDED) == 0 ||
        selected->type != MERLIN_BUTTON_TYPE_RADIO) { return; }
    for (i = 0; i < context->count; i++) {
        NewButton *other;
        if (context->controls[i].type != CONTROL_BUTTON) { continue; }
        other = (NewButton *)context->controls[i].widget;
        if ((other->flags & MERLIN_BUTTON_EXTENDED) != 0 &&
            other->type == MERLIN_BUTTON_TYPE_RADIO &&
            other->group == selected->group) {
            merlin_gui_button_set_checked(other, other == selected);
        }
    }
}

int UIHandleEvent(MerlinUIContext *context,
    const merlin_window_event *event, int *activated_control)
{
    int i;
    int old_focus;
    if (activated_control != 0) { *activated_control = -1; }
    if (context == 0 || event == 0) { return MERLIN_UI_EVENT_IGNORED; }
    old_focus = context->focus;
    if (old_focus >= 0 && old_focus < context->count &&
        !control_is_enabled(&context->controls[old_focus])) {
        UISetFocus(context, -1);
        old_focus = -1;
    }
    if (event->type == MERLIN_EVENT_KEY_DOWN) {
        if (event->key == 9 || event->scancode == 0x0F) {
            int direction = (event->modifiers & MERLIN_MOD_SHIFT) ? -1 : 1;
            if (ui_focus_step(context, direction) >= 0) {
                return MERLIN_UI_EVENT_FOCUS_CHANGED;
            }
            return MERLIN_UI_EVENT_HANDLED;
        }
        if (context->focus < 0 || context->focus >= context->count) {
            return MERLIN_UI_EVENT_IGNORED;
        }
        switch (context->controls[context->focus].type) {
        case CONTROL_TEXT_FIELD: {
            MerlinTextField *field = (MerlinTextField *)context->controls[context->focus].widget;
            if (event->key == 13 || event->key == 10) {
                if (activated_control != 0) { *activated_control = context->focus; }
                return MERLIN_UI_EVENT_ACTIVATED;
            }
            if (field_handle_key(field, event)) { return MERLIN_UI_EVENT_CHANGED; }
            return (event->scancode == 0x1C || event->key == 13) ?
                MERLIN_UI_EVENT_HANDLED : MERLIN_UI_EVENT_IGNORED;
        }
        case CONTROL_LIST_BOX: {
            MerlinListBox *list = (MerlinListBox *)context->controls[context->focus].widget;
            int key = event->key;
            int changed = 0;
            int direction = 0;
            int amount = 1;
            if (event->scancode == 0x48 || key == 38) { direction = -1; }
            else if (event->scancode == 0x50 || key == 40) { direction = 1; }
            else if (event->scancode == 0x49 || key == 33) { direction = -1; amount = visible_rows(list->height); }
            else if (event->scancode == 0x51 || key == 34) { direction = 1; amount = visible_rows(list->height); }
            else if (event->scancode == 0x47 || key == 36) {
                int first = item_find_enabled(list->items, list->item_count, -1, 1);
                changed = first >= 0 && first != list->selected;
                if (changed) { list->selected = first; list_keep_selection_visible(list); }
            } else if (event->scancode == 0x4F || key == 35) {
                int last = item_find_enabled(list->items, list->item_count, 0, -1);
                changed = last >= 0 && last != list->selected;
                if (changed) { list->selected = last; list_keep_selection_visible(list); }
            } else if (key == 13 || key == 10 || key == ' ') {
                if (list->selected >= 0) {
                    if (activated_control != 0) { *activated_control = context->focus; }
                    return MERLIN_UI_EVENT_ACTIVATED;
                }
                return MERLIN_UI_EVENT_HANDLED;
            }
            if (direction != 0) {
                changed = item_step(list->items, list->item_count,
                    &list->selected, direction, amount);
                if (changed) { list_keep_selection_visible(list); }
            }
            return changed ? MERLIN_UI_EVENT_CHANGED : MERLIN_UI_EVENT_HANDLED;
        }
        case CONTROL_COMBO_BOX: {
            MerlinComboBox *combo = (MerlinComboBox *)context->controls[context->focus].widget;
            int key = event->key;
            if (key == 27 || event->scancode == 1) {
                if (combo->open) { combo->open = 0; return MERLIN_UI_EVENT_HANDLED; }
                return MERLIN_UI_EVENT_IGNORED;
            }
            if ((event->modifiers & MERLIN_MOD_ALT) &&
                (event->scancode == 0x50 || key == 40)) {
                combo->open = !combo->open;
                return MERLIN_UI_EVENT_CHANGED;
            }
            if (event->scancode == 0x48 || key == 38 ||
                event->scancode == 0x50 || key == 40) {
                int direction = (event->scancode == 0x48 || key == 38) ? -1 : 1;
                if (combo->open) {
                    int changed = item_step(combo->items, combo->item_count,
                        &combo->selected, direction, 1);
                    if (changed) { combo_keep_selection_visible(combo); }
                    return changed ? MERLIN_UI_EVENT_CHANGED : MERLIN_UI_EVENT_HANDLED;
                }
                if (item_step(combo->items, combo->item_count, &combo->selected,
                    direction, 1)) {
                    combo_keep_selection_visible(combo);
                    return MERLIN_UI_EVENT_CHANGED;
                }
                return MERLIN_UI_EVENT_HANDLED;
            }
            if (key == 13 || key == 10 || key == ' ') {
                if (combo->open) {
                    combo->open = 0;
                    if (combo->selected >= 0) {
                        if (activated_control != 0) { *activated_control = context->focus; }
                        return MERLIN_UI_EVENT_ACTIVATED;
                    }
                } else {
                    combo->open = 1;
                    return MERLIN_UI_EVENT_CHANGED;
                }
                return MERLIN_UI_EVENT_HANDLED;
            }
            return MERLIN_UI_EVENT_IGNORED;
        }
        case CONTROL_BUTTON:
            if (event->key == 13 || event->key == 10 || event->key == ' ' ||
                event->scancode == 0x1C) {
                int result = ui_activate_button(context, context->focus);
                if (result > 0) {
                    if (activated_control != 0) { *activated_control = context->focus; }
                    return MERLIN_UI_EVENT_ACTIVATED;
                }
                return MERLIN_UI_EVENT_HANDLED;
            }
            return MERLIN_UI_EVENT_IGNORED;
        default:
            return MERLIN_UI_EVENT_IGNORED;
        }
    }

    if (event->type == MERLIN_EVENT_MOUSE_DOWN) {
        for (i = context->count - 1; i >= 0; i--) {
            if (control_hit_test(&context->controls[i], event->x, event->y) &&
                control_is_enabled(&context->controls[i])) {
                UISetFocus(context, i);
                int selection_changed = 0;
                if (context->controls[i].type == CONTROL_TEXT_FIELD) {
                    MerlinTextField *field = (MerlinTextField *)context->controls[i].widget;
                    int position = (event->x - field->x - 6) / 8;
                    if (position < 0) { position = 0; }
                    field->cursor = field->scroll + (unsigned int)position;
                    if (field->cursor > field->length) { field->cursor = field->length; }
                } else if (context->controls[i].type == CONTROL_LIST_BOX) {
                    MerlinListBox *list = (MerlinListBox *)context->controls[i].widget;
                    int selected = list_row_at(list, event->x, event->y);
                    if (selected >= 0 && selected != list->selected) {
                        list->selected = selected;
                        list_keep_selection_visible(list);
                        selection_changed = 1;
                    }
                } else if (context->controls[i].type == CONTROL_COMBO_BOX) {
                    MerlinComboBox *combo = (MerlinComboBox *)context->controls[i].widget;
                    int row = combo_row_at(combo, event->x, event->y);
                    if (row >= 0) {
                        selection_changed = row != combo->selected;
                        combo->selected = row;
                        combo->open = 0;
                        combo_keep_selection_visible(combo);
                    } else if (point_in_rect(event->x, event->y, combo->x,
                        combo->y, combo->width, CONTROL_COMBO_HEIGHT)) {
                        combo->open = !combo->open;
                    }
                } else if (context->controls[i].type == CONTROL_BUTTON) {
                    int button_result = merlin_gui_button_event(
                        (NewButton *)context->controls[i].widget, event);
                    if (button_result < 0) { return MERLIN_UI_EVENT_IGNORED; }
                }
                if (selection_changed) { return MERLIN_UI_EVENT_CHANGED; }
                if (old_focus != i) { return MERLIN_UI_EVENT_FOCUS_CHANGED; }
                return MERLIN_UI_EVENT_HANDLED;
            }
        }
        if (context->focus != -1) { UISetFocus(context, -1); }
    }

    if (event->type == MERLIN_EVENT_MOUSE_MOVE ||
        event->type == MERLIN_EVENT_MOUSE_DOWN ||
        event->type == MERLIN_EVENT_MOUSE_UP ||
        event->type == MERLIN_EVENT_BLUR) {
        int activated = -1;
        int handled = 0;
        for (i = 0; i < context->count; i++) {
            if (context->controls[i].type == CONTROL_BUTTON) {
                NewButton *button = (NewButton *)context->controls[i].widget;
                int result = merlin_gui_button_event(button, event);
                if (result < 0) { return MERLIN_UI_EVENT_IGNORED; }
                if (result == 1 && control_is_enabled(&context->controls[i])) {
                    activated = i;
                }
                handled = 1;
            }
        }
        if (event->type == MERLIN_EVENT_BLUR) {
            for (i = 0; i < context->count; i++) {
                if (context->controls[i].type == CONTROL_COMBO_BOX) {
                    ((MerlinComboBox *)context->controls[i].widget)->open = 0;
                }
            }
        }
        if (activated >= 0) {
            ui_select_radio(context, activated);
            if (activated_control != 0) { *activated_control = activated; }
            return MERLIN_UI_EVENT_ACTIVATED;
        }
        if (context->focus != old_focus) { return MERLIN_UI_EVENT_FOCUS_CHANGED; }
        return handled ? MERLIN_UI_EVENT_HANDLED : MERLIN_UI_EVENT_IGNORED;
    }
    return MERLIN_UI_EVENT_IGNORED;
}

int UIDraw(MerlinUIContext *context)
{
    int i;
    if (context == 0) { return -1; }
    for (i = 0; i < context->count; i++) {
        UIControl *control = &context->controls[i];
        int result = 0;
        switch (control->type) {
        case CONTROL_BUTTON: {
            NewButton *button = (NewButton *)control->widget;
            result = merlin_gui_new_button(button);
            if (result == 0 && context->focus == i &&
                control_is_enabled(control)) {
                draw_focus_rect(button->x + 3, button->y + 3,
                    button->width - 6, button->height - 6, COLOR_BLACK);
            }
            break;
        }
        case CONTROL_TEXT_FIELD:
            result = TextFieldDraw((MerlinTextField *)control->widget);
            break;
        case CONTROL_LIST_BOX:
            result = ListBoxDraw((MerlinListBox *)control->widget);
            if (result == 0 && context->focus == i &&
                control_is_enabled(control)) {
                MerlinListBox *list = (MerlinListBox *)control->widget;
                draw_focus_rect(list->x + 3, list->y + 3,
                    list->width - 6, list->height - 6, COLOR_BLACK);
            }
            break;
        case CONTROL_COMBO_BOX:
            result = ComboBoxDraw((MerlinComboBox *)control->widget);
            if (result == 0 && context->focus == i &&
                control_is_enabled(control)) {
                MerlinComboBox *combo = (MerlinComboBox *)control->widget;
                draw_focus_rect(combo->x + 3, combo->y + 3,
                    combo->width - 6, CONTROL_COMBO_HEIGHT - 6, COLOR_BLACK);
            }
            break;
        default:
            return -1;
        }
        if (result < 0) { return result; }
    }
    for (i = context->count - 1; i >= 0; i--) {
        if (context->controls[i].type == CONTROL_COMBO_BOX) {
            MerlinComboBox *combo = (MerlinComboBox *)context->controls[i].widget;
            if (combo->open) {
                int result = ComboBoxDraw(combo);
                return result < 0 ? result : merlin_gui_present();
            }
        }
    }
    return merlin_gui_present();
}

void UIDestroy(MerlinUIContext *context)
{
    /* Widgets remain caller-owned; only the registration context is freed. */
    if (context != 0) { free(context); }
}
