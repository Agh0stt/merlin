#include "merlin.h"

#define DIALOG_TITLE_CAPACITY 64
#define DIALOG_CONTENT_CAPACITY 1024
#define DIALOG_BUTTON_LABEL_CAPACITY 32
#define DIALOG_MIN_WIDTH 220
#define DIALOG_MIN_HEIGHT 136
#define DIALOG_MAX_WIDTH 1024
#define DIALOG_MAX_HEIGHT 768
#define DIALOG_TITLE_HEIGHT 26
#define DIALOG_BUTTON_HEIGHT 30
#define DIALOG_BUTTON_GAP 8
#define DIALOG_CONTENT_LINE_HEIGHT 18

#define POPUP_LABEL_CAPACITY 64
#define POPUP_ROW_HEIGHT 24

typedef struct MerlinDialogButton {
    char label[DIALOG_BUTTON_LABEL_CAPACITY];
    int result;
    int enabled;
    NewButton control;
} MerlinDialogButton;

struct MerlinDialog {
    char title[DIALOG_TITLE_CAPACITY];
    char content[DIALOG_CONTENT_CAPACITY];
    MerlinDialogButton buttons[MERLIN_DIALOG_MAX_BUTTONS];
    int x;
    int y;
    int width;
    int height;
    int positioned;
    int button_count;
    int selected_button;
    int default_button;
    int cancel_button;
};

typedef struct MerlinPopupItem {
    char label[POPUP_LABEL_CAPACITY];
    int value;
    int enabled;
    int separator;
} MerlinPopupItem;

struct MerlinPopup {
    MerlinPopupItem items[MERLIN_POPUP_MAX_ITEMS];
    int x;
    int y;
    int width;
    int item_count;
    int selected_item;
    int pressed_item;
    int scroll_offset;
};

static int ui_copy_text(char *destination, unsigned int capacity,
    const char *source)
{
    unsigned int length;
    if (destination == 0 || source == 0 || capacity == 0) { return -1; }
    length = strlen(source);
    if (length >= capacity) { return -1; }
    memcpy(destination, source, length + 1);
    return 0;
}

static void ui_draw_clipped_text(int x, int y, unsigned int color,
    const char *text, unsigned int max_characters)
{
    char clipped[129];
    unsigned int length;
    unsigned int i;
    if (text == 0 || max_characters == 0) { return; }
    if (max_characters >= sizeof(clipped)) {
        max_characters = sizeof(clipped) - 1;
    }
    length = strlen(text);
    if (length > max_characters) { length = max_characters; }
    for (i = 0; i < length; i++) { clipped[i] = text[i]; }
    clipped[length] = '\0';
    merlin_gui_draw_text(x, y, color, clipped);
}

static void ui_draw_bevel(int x, int y, int width, int height)
{
    if (width < 2 || height < 2) { return; }
    merlin_gui_fill_rect(x, y, width, height, 0x808080);
    merlin_gui_fill_rect(x, y, width - 1, 1, 0xFFFFFF);
    merlin_gui_fill_rect(x, y, 1, height - 1, 0xFFFFFF);
    if (width > 3 && height > 3) {
        merlin_gui_fill_rect(x + 1, y + 1, width - 3, 1, 0xDFDFDF);
        merlin_gui_fill_rect(x + 1, y + 1, 1, height - 3, 0xDFDFDF);
        merlin_gui_fill_rect(x + 1, y + height - 2,
            width - 2, 1, 0x000000);
        merlin_gui_fill_rect(x + width - 2, y + 1,
            1, height - 2, 0x000000);
    }
}

static int dialog_geometry(MerlinDialog *dialog, int *x, int *y,
    int *width, int *height)
{
    merlin_display_info display;
    if (dialog == 0 || x == 0 || y == 0 || width == 0 || height == 0 ||
        merlin_gui_get_info(&display) < 0 || display.width == 0 ||
        display.height == 0) {
        return -1;
    }
    *width = dialog->width;
    *height = dialog->height;
    if (*width > (int)display.width) { *width = (int)display.width; }
    if (*height > (int)display.height) { *height = (int)display.height; }
    if (*width < DIALOG_MIN_WIDTH || *height < DIALOG_MIN_HEIGHT) {
        return -1;
    }
    if (dialog->positioned) {
        *x = dialog->x;
        *y = dialog->y;
    } else {
        *x = ((int)display.width - *width) / 2;
        *y = ((int)display.height - *height) / 2;
    }
    if (*x + *width > (int)display.width) {
        *x = (int)display.width - *width;
    }
    if (*y + *height > (int)display.height) {
        *y = (int)display.height - *height;
    }
    if (*x < 0) { *x = 0; }
    if (*y < 0) { *y = 0; }
    return 0;
}

static int dialog_button_width_for_count(int width, int count)
{
    int gaps;
    if (count <= 0) { return 0; }
    gaps = (count - 1) * DIALOG_BUTTON_GAP;
    return (width - 24 - gaps) / count;
}

static int dialog_button_width(const MerlinDialog *dialog, int width)
{
    if (dialog == 0) { return 0; }
    return dialog_button_width_for_count(width, dialog->button_count);
}

static int dialog_buttons_fit(const MerlinDialog *dialog, int width)
{
    int i;
    int button_width;
    if (dialog == 0 || dialog->button_count == 0) { return 1; }
    button_width = dialog_button_width(dialog, width);
    if (button_width < 48) { return 0; }
    for (i = 0; i < dialog->button_count; i++) {
        if ((int)strlen(dialog->buttons[i].label) * 8 > button_width - 12) {
            return 0;
        }
    }
    return 1;
}

MerlinDialog *NewDialog(const char *title, const char *content,
    int width, int height)
{
    MerlinDialog *dialog;
    if (title == 0 || content == 0 || width < DIALOG_MIN_WIDTH ||
        height < DIALOG_MIN_HEIGHT || width > DIALOG_MAX_WIDTH ||
        height > DIALOG_MAX_HEIGHT || strlen(title) >= DIALOG_TITLE_CAPACITY ||
        strlen(content) >= DIALOG_CONTENT_CAPACITY) {
        return 0;
    }
    dialog = (MerlinDialog *)calloc(1, sizeof(*dialog));
    if (dialog == 0) { return 0; }
    if (ui_copy_text(dialog->title, sizeof(dialog->title), title) < 0 ||
        ui_copy_text(dialog->content, sizeof(dialog->content), content) < 0) {
        free(dialog);
        return 0;
    }
    dialog->x = -1;
    dialog->y = -1;
    dialog->width = width;
    dialog->height = height;
    dialog->selected_button = -1;
    dialog->default_button = -1;
    dialog->cancel_button = -1;
    return dialog;
}

MerlinDialog *MakeDialog(const char *title, const char *content,
    int width, int height)
{
    return NewDialog(title, content, width, height);
}

int DialogSetTitle(MerlinDialog *dialog, const char *title)
{
    if (dialog == 0) { return -1; }
    return ui_copy_text(dialog->title, sizeof(dialog->title), title);
}

int DialogSetContent(MerlinDialog *dialog, const char *content)
{
    if (dialog == 0) { return -1; }
    return ui_copy_text(dialog->content, sizeof(dialog->content), content);
}

int DialogSetPosition(MerlinDialog *dialog, int x, int y)
{
    if (dialog == 0 || x < 0 || y < 0) { return -1; }
    dialog->x = x;
    dialog->y = y;
    dialog->positioned = 1;
    return 0;
}

int DialogSetSize(MerlinDialog *dialog, int width, int height)
{
    if (dialog == 0 || width < DIALOG_MIN_WIDTH ||
        height < DIALOG_MIN_HEIGHT || width > DIALOG_MAX_WIDTH ||
        height > DIALOG_MAX_HEIGHT) {
        return -1;
    }
    if (!dialog_buttons_fit(dialog, width)) { return -1; }
    dialog->width = width;
    dialog->height = height;
    return 0;
}

int DialogAddButton(MerlinDialog *dialog, const char *label, int result)
{
    MerlinDialogButton *button;
    int index;
    if (dialog == 0 || label == 0 || label[0] == '\0' || result == -1 ||
        dialog->button_count >= MERLIN_DIALOG_MAX_BUTTONS ||
        strlen(label) >= DIALOG_BUTTON_LABEL_CAPACITY) {
        return -1;
    }
    if (dialog_button_width_for_count(dialog->width,
        dialog->button_count + 1) < 48 ||
        (int)strlen(label) * 8 > dialog_button_width_for_count(dialog->width,
        dialog->button_count + 1) - 12) {
        return -1;
    }
    index = dialog->button_count;
    button = &dialog->buttons[index];
    if (ui_copy_text(button->label, sizeof(button->label), label) < 0 ||
        merlin_gui_button_init(&button->control, 0, 0, 64,
            DIALOG_BUTTON_HEIGHT, button->label, 0) < 0) {
        return -1;
    }
    button->result = result;
    button->enabled = 1;
    dialog->button_count++;
    if (dialog->selected_button < 0) { dialog->selected_button = index; }
    if (dialog->default_button < 0) { dialog->default_button = index; }
    return 0;
}

int DialogSetButtonLabel(MerlinDialog *dialog, unsigned int index,
    const char *label)
{
    if (dialog == 0 || index >= (unsigned int)dialog->button_count ||
        label == 0 || label[0] == '\0') {
        return -1;
    }
    if ((int)strlen(label) * 8 > dialog_button_width(dialog,
        dialog->width) - 12) { return -1; }
    return ui_copy_text(dialog->buttons[index].label,
        sizeof(dialog->buttons[index].label), label);
}

int DialogSetButtonEnabled(MerlinDialog *dialog, unsigned int index,
    int enabled)
{
    MerlinDialogButton *button;
    if (dialog == 0 || index >= (unsigned int)dialog->button_count) {
        return -1;
    }
    button = &dialog->buttons[index];
    button->enabled = enabled != 0;
    merlin_gui_button_set_enabled(&button->control, button->enabled);
    if (!button->enabled && dialog->selected_button == (int)index) {
        dialog->selected_button = -1;
    }
    if (!button->enabled && dialog->default_button == (int)index) {
        dialog->default_button = -1;
    }
    if (!button->enabled && dialog->cancel_button == (int)index) {
        dialog->cancel_button = -1;
    }
    return 0;
}

int DialogSetDefaultButton(MerlinDialog *dialog, int index)
{
    if (dialog == 0 || index < 0 || index >= dialog->button_count ||
        !dialog->buttons[index].enabled) {
        return -1;
    }
    dialog->default_button = index;
    dialog->selected_button = index;
    return 0;
}

int DialogSetCancelButton(MerlinDialog *dialog, int index)
{
    if (dialog == 0 || index < 0 || index >= dialog->button_count ||
        !dialog->buttons[index].enabled) {
        return -1;
    }
    dialog->cancel_button = index;
    return 0;
}

static void dialog_draw_content(MerlinDialog *dialog, int x, int y,
    int width, int height)
{
    char line[129];
    unsigned int position = 0;
    unsigned int length = strlen(dialog->content);
    int max_chars = (width - 36) / 8;
    int max_lines = (height - 86) / DIALOG_CONTENT_LINE_HEIGHT;
    int row = 0;
    if (max_chars < 1) { return; }
    if (max_chars > (int)sizeof(line) - 1) {
        max_chars = (int)sizeof(line) - 1;
    }
    if (max_lines < 1) { return; }
    while (position < length && row < max_lines) {
        int count = 0;
        while (position < length && dialog->content[position] != '\n' &&
            count < max_chars) {
            line[count++] = dialog->content[position++];
        }
        if (position < length && dialog->content[position] == '\n') {
            position++;
        }
        line[count] = '\0';
        merlin_gui_draw_text(x + 16,
            y + 42 + row * DIALOG_CONTENT_LINE_HEIGHT, 0x000000, line);
        row++;
    }
    if (position < length && row > 0) {
        merlin_gui_draw_text(x + 16,
            y + 42 + (row - 1) * DIALOG_CONTENT_LINE_HEIGHT,
            0x303030, "...");
    }
}

int DialogDraw(MerlinDialog *dialog)
{
    int x;
    int y;
    int width;
    int height;
    int i;
    int button_width;
    int start_x;
    int title_chars;
    if (dialog_geometry(dialog, &x, &y, &width, &height) < 0) {
        return -1;
    }
    if (!dialog_buttons_fit(dialog, width)) { return -1; }
    ui_draw_bevel(x, y, width, height);
    merlin_gui_fill_rect(x + 3, y + 3, width - 6, height - 6, 0xC0C0C0);
    merlin_gui_fill_rect(x + 3, y + 3, width - 6,
        DIALOG_TITLE_HEIGHT, 0x000080);
    title_chars = (width - 28) / 8;
    if (title_chars > DIALOG_TITLE_CAPACITY - 1) {
        title_chars = DIALOG_TITLE_CAPACITY - 1;
    }
    ui_draw_clipped_text(x + 10, y + 8, 0xFFFFFF, dialog->title,
        (unsigned int)title_chars);
    dialog_draw_content(dialog, x, y, width, height);

    if (dialog->button_count > 0) {
        button_width = dialog_button_width(dialog, width);
        if (button_width < 48) { return -1; }
        start_x = x + width - 12 - dialog->button_count * button_width -
            (dialog->button_count - 1) * DIALOG_BUTTON_GAP;
        for (i = 0; i < dialog->button_count; i++) {
            MerlinDialogButton *button = &dialog->buttons[i];
            int button_x = start_x + i * (button_width + DIALOG_BUTTON_GAP);
            int button_y = y + height - DIALOG_BUTTON_HEIGHT - 10;
            button->control.x = button_x;
            button->control.y = button_y;
            button->control.width = button_width;
            button->control.height = DIALOG_BUTTON_HEIGHT;
            button->control.label = button->label;
            if (!button->enabled) {
                merlin_gui_button_set_enabled(&button->control, 0);
            }
            if (i == dialog->selected_button && button->enabled &&
                !button->control.pressed && !button->control.armed) {
                merlin_gui_button_set_state(&button->control,
                    MERLIN_BUTTON_STATE_HOVER);
            }
            if (merlin_gui_new_button(&button->control) < 0) { return -1; }
        }
    }
    return merlin_gui_present();
}

static int dialog_find_enabled(const MerlinDialog *dialog, int start,
    int direction)
{
    int attempt;
    int index;
    if (dialog == 0 || dialog->button_count <= 0) { return -1; }
    index = start;
    for (attempt = 0; attempt < dialog->button_count; attempt++) {
        index += direction;
        if (index < 0) { index = dialog->button_count - 1; }
        if (index >= dialog->button_count) { index = 0; }
        if (dialog->buttons[index].enabled) { return index; }
    }
    return -1;
}

static int dialog_return_button(MerlinDialog *dialog, int index)
{
    if (dialog == 0 || index < 0 || index >= dialog->button_count ||
        !dialog->buttons[index].enabled) {
        return MERLIN_UI_DISMISSED;
    }
    return dialog->buttons[index].result;
}

int DialogRun(MerlinDialog *dialog)
{
    merlin_window_event event;
    if (dialog == 0 || dialog->button_count == 0) {
        return MERLIN_UI_DISMISSED;
    }
    if (dialog->selected_button < 0 ||
        !dialog->buttons[dialog->selected_button].enabled) {
        dialog->selected_button = dialog_find_enabled(dialog, -1, 1);
    }
    if (dialog->selected_button < 0 || DialogDraw(dialog) < 0) {
        return MERLIN_UI_DISMISSED;
    }
    for (;;) {
        int result = merlin_window_wait_event(&event);
        int i;
        if (result < 0) { return MERLIN_UI_DISMISSED; }
        if (event.type == MERLIN_EVENT_KEY_DOWN) {
            if (event.key == 27 || event.scancode == 1) {
                if (dialog->cancel_button >= 0) {
                    return dialog_return_button(dialog,
                        dialog->cancel_button);
                }
                return MERLIN_UI_DISMISSED;
            }
            if (event.key == 9 || event.scancode == 0x0F) {
                int direction = (event.modifiers & MERLIN_MOD_SHIFT) ? -1 : 1;
                dialog->selected_button = dialog_find_enabled(dialog,
                    dialog->selected_button, direction);
            } else if (event.scancode == 0x4B || event.key == 37) {
                dialog->selected_button = dialog_find_enabled(dialog,
                    dialog->selected_button, -1);
            } else if (event.scancode == 0x4D || event.key == 39) {
                dialog->selected_button = dialog_find_enabled(dialog,
                    dialog->selected_button, 1);
            } else if (event.key == 10 || event.key == 13 ||
                event.key == ' ') {
                int target = dialog->selected_button;
                if (target < 0 || target >= dialog->button_count ||
                    !dialog->buttons[target].enabled) {
                    target = dialog->default_button;
                }
                return dialog_return_button(dialog, target);
            }
            if (DialogDraw(dialog) < 0) { return MERLIN_UI_DISMISSED; }
            continue;
        }
        if (event.type == MERLIN_EVENT_RESIZE ||
            event.type == MERLIN_EVENT_MOUSE_MOVE ||
            event.type == MERLIN_EVENT_MOUSE_DOWN ||
            event.type == MERLIN_EVENT_MOUSE_UP ||
            event.type == MERLIN_EVENT_BLUR) {
            for (i = 0; i < dialog->button_count; i++) {
                int clicked = merlin_gui_button_event(
                    &dialog->buttons[i].control, &event);
                if (clicked < 0) { return MERLIN_UI_DISMISSED; }
                if (clicked == 1 && dialog->buttons[i].enabled) {
                    dialog->selected_button = i;
                    return dialog->buttons[i].result;
                }
                if (event.type == MERLIN_EVENT_MOUSE_MOVE &&
                    event.x >= dialog->buttons[i].control.x &&
                    event.y >= dialog->buttons[i].control.y &&
                    event.x - dialog->buttons[i].control.x <
                        dialog->buttons[i].control.width &&
                    event.y - dialog->buttons[i].control.y <
                        dialog->buttons[i].control.height &&
                    dialog->buttons[i].enabled) {
                    dialog->selected_button = i;
                }
            }
            if (DialogDraw(dialog) < 0) { return MERLIN_UI_DISMISSED; }
        }
    }
}

void DialogDestroy(MerlinDialog *dialog)
{
    if (dialog != 0) { free(dialog); }
}

static int popup_find_enabled(const MerlinPopup *popup, int start,
    int direction)
{
    int attempt;
    int index;
    if (popup == 0 || popup->item_count <= 0) { return -1; }
    index = start;
    for (attempt = 0; attempt < popup->item_count; attempt++) {
        index += direction;
        if (index < 0) { index = popup->item_count - 1; }
        if (index >= popup->item_count) { index = 0; }
        if (popup->items[index].enabled && !popup->items[index].separator) {
            return index;
        }
    }
    return -1;
}

MerlinPopup *NewPopup(int x, int y, int width)
{
    MerlinPopup *popup;
    if (x < 0 || y < 0 || width < 80 || width > DIALOG_MAX_WIDTH) {
        return 0;
    }
    popup = (MerlinPopup *)calloc(1, sizeof(*popup));
    if (popup == 0) { return 0; }
    popup->x = x;
    popup->y = y;
    popup->width = width;
    popup->selected_item = -1;
    popup->pressed_item = -1;
    return popup;
}

MerlinPopup *MakePopup(int x, int y, int width)
{
    return NewPopup(x, y, width);
}

int PopupSetPosition(MerlinPopup *popup, int x, int y)
{
    if (popup == 0 || x < 0 || y < 0) { return -1; }
    popup->x = x;
    popup->y = y;
    return 0;
}

int PopupSetWidth(MerlinPopup *popup, int width)
{
    if (popup == 0 || width < 80 || width > DIALOG_MAX_WIDTH) { return -1; }
    popup->width = width;
    return 0;
}

int PopupAddItem(MerlinPopup *popup, const char *label, int value)
{
    MerlinPopupItem *item;
    if (popup == 0 || label == 0 || label[0] == '\0' || value == -1 ||
        popup->item_count >= MERLIN_POPUP_MAX_ITEMS ||
        strlen(label) >= POPUP_LABEL_CAPACITY) {
        return -1;
    }
    item = &popup->items[popup->item_count];
    if (ui_copy_text(item->label, sizeof(item->label), label) < 0) {
        return -1;
    }
    item->value = value;
    item->enabled = 1;
    item->separator = 0;
    if (popup->selected_item < 0) { popup->selected_item = popup->item_count; }
    popup->item_count++;
    return 0;
}

int PopupAddSeparator(MerlinPopup *popup)
{
    MerlinPopupItem *item;
    if (popup == 0 || popup->item_count >= MERLIN_POPUP_MAX_ITEMS) {
        return -1;
    }
    item = &popup->items[popup->item_count++];
    item->separator = 1;
    item->enabled = 0;
    item->value = -1;
    return 0;
}

int PopupSetItemEnabled(MerlinPopup *popup, unsigned int index,
    int enabled)
{
    if (popup == 0 || index >= (unsigned int)popup->item_count ||
        popup->items[index].separator) {
        return -1;
    }
    popup->items[index].enabled = enabled != 0;
    if (!popup->items[index].enabled && popup->selected_item == (int)index) {
        popup->selected_item = popup_find_enabled(popup, (int)index, 1);
    }
    if (popup->selected_item < 0 && popup->items[index].enabled) {
        popup->selected_item = (int)index;
    }
    return 0;
}

static int popup_geometry(MerlinPopup *popup, int *x, int *y, int *width,
    int *height, int *visible_rows)
{
    merlin_display_info display;
    if (popup == 0 || x == 0 || y == 0 || width == 0 || height == 0 ||
        visible_rows == 0 || popup->item_count <= 0 ||
        merlin_gui_get_info(&display) < 0 || display.width == 0 ||
        display.height == 0) {
        return -1;
    }
    *width = popup->width;
    if (*width > (int)display.width) { *width = (int)display.width; }
    if (*width < 80) { return -1; }
    *height = popup->item_count * POPUP_ROW_HEIGHT + 4;
    if (*height > (int)display.height) { *height = (int)display.height; }
    *visible_rows = (*height - 4) / POPUP_ROW_HEIGHT;
    if (*visible_rows < 1) { return -1; }
    *x = popup->x;
    *y = popup->y;
    if (*x + *width > (int)display.width) {
        *x = (int)display.width - *width;
    }
    if (*y + *height > (int)display.height) {
        *y = (int)display.height - *height;
    }
    if (*x < 0) { *x = 0; }
    if (*y < 0) { *y = 0; }
    if (popup->selected_item >= 0) {
        if (popup->selected_item < popup->scroll_offset) {
            popup->scroll_offset = popup->selected_item;
        } else if (popup->selected_item >=
            popup->scroll_offset + *visible_rows) {
            popup->scroll_offset = popup->selected_item - *visible_rows + 1;
        }
    }
    if (popup->scroll_offset + *visible_rows > popup->item_count) {
        popup->scroll_offset = popup->item_count - *visible_rows;
    }
    if (popup->scroll_offset < 0) { popup->scroll_offset = 0; }
    return 0;
}

int PopupDraw(MerlinPopup *popup)
{
    int x;
    int y;
    int width;
    int height;
    int visible_rows;
    int row;
    if (popup_geometry(popup, &x, &y, &width, &height,
        &visible_rows) < 0) {
        return -1;
    }
    ui_draw_bevel(x, y, width, height);
    merlin_gui_fill_rect(x + 2, y + 2, width - 4, height - 4, 0xC0C0C0);
    for (row = 0; row < visible_rows; row++) {
        int index = popup->scroll_offset + row;
        int item_y = y + 2 + row * POPUP_ROW_HEIGHT;
        MerlinPopupItem *item;
        if (index >= popup->item_count) { break; }
        item = &popup->items[index];
        if (item->separator) {
            merlin_gui_fill_rect(x + 5, item_y + POPUP_ROW_HEIGHT / 2,
                width - 10, 1, 0x808080);
            merlin_gui_fill_rect(x + 5,
                item_y + POPUP_ROW_HEIGHT / 2 + 1, width - 10, 1,
                0xFFFFFF);
        } else {
            unsigned int foreground = item->enabled ? 0x000000 : 0x777777;
            unsigned int max_chars = (unsigned int)((width - 20) / 8);
            if (index == popup->selected_item && item->enabled) {
                merlin_gui_fill_rect(x + 3, item_y, width - 6,
                    POPUP_ROW_HEIGHT, 0x000080);
                foreground = 0xFFFFFF;
            }
            ui_draw_clipped_text(x + 10, item_y + 5, foreground,
                item->label, max_chars);
        }
    }
    return merlin_gui_present();
}

static int popup_item_at(MerlinPopup *popup, const merlin_window_event *event)
{
    int x;
    int y;
    int width;
    int height;
    int visible_rows;
    int index;
    if (popup_geometry(popup, &x, &y, &width, &height, &visible_rows) < 0 ||
        event->x < x + 3 || event->x >= x + width - 3 ||
        event->y < y + 2 || event->y >= y + height - 2) {
        return -1;
    }
    index = popup->scroll_offset +
        (event->y - y - 2) / POPUP_ROW_HEIGHT;
    if (index < popup->scroll_offset ||
        index >= popup->scroll_offset + visible_rows ||
        index >= popup->item_count || popup->items[index].separator ||
        !popup->items[index].enabled) {
        return -1;
    }
    return index;
}

int PopupRun(MerlinPopup *popup)
{
    merlin_window_event event;
    if (popup == 0 || popup->item_count == 0) {
        return MERLIN_UI_DISMISSED;
    }
    if (popup->selected_item < 0 ||
        popup->selected_item >= popup->item_count ||
        !popup->items[popup->selected_item].enabled ||
        popup->items[popup->selected_item].separator) {
        popup->selected_item = popup_find_enabled(popup, -1, 1);
    }
    if (popup->selected_item < 0 || PopupDraw(popup) < 0) {
        return MERLIN_UI_DISMISSED;
    }
    for (;;) {
        int result = merlin_window_wait_event(&event);
        if (result < 0) { return MERLIN_UI_DISMISSED; }
        if (event.type == MERLIN_EVENT_KEY_DOWN) {
            if (event.key == 27 || event.scancode == 1) {
                return MERLIN_UI_DISMISSED;
            }
            if (event.scancode == 0x48 || event.key == 38 ||
                event.key == 'k' || event.key == 'K') {
                popup->selected_item = popup_find_enabled(popup,
                    popup->selected_item, -1);
            } else if (event.scancode == 0x50 || event.key == 40 ||
                event.key == 'j' || event.key == 'J') {
                popup->selected_item = popup_find_enabled(popup,
                    popup->selected_item, 1);
            } else if (event.key == 10 || event.key == 13 ||
                event.key == ' ') {
                return popup->items[popup->selected_item].value;
            }
            if (PopupDraw(popup) < 0) { return MERLIN_UI_DISMISSED; }
            continue;
        }
        if (event.type == MERLIN_EVENT_MOUSE_MOVE) {
            int index = popup_item_at(popup, &event);
            if (index >= 0) { popup->selected_item = index; }
            if (PopupDraw(popup) < 0) { return MERLIN_UI_DISMISSED; }
        } else if (event.type == MERLIN_EVENT_MOUSE_DOWN) {
            popup->pressed_item = popup_item_at(popup, &event);
            if (popup->pressed_item < 0) {
                return MERLIN_UI_DISMISSED;
            }
            popup->selected_item = popup->pressed_item;
            if (PopupDraw(popup) < 0) { return MERLIN_UI_DISMISSED; }
        } else if (event.type == MERLIN_EVENT_MOUSE_UP) {
            int index = popup_item_at(popup, &event);
            int pressed = popup->pressed_item;
            popup->pressed_item = -1;
            if (index >= 0 && index == pressed) {
                return popup->items[index].value;
            }
            if (PopupDraw(popup) < 0) { return MERLIN_UI_DISMISSED; }
        } else if (event.type == MERLIN_EVENT_RESIZE ||
            event.type == MERLIN_EVENT_BLUR) {
            popup->pressed_item = -1;
            if (PopupDraw(popup) < 0) { return MERLIN_UI_DISMISSED; }
        }
    }
}

void PopupDestroy(MerlinPopup *popup)
{
    if (popup != 0) { free(popup); }
}
