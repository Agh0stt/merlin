#include "wizard.h"

#define WIZARD_MAX_ITEMS 12
#define WIZARD_LABEL_CAPACITY 56
#define WIZARD_VALUE_CAPACITY 64
#define WIZARD_LICENSE_CAPACITY 768
#define WIZARD_VISIBLE_ITEMS 6

enum {
    WIZARD_ITEM_CHECKBOX = 1,
    WIZARD_ITEM_RADIO = 2,
    WIZARD_ITEM_TEXT = 3
};

typedef struct MerlinWizardItem {
    int type;
    int group;
    int checked;
    unsigned int capacity;
    char label[WIZARD_LABEL_CAPACITY];
    char value[WIZARD_VALUE_CAPACITY];
    NewButton button;
} MerlinWizardItem;

struct MerlinWizard {
    char title[64];
    char heading[80];
    char welcome[256];
    char license[WIZARD_LICENSE_CAPACITY];
    char back_label[24];
    char next_label[24];
    char cancel_label[24];
    char finish_label[24];
    MerlinWizardItem items[WIZARD_MAX_ITEMS];
    unsigned int item_count;
    int license_enabled;
    int license_required;
    int license_accepted;
    int page;
    int item_scroll;
    int selected_item;
    int active_text;
    int width;
    int height;
    char status[96];
    NewButton back_button;
    NewButton next_button;
    NewButton cancel_button;
};

static int wizard_copy(char *destination, unsigned int capacity,
    const char *source)
{
    unsigned int length;
    if (destination == 0 || capacity == 0 || source == 0) { return -1; }
    length = strlen(source);
    if (length >= capacity) { return -1; }
    memcpy(destination, source, length + 1);
    return 0;
}

static void wizard_draw_wrapped(const char *text, int x, int y,
    int max_chars, int max_lines, unsigned int color)
{
    char line[88];
    int position = 0;
    int row = 0;
    if (text == 0 || max_chars < 1 || max_chars >= (int)sizeof(line)) {
        return;
    }
    while (text[position] != '\0' && row < max_lines) {
        int count = 0;
        while (text[position] != '\0' && text[position] != '\n' &&
            count < max_chars) {
            line[count++] = text[position++];
        }
        if (text[position] == '\n') { position++; }
        line[count] = '\0';
        if (count != 0) {
            merlin_gui_draw_text(x, y + row * 20, color, line);
        }
        row++;
    }
    if (text[position] != '\0' && row > 0) {
        merlin_gui_draw_text(x, y + (row - 1) * 20, color,
            "... more text is available in the package");
    }
}

static void wizard_draw_license_check(MerlinWizard *wizard, int x, int y)
{
    merlin_gui_fill_rect(x, y, 16, 16, 0xFFFFFF);
    merlin_gui_fill_rect(x, y, 16, 1, 0x707888);
    merlin_gui_fill_rect(x, y, 1, 16, 0x707888);
    merlin_gui_fill_rect(x + 15, y, 1, 16, 0xFFFFFF);
    merlin_gui_fill_rect(x, y + 15, 16, 1, 0xFFFFFF);
    if (wizard->license_accepted) {
        merlin_gui_draw_line(x + 3, y + 8, x + 6, y + 12, 0x000080);
        merlin_gui_draw_line(x + 6, y + 12, x + 13, y + 3, 0x000080);
    }
}

static int wizard_is_last_page(const MerlinWizard *wizard)
{
    return wizard->page == 3;
}

static void wizard_draw(MerlinWizard *wizard)
{
    int i;
    int visible = 0;
    int button_y = wizard->height - 50;
    merlin_gui_fill_rect(0, 0, wizard->width, wizard->height, 0xF3F5F9);
    merlin_gui_fill_rect(0, 0, wizard->width, 48, 0x26324A);
    merlin_gui_draw_text(20, 16, 0xFFFFFF, wizard->title);
    merlin_gui_fill_rect(20, 58, wizard->width - 40, 1, 0xCCD2DE);

    if (wizard->page == 0) {
        merlin_gui_draw_text(28, 82, 0x1E293B, wizard->heading);
        wizard_draw_wrapped(wizard->welcome, 28, 120,
            (wizard->width - 64) / 8, 12, 0x303846);
    } else if (wizard->page == 1) {
        merlin_gui_draw_text(28, 82, 0x1E293B, "License terms");
        merlin_gui_fill_rect(24, 108, wizard->width - 48,
            wizard->height - 190, 0xFFFFFF);
        merlin_gui_fill_rect(24, 108, wizard->width - 48, 1, 0xA0A8B5);
        merlin_gui_fill_rect(24, 108, 1, wizard->height - 190, 0xA0A8B5);
        wizard_draw_wrapped(wizard->license, 34, 120,
            (wizard->width - 72) / 8, 9, 0x303846);
        if (wizard->license_required) {
            int check_y = wizard->height - 76;
            wizard_draw_license_check(wizard, 28, check_y);
            merlin_gui_draw_text(54, check_y + 1, 0x202938,
                "I accept the license terms");
        }
    } else if (wizard->page == 2) {
        merlin_gui_draw_text(28, 82, 0x1E293B, "Setup options");
        if (wizard->item_count == 0) {
            merlin_gui_draw_text(28, 126, 0x475569,
                "There are no additional options.");
        }
        for (i = wizard->item_scroll; i < (int)wizard->item_count &&
            visible < WIZARD_VISIBLE_ITEMS; i++, visible++) {
            int row_y = 112 + visible * 38;
            MerlinWizardItem *item = &wizard->items[i];
            if (i == wizard->selected_item) {
                merlin_gui_fill_rect(22, row_y - 2,
                    wizard->width - 44, 34, 0xDCE8F8);
            }
            if (item->type == WIZARD_ITEM_TEXT) {
                merlin_gui_draw_text(32, row_y + 5, 0x202938,
                    item->label);
                merlin_gui_fill_rect(270, row_y, wizard->width - 302,
                    30, 0xFFFFFF);
                merlin_gui_fill_rect(270, row_y, wizard->width - 302,
                    1, 0x707888);
                merlin_gui_fill_rect(270, row_y, 1, 30, 0x707888);
                merlin_gui_draw_text(278, row_y + 7, 0x202938,
                    item->value);
                if (wizard->active_text == i) {
                    int cursor_x = 278 + (int)strlen(item->value) * 8;
                    merlin_gui_fill_rect(cursor_x, row_y + 6, 1, 16,
                        0x000080);
                }
            } else {
                item->button.x = 30;
                item->button.y = row_y;
                item->button.width = wizard->width - 60;
                item->button.height = 30;
                item->button.label = item->label;
                item->button.checked = item->checked;
                merlin_gui_new_button(&item->button);
            }
        }
        if (wizard->item_count > WIZARD_VISIBLE_ITEMS) {
            merlin_gui_draw_text(28, wizard->height - 78,
                0x64748B, "Use Up/Down to browse the setup options.");
        }
    } else {
        merlin_gui_draw_text(28, 84, 0x1E293B, "Ready to finish");
        wizard_draw_wrapped("Review the selected options, then choose Finish to complete setup.",
            28, 126, (wizard->width - 64) / 8, 4, 0x303846);
        for (i = 0; i < (int)wizard->item_count && i < 5; i++) {
            MerlinWizardItem *item = &wizard->items[i];
            if (item->type == WIZARD_ITEM_TEXT) {
                merlin_gui_draw_text(32, 224 + i * 24, 0x303846,
                    item->value);
            } else if (item->checked) {
                merlin_gui_draw_text(32, 224 + i * 24, 0x303846,
                    item->label);
            }
        }
    }

    if (wizard->status[0] != '\0') {
        merlin_gui_draw_text(24, button_y - 24, 0x9A2C2C,
            wizard->status);
    }
    wizard->back_button.x = 18;
    wizard->back_button.y = button_y;
    wizard->back_button.width = 102;
    wizard->back_button.height = 34;
    wizard->back_button.label = wizard->back_label;
    merlin_gui_button_set_enabled(&wizard->back_button, wizard->page > 0);
    merlin_gui_new_button(&wizard->back_button);

    wizard->next_button.x = wizard->width - 226;
    wizard->next_button.y = button_y;
    wizard->next_button.width = 102;
    wizard->next_button.height = 34;
    wizard->next_button.label = wizard_is_last_page(wizard) ?
        wizard->finish_label : wizard->next_label;
    merlin_gui_button_set_enabled(&wizard->next_button, 1);
    merlin_gui_new_button(&wizard->next_button);

    wizard->cancel_button.x = wizard->width - 120;
    wizard->cancel_button.y = button_y;
    wizard->cancel_button.width = 102;
    wizard->cancel_button.height = 34;
    wizard->cancel_button.label = wizard->cancel_label;
    merlin_gui_button_set_enabled(&wizard->cancel_button, 1);
    merlin_gui_new_button(&wizard->cancel_button);
    merlin_gui_present();
}

static void wizard_previous_page(MerlinWizard *wizard)
{
    if (wizard->page == 3) { wizard->page = 2; }
    else if (wizard->page == 2) {
        wizard->page = wizard->license_enabled ? 1 : 0;
    } else if (wizard->page == 1) { wizard->page = 0; }
    wizard->status[0] = '\0';
}

static int wizard_next_page(MerlinWizard *wizard)
{
    if (wizard->page == 1 && wizard->license_required &&
        !wizard->license_accepted) {
        wizard_copy(wizard->status, sizeof(wizard->status),
            "Accept the license before continuing.");
        return 0;
    }
    if (wizard->page == 0) {
        wizard->page = wizard->license_enabled ? 1 : 2;
    } else if (wizard->page == 1) { wizard->page = 2; }
    else if (wizard->page == 2) { wizard->page = 3; }
    else { return 1; }
    wizard->status[0] = '\0';
    wizard->active_text = -1;
    return 0;
}

MerlinWizard *CreateNewWizard(const char *title)
{
    MerlinWizard *wizard;
    if (title == 0 || strlen(title) >= 64) { return 0; }
    wizard = (MerlinWizard *)calloc(1, sizeof(*wizard));
    if (wizard == 0) { return 0; }
    wizard_copy(wizard->title, sizeof(wizard->title), title);
    wizard_copy(wizard->heading, sizeof(wizard->heading), "Welcome");
    wizard_copy(wizard->welcome, sizeof(wizard->welcome),
        "This setup wizard will guide you through the available options.");
    wizard_copy(wizard->back_label, sizeof(wizard->back_label), "Back");
    wizard_copy(wizard->next_label, sizeof(wizard->next_label), "Next");
    wizard_copy(wizard->cancel_label, sizeof(wizard->cancel_label), "Cancel");
    wizard_copy(wizard->finish_label, sizeof(wizard->finish_label), "Finish");
    wizard->active_text = -1;
    wizard->selected_item = 0;
    if (merlin_gui_button_init(&wizard->back_button, 0, 0, 102, 34,
        wizard->back_label, 0) < 0 ||
        merlin_gui_button_init(&wizard->next_button, 0, 0, 102, 34,
        wizard->next_label, 0) < 0 ||
        merlin_gui_button_init(&wizard->cancel_button, 0, 0, 102, 34,
        wizard->cancel_label, 0) < 0) {
        free(wizard);
        return 0;
    }
    return wizard;
}

int WizardSetWelcome(MerlinWizard *wizard, const char *heading,
    const char *body)
{
    if (wizard == 0 || wizard_copy(wizard->heading,
        sizeof(wizard->heading), heading) < 0 ||
        wizard_copy(wizard->welcome, sizeof(wizard->welcome), body) < 0) {
        return -1;
    }
    return 0;
}

int WizardSetLicense(MerlinWizard *wizard, const char *text,
    int require_acceptance)
{
    if (wizard == 0 || text == 0 || text[0] == '\0' ||
        wizard_copy(wizard->license, sizeof(wizard->license), text) < 0) {
        return -1;
    }
    wizard->license_enabled = 1;
    wizard->license_required = require_acceptance != 0;
    wizard->license_accepted = 0;
    return 0;
}

static int wizard_add_item(MerlinWizard *wizard, const char *label,
    int type, int group, int checked)
{
    MerlinWizardItem *item;
    int button_type;
    unsigned int index;
    if (wizard == 0 || label == 0 ||
        wizard->item_count >= WIZARD_MAX_ITEMS ||
        strlen(label) >= WIZARD_LABEL_CAPACITY || group < 0) {
        return -1;
    }
    index = wizard->item_count++;
    item = &wizard->items[index];
    item->type = type;
    item->group = group;
    item->checked = checked != 0;
    if (wizard_copy(item->label, sizeof(item->label), label) < 0) {
        wizard->item_count--;
        return -1;
    }
    if (type == WIZARD_ITEM_CHECKBOX) {
        button_type = MERLIN_BUTTON_TYPE_CHECKBOX;
    } else { button_type = MERLIN_BUTTON_TYPE_RADIO; }
    if (merlin_gui_button_init(&item->button, 30, 112, 540, 30,
        item->label, 0) < 0 ||
        merlin_gui_button_set_type(&item->button, button_type, group) < 0) {
        wizard->item_count--;
        return -1;
    }
    item->button.checked = item->checked;
    if (type == WIZARD_ITEM_RADIO && item->checked) {
        unsigned int i;
        for (i = 0; i < index; i++) {
            if (wizard->items[i].type == WIZARD_ITEM_RADIO &&
                wizard->items[i].group == group) {
                wizard->items[i].checked = 0;
                wizard->items[i].button.checked = 0;
            }
        }
    }
    return (int)index;
}

int WizardAddCheckbox(MerlinWizard *wizard, const char *label,
    int initially_checked)
{
    return wizard_add_item(wizard, label, WIZARD_ITEM_CHECKBOX, 0,
        initially_checked);
}

int WizardAddRadio(MerlinWizard *wizard, const char *label, int group,
    int initially_selected)
{
    return wizard_add_item(wizard, label, WIZARD_ITEM_RADIO, group,
        initially_selected);
}

int WizardAddTextField(MerlinWizard *wizard, const char *label,
    const char *initial_value, unsigned int capacity)
{
    MerlinWizardItem *item;
    unsigned int index;
    if (wizard == 0 || label == 0 || initial_value == 0 ||
        wizard->item_count >= WIZARD_MAX_ITEMS ||
        strlen(label) >= WIZARD_LABEL_CAPACITY ||
        capacity < 2 || capacity > WIZARD_VALUE_CAPACITY ||
        strlen(initial_value) >= capacity) {
        return -1;
    }
    index = wizard->item_count++;
    item = &wizard->items[index];
    item->type = WIZARD_ITEM_TEXT;
    item->capacity = capacity;
    if (wizard_copy(item->label, sizeof(item->label), label) < 0 ||
        wizard_copy(item->value, capacity, initial_value) < 0) {
        wizard->item_count--;
        return -1;
    }
    return (int)index;
}

int WizardSetButtonLabels(MerlinWizard *wizard, const char *back,
    const char *next, const char *cancel, const char *finish)
{
    if (wizard == 0 || wizard_copy(wizard->back_label,
        sizeof(wizard->back_label), back) < 0 ||
        wizard_copy(wizard->next_label, sizeof(wizard->next_label), next) < 0 ||
        wizard_copy(wizard->cancel_label, sizeof(wizard->cancel_label), cancel) < 0 ||
        wizard_copy(wizard->finish_label, sizeof(wizard->finish_label), finish) < 0) {
        return -1;
    }
    return 0;
}

int WizardRun(MerlinWizard *wizard)
{
    merlin_display_info display;
    merlin_window_event event;
    int handle;
    if (wizard == 0) { return -1; }
    handle = merlin_window_open(wizard->title, 640, 440);
    if (handle < 0 || merlin_gui_get_info(&display) < 0) { return -1; }
    wizard->width = (int)display.width;
    wizard->height = (int)display.height;
    wizard_draw(wizard);

    for (;;) {
        int result = merlin_window_wait_event(&event);
        int changed = 0;
        unsigned int i;
        if (result < 0) { return -1; }
        if (event.type == MERLIN_EVENT_RESIZE) {
            if (event.x < 400 || event.y < 300) { continue; }
            wizard->width = event.x;
            wizard->height = event.y;
            changed = 1;
        } else if (event.type == MERLIN_EVENT_KEY_DOWN) {
            if (event.key == 27) { return 0; }
            if (wizard->page == 2 && wizard->item_count > 0) {
                if (event.scancode == 0x48 && wizard->selected_item > 0) {
                    wizard->selected_item--;
                    if (wizard->selected_item < wizard->item_scroll) {
                        wizard->item_scroll = wizard->selected_item;
                    }
                    changed = 1;
                } else if (event.scancode == 0x50 &&
                    wizard->selected_item + 1 < (int)wizard->item_count) {
                    wizard->selected_item++;
                    if (wizard->selected_item >= wizard->item_scroll +
                        WIZARD_VISIBLE_ITEMS) {
                        wizard->item_scroll = wizard->selected_item -
                            WIZARD_VISIBLE_ITEMS + 1;
                    }
                    changed = 1;
                } else if (event.key == ' ' && wizard->selected_item >= 0) {
                    MerlinWizardItem *item =
                        &wizard->items[wizard->selected_item];
                    if (item->type == WIZARD_ITEM_CHECKBOX) {
                        item->checked = !item->checked;
                        item->button.checked = item->checked;
                    } else if (item->type == WIZARD_ITEM_RADIO) {
                        for (i = 0; i < wizard->item_count; i++) {
                            if (wizard->items[i].type == WIZARD_ITEM_RADIO &&
                                wizard->items[i].group == item->group) {
                                wizard->items[i].checked =
                                    (int)i == wizard->selected_item;
                                wizard->items[i].button.checked =
                                    wizard->items[i].checked;
                            }
                        }
                    }
                    changed = 1;
                }
            }
            if (wizard->page == 1 && wizard->license_required &&
                (event.key == ' ' || event.key == 'y' || event.key == 'Y')) {
                wizard->license_accepted = 1;
                changed = 1;
            }
            if (wizard->active_text >= 0 && wizard->active_text <
                (int)wizard->item_count && wizard->page == 2) {
                MerlinWizardItem *item = &wizard->items[wizard->active_text];
                unsigned int length = strlen(item->value);
                if (event.key == 8 && length > 0) {
                    item->value[length - 1] = '\0';
                    changed = 1;
                } else if (event.key >= 32 && event.key <= 126 &&
                    length + 1 < item->capacity) {
                    item->value[length] = (char)event.key;
                    item->value[length + 1] = '\0';
                    changed = 1;
                }
            }
            if (event.key == 13) {
                if (wizard_next_page(wizard)) { return 1; }
                changed = 1;
            }
        } else if (event.type == MERLIN_EVENT_MOUSE_DOWN ||
            event.type == MERLIN_EVENT_MOUSE_UP ||
            event.type == MERLIN_EVENT_MOUSE_MOVE ||
            event.type == MERLIN_EVENT_BLUR) {
            if (event.type == MERLIN_EVENT_MOUSE_DOWN && wizard->page == 1 &&
                wizard->license_required && event.x >= 24 && event.x < 50 &&
                event.y >= wizard->height - 82 && event.y < wizard->height - 54) {
                wizard->license_accepted = !wizard->license_accepted;
                changed = 1;
            }
            if (wizard->page == 2) {
                int visible = 0;
                for (i = (unsigned int)wizard->item_scroll;
                    i < wizard->item_count && visible < WIZARD_VISIBLE_ITEMS;
                    i++, visible++) {
                    MerlinWizardItem *item = &wizard->items[i];
                    int row_y = 112 + visible * 38;
                    if (item->type == WIZARD_ITEM_TEXT) {
                        if (event.type == MERLIN_EVENT_MOUSE_DOWN &&
                            event.x >= 260 && event.x < wizard->width - 24 &&
                            event.y >= row_y && event.y < row_y + 32) {
                            wizard->active_text = (int)i;
                            wizard->selected_item = (int)i;
                            changed = 1;
                        }
                    } else {
                        int clicked = merlin_gui_button_event(&item->button,
                            &event);
                        if (clicked < 0) { return -1; }
                        if (clicked == 1) {
                            item->checked = item->button.checked;
                            wizard->selected_item = (int)i;
                            if (item->type == WIZARD_ITEM_RADIO &&
                                item->checked) {
                                unsigned int j;
                                for (j = 0; j < wizard->item_count; j++) {
                                    MerlinWizardItem *other = &wizard->items[j];
                                    if (j != i && other->type == WIZARD_ITEM_RADIO &&
                                        other->group == item->group) {
                                        other->checked = 0;
                                        other->button.checked = 0;
                                    }
                                }
                            }
                            changed = 1;
                        }
                    }
                    if (event.type == MERLIN_EVENT_MOUSE_DOWN &&
                        event.y >= row_y - 2 && event.y < row_y + 34 &&
                        event.x >= 22 && event.x < wizard->width - 22) {
                        wizard->selected_item = (int)i;
                        changed = 1;
                    }
                }
            }
            if (event.type == MERLIN_EVENT_MOUSE_DOWN ||
                event.type == MERLIN_EVENT_MOUSE_UP ||
                event.type == MERLIN_EVENT_MOUSE_MOVE ||
                event.type == MERLIN_EVENT_BLUR) {
                int clicked;
                clicked = merlin_gui_button_event(&wizard->back_button, &event);
                if (clicked < 0) { return -1; }
                if (clicked == 1) { wizard_previous_page(wizard); changed = 1; }
                clicked = merlin_gui_button_event(&wizard->next_button, &event);
                if (clicked < 0) { return -1; }
                if (clicked == 1) {
                    if (wizard_next_page(wizard)) { return 1; }
                    changed = 1;
                }
                clicked = merlin_gui_button_event(&wizard->cancel_button, &event);
                if (clicked < 0) { return -1; }
                if (clicked == 1) { return 0; }
            }
        }
        if (changed) { wizard_draw(wizard); }
    }
}

int WizardGetCheckbox(const MerlinWizard *wizard, unsigned int item)
{
    if (wizard == 0 || item >= wizard->item_count ||
        wizard->items[item].type != WIZARD_ITEM_CHECKBOX) {
        return -1;
    }
    return wizard->items[item].checked;
}

int WizardGetRadio(const MerlinWizard *wizard, int group)
{
    unsigned int i;
    if (wizard == 0 || group < 0) { return -1; }
    for (i = 0; i < wizard->item_count; i++) {
        if (wizard->items[i].type == WIZARD_ITEM_RADIO &&
            wizard->items[i].group == group && wizard->items[i].checked) {
            return (int)i;
        }
    }
    return -1;
}

const char *WizardGetText(const MerlinWizard *wizard, unsigned int item)
{
    if (wizard == 0 || item >= wizard->item_count ||
        wizard->items[item].type != WIZARD_ITEM_TEXT) {
        return 0;
    }
    return wizard->items[item].value;
}

void WizardDestroy(MerlinWizard *wizard)
{
    if (wizard != 0) { free(wizard); }
}
