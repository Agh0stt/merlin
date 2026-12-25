/*
 * xml2code: ahead-of-time Merlin UI generator.
 *
 * This intentionally implements the small XML layout vocabulary documented
 * here instead of linking a general XML parser. All XML is validated at
 * generation time; the resulting application only calls Merlin's C SDK.
 */
#include <ctype.h>
#include <errno.h>
#include <limits.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../programs/lodepng.h"

#define XML_LIMIT (1024u * 1024u)
#define MAX_WIDGETS 128
#define MAX_CONTAINERS 64
#define MAX_TABLE_CELLS 256
#define MAX_TABLE_ROWS 32
#define MAX_GRID_TRACKS 32
#define MAX_LAYOUT_NODES (MAX_WIDGETS + MAX_CONTAINERS + MAX_TABLE_CELLS + MAX_TABLE_ROWS)
#define MAX_LAYOUT_DEPTH 32
#define MAX_CONTROLS 32
#define MAX_FUNCTIONS 32
#define MAX_ACTIONS 128
#define MAX_IMAGES 64
#define MAX_IMAGE_PIXELS 786432u
#define MAX_TOTAL_IMAGE_PIXELS 786432u
#define MAX_ATTRS 40
#define NAME_CAP 96
#define VALUE_CAP 4096
#define ID_CAP 64
#define TEXT_CAP 1024
#define PATH_CAP 4096
#define IMAGE_PATH_CAP 256

enum StyleAlign { STYLE_ALIGN_LEFT, STYLE_ALIGN_CENTER, STYLE_ALIGN_RIGHT };
enum StyleVAlign { STYLE_VALIGN_TOP, STYLE_VALIGN_MIDDLE, STYLE_VALIGN_BOTTOM };
enum StyleWeight { STYLE_WEIGHT_NORMAL, STYLE_WEIGHT_BOLD };
enum StyleTableLayout { STYLE_TABLE_AUTO, STYLE_TABLE_FIXED };
enum StyleCollapse { STYLE_COLLAPSE_SEPARATE, STYLE_COLLAPSE_COLLAPSE };

typedef struct UiStyle {
    unsigned int bgcolor, text_color, text_highlight_color;
    unsigned int cellbg_color, cell_text_highlight_color;
    unsigned int border_color;
    unsigned int selection_bgcolor;
    int has_bgcolor, has_text_color, has_text_highlight_color;
    int has_cellbg_color, has_cell_text_highlight_color, has_border_color;
    int has_selection_bgcolor;
    int padding, border_width;
    int has_padding, has_border_width;
    int text_align, vertical_align, font_weight;
    int has_text_align, has_vertical_align, has_font_weight;
    int table_layout, border_collapse, border_spacing, border_spacing_y;
    int has_table_layout, has_border_collapse, has_border_spacing;
    char font_family[32];
    char bgimage[IMAGE_PATH_CAP];
    int image_index;
} UiStyle;

typedef struct ImageAsset {
    char path[IMAGE_PATH_CAP];
    unsigned int width, height;
    unsigned int *pixels;
} ImageAsset;

typedef enum WidgetKind {
    W_RECT, W_LABEL, W_BUTTON, W_CHECKBOX, W_RADIO_BUTTON,
    W_TEXT_FIELD, W_LIST_BOX, W_COMBO_BOX
} WidgetKind;

typedef struct Widget {
    WidgetKind kind;
    char id[ID_CAP];
    char onclick[ID_CAP];
    char onchange[ID_CAP];
    char group[ID_CAP];
    char text[VALUE_CAP];
    int x, y, width, height, max, group_id, checked;
    unsigned int color;
    UiStyle style;
    int control_index;
    int node_index;
} Widget;

typedef enum LayoutNodeKind {
    NODE_WIDGET, NODE_VBOX, NODE_HBOX, NODE_GRID, NODE_TABLE,
    NODE_TABLE_ROW, NODE_TABLE_CELL
} LayoutNodeKind;

typedef struct LayoutNode {
    LayoutNodeKind kind;
    int parent, first_child, last_child, next_sibling;
    int widget_index;
    int x, y, width, height, spacing, padding;
    int rows, columns, row_gap, column_gap;
    int row, column, rowspan, colspan, header;
    unsigned int color, header_color, border_color;
    UiStyle style;
    int fill_width, fill_height;
} LayoutNode;

typedef enum ActionKind {
    ACTION_CALL, ACTION_SET_TEXT, ACTION_ADD_ITEM, ACTION_SELECT_ITEM
} ActionKind;

typedef struct Action {
    ActionKind kind;
    char name[ID_CAP];
    char target_id[ID_CAP];
    char text[TEXT_CAP];
    int value;
    int reference_index;
} Action;

typedef struct XmlFunction {
    char name[ID_CAP];
    int action_start;
    int action_count;
} XmlFunction;

typedef struct Layout {
    char title[VALUE_CAP];
    char onload[ID_CAP];
    int width, height;
    unsigned int bg;
    UiStyle style;
    Widget widgets[MAX_WIDGETS];
    LayoutNode nodes[MAX_LAYOUT_NODES];
    int count, controls;
    int node_count, container_count;
    int table_cells, table_rows;
    ImageAsset images[MAX_IMAGES];
    int image_count;
    size_t total_image_pixels;
    int root_first_child, root_last_child;
    XmlFunction functions[MAX_FUNCTIONS];
    Action actions[MAX_ACTIONS];
    int function_count, action_count;
} Layout;

typedef struct Parser {
    const char *data;
    size_t length, pos;
    unsigned int line, column;
    char error[512];
} Parser;

typedef struct Attribute {
    char name[NAME_CAP];
    char value[VALUE_CAP];
} Attribute;

typedef struct Tag {
    char name[NAME_CAP];
    Attribute attrs[MAX_ATTRS];
    int attr_count;
    int self_closing;
} Tag;

enum OutputMode { MODE_FULL, MODE_SPLIT, MODE_DIRECT };

static int at_end(const Parser *p) { return p->pos >= p->length; }
static int peek(const Parser *p) { return at_end(p) ? 0 : (unsigned char)p->data[p->pos]; }

static int take(Parser *p)
{
    int c = peek(p);
    if (c != 0) {
        p->pos++;
        if (c == '\n') { p->line++; p->column = 1; }
        else { p->column++; }
    }
    return c;
}

static void fail(Parser *p, const char *format, ...)
{
    va_list ap;
    char detail[384];
    if (p->error[0] != '\0') { return; }
    va_start(ap, format);
    vsnprintf(detail, sizeof(detail), format, ap);
    va_end(ap);
    snprintf(p->error, sizeof(p->error), "line %u, column %u: %s",
        p->line, p->column, detail);
}

static int xml_space(int c)
{
    return c == ' ' || c == '\t' || c == '\r' || c == '\n';
}

static void skip_space(Parser *p)
{
    while (xml_space(peek(p))) { take(p); }
}

static int starts_with(const Parser *p, const char *text)
{
    size_t n = strlen(text);
    return p->pos + n <= p->length && memcmp(p->data + p->pos, text, n) == 0;
}

static size_t layout_extension_length(const char *path)
{
    size_t n = strlen(path);
    if (n >= 5 && path[n - 5] == '.' &&
        tolower((unsigned char)path[n - 4]) == 'm' &&
        tolower((unsigned char)path[n - 3]) == 'x' &&
        tolower((unsigned char)path[n - 2]) == 'm' &&
        tolower((unsigned char)path[n - 1]) == 'l') { return 5; }
    if (n >= 5 && path[n - 5] == '.' &&
        tolower((unsigned char)path[n - 4]) == 'm' &&
        tolower((unsigned char)path[n - 3]) == 'x' &&
        tolower((unsigned char)path[n - 2]) == 'u' &&
        tolower((unsigned char)path[n - 1]) == 'i') { return 5; }
    if (n >= 4 && path[n - 4] == '.' &&
        tolower((unsigned char)path[n - 3]) == 'x' &&
        tolower((unsigned char)path[n - 2]) == 'm' &&
        tolower((unsigned char)path[n - 1]) == 'l') { return 4; }
    return 0;
}

static int skip_until(Parser *p, const char *end)
{
    size_t n = strlen(end);
    while (p->pos + n <= p->length) {
        if (starts_with(p, end)) {
            while (n-- != 0) { take(p); }
            return 1;
        }
        take(p);
    }
    return 0;
}

static void skip_misc(Parser *p)
{
    for (;;) {
        skip_space(p);
        if (starts_with(p, "<!--")) {
            take(p); take(p); take(p); take(p);
            if (!skip_until(p, "-->")) { fail(p, "unterminated XML comment"); }
        } else if (starts_with(p, "<?")) {
            take(p); take(p);
            if (!skip_until(p, "?>")) { fail(p, "unterminated processing instruction"); }
        } else if (starts_with(p, "<!")) {
            fail(p, "DOCTYPE and declarations are not supported");
            return;
        } else {
            return;
        }
        if (p->error[0]) { return; }
    }
}

static int name_start(int c)
{
    return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || c == '_';
}

static int name_char(int c)
{
    return name_start(c) || (c >= '0' && c <= '9') || c == '-' || c == '.';
}

static int read_name(Parser *p, char *out, size_t capacity)
{
    size_t n = 0;
    if (!name_start(peek(p))) { fail(p, "expected an XML name"); return 0; }
    while (name_char(peek(p))) {
        int c = take(p);
        if (n + 1 >= capacity) { fail(p, "XML name is too long"); return 0; }
        out[n++] = (char)c;
    }
    out[n] = '\0';
    return 1;
}

static int append_utf8(Parser *p, char *out, size_t capacity, size_t *length,
    unsigned long value)
{
    unsigned char bytes[4];
    size_t n;
    if (value == 0 || value > 0x10fffful ||
        (value >= 0xd800ul && value <= 0xdffful) ||
        (value < 0x20ul && value != 9ul && value != 10ul && value != 13ul)) {
        fail(p, "invalid XML character reference");
        return 0;
    }
    if (value < 0x80ul) { bytes[0] = (unsigned char)value; n = 1; }
    else if (value < 0x800ul) {
        bytes[0] = (unsigned char)(0xc0u | (value >> 6));
        bytes[1] = (unsigned char)(0x80u | (value & 0x3fu)); n = 2;
    } else if (value < 0x10000ul) {
        bytes[0] = (unsigned char)(0xe0u | (value >> 12));
        bytes[1] = (unsigned char)(0x80u | ((value >> 6) & 0x3fu));
        bytes[2] = (unsigned char)(0x80u | (value & 0x3fu)); n = 3;
    } else {
        bytes[0] = (unsigned char)(0xf0u | (value >> 18));
        bytes[1] = (unsigned char)(0x80u | ((value >> 12) & 0x3fu));
        bytes[2] = (unsigned char)(0x80u | ((value >> 6) & 0x3fu));
        bytes[3] = (unsigned char)(0x80u | (value & 0x3fu)); n = 4;
    }
    if (*length + n >= capacity) { fail(p, "decoded attribute value is too long"); return 0; }
    memcpy(out + *length, bytes, n);
    *length += n;
    out[*length] = '\0';
    return 1;
}

static int read_attribute_value(Parser *p, char *out, size_t capacity)
{
    int quote = peek(p);
    size_t n = 0;
    if (quote != '\'' && quote != '"') { fail(p, "attribute value must be quoted"); return 0; }
    take(p);
    while (!at_end(p) && peek(p) != quote) {
        int c = take(p);
        if (c == '<') { fail(p, "'<' must be escaped in an attribute value"); return 0; }
        if (c == '&') {
            char entity[16]; size_t en = 0; unsigned long number = 0; int base = 10;
            while (!at_end(p) && peek(p) != ';' && en + 1 < sizeof(entity)) {
                entity[en++] = (char)take(p);
            }
            entity[en] = '\0';
            if (peek(p) != ';') { fail(p, "unterminated or oversized entity reference"); return 0; }
            take(p);
            if (!strcmp(entity, "amp")) c = '&';
            else if (!strcmp(entity, "lt")) c = '<';
            else if (!strcmp(entity, "gt")) c = '>';
            else if (!strcmp(entity, "quot")) c = '"';
            else if (!strcmp(entity, "apos")) c = '\'';
            else if (entity[0] == '#') {
                size_t i = 1;
                if (entity[i] == 'x' || entity[i] == 'X') { base = 16; i++; }
                if (entity[i] == '\0') { fail(p, "empty character reference"); return 0; }
                for (; entity[i]; i++) {
                    int d = isdigit((unsigned char)entity[i]) ? entity[i] - '0' :
                        (tolower((unsigned char)entity[i]) >= 'a' &&
                         tolower((unsigned char)entity[i]) <= 'f' ?
                         tolower((unsigned char)entity[i]) - 'a' + 10 : -1);
                    if (d < 0 || d >= base || number > (0x10fffful - (unsigned long)d) / (unsigned long)base) {
                        fail(p, "invalid character reference"); return 0;
                    }
                    number = number * (unsigned long)base + (unsigned long)d;
                }
                if (!append_utf8(p, out, capacity, &n, number)) { return 0; }
                continue;
            } else { fail(p, "unknown XML entity '&%s;'", entity); return 0; }
        }
        if ((unsigned char)c < 0x20 && c != '\t' && c != '\r' && c != '\n') {
            fail(p, "invalid control character in XML attribute"); return 0;
        }
        if (n + 1 >= capacity) { fail(p, "attribute value is too long"); return 0; }
        out[n++] = (char)c;
        out[n] = '\0';
    }
    if (peek(p) != quote) { fail(p, "unterminated attribute value"); return 0; }
    take(p);
    return 1;
}

static int parse_tag(Parser *p, Tag *tag)
{
    memset(tag, 0, sizeof(*tag));
    if (take(p) != '<') { fail(p, "expected '<'"); return 0; }
    if (!read_name(p, tag->name, sizeof(tag->name))) { return 0; }
    for (;;) {
        Attribute *a;
        int separated = 0;
        while (xml_space(peek(p))) { take(p); separated = 1; }
        if (peek(p) == '>') { take(p); return 1; }
        if (peek(p) == '/' && p->pos + 1 < p->length && p->data[p->pos + 1] == '>') {
            take(p); take(p); tag->self_closing = 1; return 1;
        }
        if (!separated) { fail(p, "expected whitespace before an attribute"); return 0; }
        if (tag->attr_count >= MAX_ATTRS) { fail(p, "too many attributes on <%s>", tag->name); return 0; }
        a = &tag->attrs[tag->attr_count];
        if (!read_name(p, a->name, sizeof(a->name))) { return 0; }
        {
            int i;
            for (i = 0; i < tag->attr_count; i++) {
                if (!strcmp(tag->attrs[i].name, a->name)) {
                    fail(p, "duplicate attribute '%s'", a->name); return 0;
                }
            }
        }
        skip_space(p);
        if (take(p) != '=') { fail(p, "expected '=' after attribute '%s'", a->name); return 0; }
        skip_space(p);
        if (!read_attribute_value(p, a->value, sizeof(a->value))) { return 0; }
        tag->attr_count++;
    }
}

static const char *attribute(const Tag *tag, const char *name)
{
    int i;
    for (i = 0; i < tag->attr_count; i++) {
        if (!strcmp(tag->attrs[i].name, name)) { return tag->attrs[i].value; }
    }
    return NULL;
}

static int attr_allowed(Parser *p, const Tag *tag, const char *const *allowed,
    size_t count)
{
    static const char *const style_attrs[] = {
        "bgcolor", "bgimage", "text-color", "font-weight", "font-family",
        "cellbg-color", "cell-text-highlight-color", "text-highlight-color",
        "text-align", "vertical-align", "table-layout", "border-collapse",
        "border-spacing", "border-color", "border-width", "selection-bgcolor",
        "padding"
    };
    int i; size_t j;
    for (i = 0; i < tag->attr_count; i++) {
        for (j = 0; j < count; j++) {
            if (!strcmp(tag->attrs[i].name, allowed[j])) { break; }
        }
        if (j == count) {
            size_t k;
            for (k = 0; k < sizeof(style_attrs) / sizeof(style_attrs[0]); k++) {
                if (!strcmp(tag->attrs[i].name, style_attrs[k])) { break; }
            }
            if (k < sizeof(style_attrs) / sizeof(style_attrs[0])) { continue; }
            fail(p, "unknown attribute '%s' on <%s>", tag->attrs[i].name, tag->name);
            return 0;
        }
    }
    return 1;
}

static const char *required_attr(Parser *p, const Tag *tag, const char *name)
{
    const char *value = attribute(tag, name);
    if (value == NULL) { fail(p, "<%s> requires attribute '%s'", tag->name, name); }
    return value;
}

static int parse_integer(Parser *p, const Tag *tag, const char *name,
    int fallback, int required, int min, int max, int *out)
{
    const char *s = attribute(tag, name); char *end; long value;
    if (s == NULL) {
        if (required) { fail(p, "<%s> requires attribute '%s'", tag->name, name); return 0; }
        *out = fallback; return 1;
    }
    if (*s == '\0') { fail(p, "attribute '%s' cannot be empty", name); return 0; }
    errno = 0; value = strtol(s, &end, 10);
    if (errno == ERANGE || end == s || *end != '\0' || value < min || value > max) {
        fail(p, "attribute '%s' must be an integer in %d..%d", name, min, max); return 0;
    }
    *out = (int)value; return 1;
}

static int parse_dimension(Parser *p, const Tag *tag, const char *name,
    int required, int fallback, int maximum, int allow_fill, int *out,
    int *fill)
{
    const char *value = attribute(tag, name);
    *fill = 0;
    if (value != NULL && !strcmp(value, "fill")) {
        if (!allow_fill) {
            fail(p, "attribute '%s' may use 'fill' only inside a matching layout container", name);
            return 0;
        }
        *fill = 1;
        *out = 0;
        return 1;
    }
    return parse_integer(p, tag, name, fallback, required, 1, maximum, out);
}

static int add_layout_node(Parser *p, Layout *layout, LayoutNodeKind kind,
    int parent, int widget_index, int x, int y, int width, int height,
    int spacing, int padding, int fill_width, int fill_height)
{
    LayoutNode *node;
    int index;
    if (layout->node_count >= MAX_LAYOUT_NODES) {
        fail(p, "layout exceeds %d total widgets and containers", MAX_LAYOUT_NODES);
        return -1;
    }
    if (parent >= layout->node_count || parent < -1) {
        fail(p, "internal layout parent index is invalid");
        return -1;
    }
    index = layout->node_count++;
    node = &layout->nodes[index];
    memset(node, 0, sizeof(*node));
    node->kind = kind;
    node->parent = parent;
    node->first_child = -1;
    node->last_child = -1;
    node->next_sibling = -1;
    node->widget_index = widget_index;
    node->rowspan = 1;
    node->colspan = 1;
    node->x = x;
    node->y = y;
    node->width = width;
    node->height = height;
    node->spacing = spacing;
    node->padding = padding;
    node->fill_width = fill_width;
    node->fill_height = fill_height;
    if (parent < 0) {
        if (layout->root_last_child < 0) layout->root_first_child = index;
        else layout->nodes[layout->root_last_child].next_sibling = index;
        layout->root_last_child = index;
    } else {
        LayoutNode *owner = &layout->nodes[parent];
        if (owner->last_child < 0) owner->first_child = index;
        else layout->nodes[owner->last_child].next_sibling = index;
        owner->last_child = index;
    }
    return index;
}

static int parse_grid_placement(Parser *p, const Layout *layout,
    const Tag *tag, int parent, LayoutNode *node)
{
    int has_row = attribute(tag, "row") != NULL;
    int has_column = attribute(tag, "column") != NULL;
    int has_rowspan = attribute(tag, "rowspan") != NULL;
    int has_colspan = attribute(tag, "colspan") != NULL;
    if (parent < 0 || node == NULL) return 0;
    if (layout->nodes[parent].kind == NODE_GRID) {
        if (!parse_integer(p, tag, "row", 0, 1, 0, MAX_GRID_TRACKS - 1, &node->row) ||
            !parse_integer(p, tag, "column", 0, 1, 0, MAX_GRID_TRACKS - 1, &node->column) ||
            !parse_integer(p, tag, "rowspan", 1, 0, 1, MAX_GRID_TRACKS, &node->rowspan) ||
            !parse_integer(p, tag, "colspan", 1, 0, 1, MAX_GRID_TRACKS, &node->colspan)) {
            return 0;
        }
        return 1;
    }
    if (has_row || has_column || has_rowspan || has_colspan) {
        fail(p, "row, column, rowspan, and colspan are only valid for direct children of Grid");
        return 0;
    }
    return 1;
}

static int parse_boolean(Parser *p, const Tag *tag, const char *name,
    int fallback, int *out)
{
    const char *value = attribute(tag, name);
    if (value == NULL) { *out = fallback; return 1; }
    if (!strcmp(value, "true")) { *out = 1; return 1; }
    if (!strcmp(value, "false")) { *out = 0; return 1; }
    fail(p, "attribute '%s' must be 'true' or 'false'", name);
    return 0;
}

static int parse_color(Parser *p, const Tag *tag, const char *name,
    int required, unsigned int fallback, unsigned int *out)
{
    const char *s = attribute(tag, name); size_t i; unsigned long value = 0;
    if (s == NULL) {
        if (required) { fail(p, "<%s> requires attribute '%s'", tag->name, name); return 0; }
        *out = fallback; return 1;
    }
    if (s[0] != '0' || (s[1] != 'x' && s[1] != 'X') || strlen(s) != 8) {
        fail(p, "attribute '%s' must be a 0xRRGGBB color", name); return 0;
    }
    for (i = 2; s[i]; i++) {
        int d = isdigit((unsigned char)s[i]) ? s[i] - '0' :
            (tolower((unsigned char)s[i]) >= 'a' && tolower((unsigned char)s[i]) <= 'f' ?
             tolower((unsigned char)s[i]) - 'a' + 10 : -1);
        if (d < 0) { fail(p, "attribute '%s' must contain hexadecimal digits", name); return 0; }
        value = (value << 4) | (unsigned long)d;
    }
    *out = (unsigned int)value; return 1;
}

static int parse_style(Parser *p, const Tag *tag, UiStyle *style)
{
    const char *value;
    memset(style, 0, sizeof(*style));
    style->image_index = -1;
    style->text_align = STYLE_ALIGN_LEFT;
    style->vertical_align = STYLE_VALIGN_MIDDLE;
    style->font_weight = STYLE_WEIGHT_NORMAL;
    style->table_layout = STYLE_TABLE_FIXED;
    style->border_collapse = STYLE_COLLAPSE_SEPARATE;
    if (!parse_color(p, tag, "bgcolor", 0, 0, &style->bgcolor) ||
        !parse_color(p, tag, "text-color", 0, 0, &style->text_color) ||
        !parse_color(p, tag, "text-highlight-color", 0, 0xffffffu,
            &style->text_highlight_color) ||
        !parse_color(p, tag, "cellbg-color", 0, 0xffffffu,
            &style->cellbg_color) ||
        !parse_color(p, tag, "cell-text-highlight-color", 0, 0xffffffu,
            &style->cell_text_highlight_color) ||
        !parse_color(p, tag, "border-color", 0, 0, &style->border_color) ||
        !parse_color(p, tag, "selection-bgcolor", 0, 0x000080u,
            &style->selection_bgcolor)) {
        return 0;
    }
    style->has_bgcolor = attribute(tag, "bgcolor") != NULL;
    style->has_text_color = attribute(tag, "text-color") != NULL;
    style->has_text_highlight_color = attribute(tag, "text-highlight-color") != NULL;
    style->has_cellbg_color = attribute(tag, "cellbg-color") != NULL;
    style->has_cell_text_highlight_color =
        attribute(tag, "cell-text-highlight-color") != NULL;
    style->has_border_color = attribute(tag, "border-color") != NULL;
    style->has_selection_bgcolor = attribute(tag, "selection-bgcolor") != NULL;
    if (!parse_integer(p, tag, "padding", 0, 0, 0, 256, &style->padding) ||
        !parse_integer(p, tag, "border-width", 1, 0, 0, 16, &style->border_width)) {
        return 0;
    }
    style->has_padding = attribute(tag, "padding") != NULL;
    style->has_border_width = attribute(tag, "border-width") != NULL;
    if (style->has_border_width && !style->has_border_color) {
        style->border_color = 0x808080u;
        style->has_border_color = 1;
    }
    value = attribute(tag, "text-align");
    if (value != NULL) {
        style->has_text_align = 1;
        if (!strcmp(value, "left")) style->text_align = STYLE_ALIGN_LEFT;
        else if (!strcmp(value, "center")) style->text_align = STYLE_ALIGN_CENTER;
        else if (!strcmp(value, "right")) style->text_align = STYLE_ALIGN_RIGHT;
        else { fail(p, "text-align must be left, center, or right"); return 0; }
    }
    value = attribute(tag, "vertical-align");
    if (value != NULL) {
        style->has_vertical_align = 1;
        if (!strcmp(value, "top")) style->vertical_align = STYLE_VALIGN_TOP;
        else if (!strcmp(value, "middle") || !strcmp(value, "center"))
            style->vertical_align = STYLE_VALIGN_MIDDLE;
        else if (!strcmp(value, "bottom")) style->vertical_align = STYLE_VALIGN_BOTTOM;
        else { fail(p, "vertical-align must be top, middle, or bottom"); return 0; }
    }
    value = attribute(tag, "font-weight");
    if (value != NULL) {
        style->has_font_weight = 1;
        if (!strcmp(value, "normal") || !strcmp(value, "400"))
            style->font_weight = STYLE_WEIGHT_NORMAL;
        else if (!strcmp(value, "bold") || !strcmp(value, "700"))
            style->font_weight = STYLE_WEIGHT_BOLD;
        else { fail(p, "font-weight must be normal, bold, 400, or 700"); return 0; }
    }
    value = attribute(tag, "font-family");
    if (value != NULL) {
        if (strcmp(value, "system") && strcmp(value, "bitmap") && strcmp(value, "vga")) {
            fail(p, "font-family currently supports system, bitmap, or vga"); return 0;
        }
        strcpy(style->font_family, value);
    }
    value = attribute(tag, "table-layout");
    if (value != NULL) {
        style->has_table_layout = 1;
        if (!strcmp(value, "auto")) style->table_layout = STYLE_TABLE_AUTO;
        else if (!strcmp(value, "fixed")) style->table_layout = STYLE_TABLE_FIXED;
        else { fail(p, "table-layout must be auto or fixed"); return 0; }
    }
    value = attribute(tag, "border-collapse");
    if (value != NULL) {
        style->has_border_collapse = 1;
        if (!strcmp(value, "separate")) style->border_collapse = STYLE_COLLAPSE_SEPARATE;
        else if (!strcmp(value, "collapse")) style->border_collapse = STYLE_COLLAPSE_COLLAPSE;
        else { fail(p, "border-collapse must be separate or collapse"); return 0; }
    }
    value = attribute(tag, "border-spacing");
    if (value != NULL) {
        char *end;
        long first, second;
        if (*value == '\0') { fail(p, "border-spacing cannot be empty"); return 0; }
        errno = 0; first = strtol(value, &end, 10);
        if (errno == ERANGE || end == value || first < 0 || first > 128) {
            fail(p, "border-spacing must contain one or two integers in 0..128");
            return 0;
        }
        while (xml_space((unsigned char)*end)) end++;
        if (*end == '\0') second = first;
        else {
            const char *second_start = end;
            errno = 0; second = strtol(second_start, &end, 10);
            if (errno == ERANGE || end == second_start || second < 0 || second > 128) {
                fail(p, "border-spacing must contain one or two integers in 0..128");
                return 0;
            }
            while (xml_space((unsigned char)*end)) end++;
            if (*end != '\0') {
                fail(p, "border-spacing must contain one or two integers in 0..128");
                return 0;
            }
        }
        style->border_spacing = (int)first;
        style->border_spacing_y = (int)second;
        style->has_border_spacing = 1;
    }
    value = attribute(tag, "bgimage");
    if (value != NULL) {
        if (value[0] == '\0' || strlen(value) >= sizeof(style->bgimage)) {
            fail(p, "bgimage must be a nonempty PNG path under %u bytes",
                (unsigned int)sizeof(style->bgimage)); return 0;
        }
        strcpy(style->bgimage, value);
    }
    return 1;
}

static int c_identifier(const char *s)
{
    static const char *const keywords[] = {
        "auto", "break", "case", "char", "const", "continue", "default",
        "do", "double", "else", "enum", "extern", "float", "for", "goto",
        "if", "inline", "int", "long", "register", "restrict", "return",
        "short", "signed", "sizeof", "static", "struct", "switch", "typedef",
        "union", "unsigned", "void", "volatile", "while", "_Alignas",
        "_Alignof", "_Atomic", "_Bool", "_Complex", "_Generic", "_Imaginary",
        "_Noreturn", "_Static_assert", "_Thread_local"
    };
    size_t i; size_t n;
    if (!name_start((unsigned char)s[0]) || s[0] == '_') { return 0; }
    for (i = 1; s[i]; i++) {
        if (!((unsigned char)s[i] >= 'A' && (unsigned char)s[i] <= 'Z') &&
            !((unsigned char)s[i] >= 'a' && (unsigned char)s[i] <= 'z') &&
            !((unsigned char)s[i] >= '0' && (unsigned char)s[i] <= '9') && s[i] != '_') { return 0; }
    }
    n = sizeof(keywords) / sizeof(keywords[0]);
    for (i = 0; i < n; i++) { if (!strcmp(s, keywords[i])) { return 0; } }
    return 1;
}

static int text_is_single_line(const char *s)
{
    while (*s) { if (*s == '\n' || *s == '\r') { return 0; } s++; }
    return 1;
}

static int layout_has_id(const Layout *layout, const char *id)
{
    int i;
    for (i = 0; i < layout->count; i++) {
        if (layout->widgets[i].id[0] && !strcmp(layout->widgets[i].id, id)) { return 1; }
    }
    return 0;
}

static int button_widget_kind(WidgetKind kind)
{
    return kind == W_BUTTON || kind == W_CHECKBOX || kind == W_RADIO_BUTTON;
}

static int radio_group_id(const Layout *layout, const char *name)
{
    int i, next_id = 1;
    for (i = 0; i < layout->count; i++) {
        const Widget *widget = &layout->widgets[i];
        if (widget->kind != W_RADIO_BUTTON) { continue; }
        if (!strcmp(widget->group, name)) { return widget->group_id; }
        if (widget->group_id >= next_id) { next_id = widget->group_id + 1; }
    }
    return next_id;
}

static int add_widget(Parser *p, Layout *layout, WidgetKind kind,
    const Tag *tag, int parent)
{
    static const char *const rect_attrs[] = { "x", "y", "width", "height", "color", "row", "column", "rowspan", "colspan" };
    static const char *const label_attrs[] = { "id", "x", "y", "width", "height", "color", "text", "row", "column", "rowspan", "colspan" };
    static const char *const button_attrs[] = { "id", "x", "y", "width", "height", "text", "onclick", "row", "column", "rowspan", "colspan" };
    static const char *const checkbox_attrs[] = { "id", "x", "y", "width", "height", "text", "checked", "onclick", "onchange", "row", "column", "rowspan", "colspan" };
    static const char *const radio_attrs[] = { "id", "x", "y", "width", "height", "text", "checked", "group", "onclick", "onchange", "row", "column", "rowspan", "colspan" };
    static const char *const field_attrs[] = { "id", "x", "y", "width", "height", "text", "max", "onchange", "row", "column", "rowspan", "colspan" };
    static const char *const list_attrs[] = { "id", "x", "y", "width", "height", "row", "column", "rowspan", "colspan" };
    static const char *const combo_attrs[] = { "id", "x", "y", "width", "row", "column", "rowspan", "colspan" };
    const char *const *allowed = NULL; size_t allowed_count = 0;
    const char *id = NULL, *text = NULL, *onclick = NULL, *onchange = NULL, *group = NULL;
    Widget *w; int fill_width = 0, fill_height = 0, width_required = 0;
    int height_required = 0, node_index;
    if (layout->count >= MAX_WIDGETS) { fail(p, "layout exceeds %d nodes", MAX_WIDGETS); return 0; }
    switch (kind) {
    case W_RECT: allowed = rect_attrs; allowed_count = sizeof(rect_attrs)/sizeof(rect_attrs[0]); break;
    case W_LABEL: allowed = label_attrs; allowed_count = sizeof(label_attrs)/sizeof(label_attrs[0]); break;
    case W_BUTTON: allowed = button_attrs; allowed_count = sizeof(button_attrs)/sizeof(button_attrs[0]); break;
    case W_CHECKBOX: allowed = checkbox_attrs; allowed_count = sizeof(checkbox_attrs)/sizeof(checkbox_attrs[0]); break;
    case W_RADIO_BUTTON: allowed = radio_attrs; allowed_count = sizeof(radio_attrs)/sizeof(radio_attrs[0]); break;
    case W_TEXT_FIELD: allowed = field_attrs; allowed_count = sizeof(field_attrs)/sizeof(field_attrs[0]); break;
    case W_LIST_BOX: allowed = list_attrs; allowed_count = sizeof(list_attrs)/sizeof(list_attrs[0]); break;
    case W_COMBO_BOX: allowed = combo_attrs; allowed_count = sizeof(combo_attrs)/sizeof(combo_attrs[0]); break;
    }
    if (!attr_allowed(p, tag, allowed, allowed_count)) { return 0; }
    if (parent >= 0 && (attribute(tag, "x") != NULL || attribute(tag, "y") != NULL)) {
        fail(p, "children of VBox and HBox are positioned by their container; omit x and y");
        return 0;
    }
    if (parent >= 0 && layout->nodes[parent].kind != NODE_VBOX &&
        layout->nodes[parent].kind != NODE_HBOX &&
        layout->nodes[parent].kind != NODE_GRID &&
        layout->nodes[parent].kind != NODE_TABLE_CELL) {
        fail(p, "widgets must be placed in a VBox, HBox, Grid, or Table Cell");
        return 0;
    }
    w = &layout->widgets[layout->count]; memset(w, 0, sizeof(*w)); w->kind = kind;
    if (!parse_style(p, tag, &w->style)) { return 0; }
    if (kind != W_RECT) {
        id = required_attr(p, tag, "id");
        if (id == NULL) { return 0; }
        if (!c_identifier(id)) { fail(p, "id '%s' must be a non-keyword C identifier not starting with underscore", id); return 0; }
        if (strlen(id) >= sizeof(w->id)) { fail(p, "id '%s' is too long", id); return 0; }
        if (layout_has_id(layout, id)) { fail(p, "duplicate widget id '%s'", id); return 0; }
        strcpy(w->id, id);
    }
    if (button_widget_kind(kind)) {
        onclick = attribute(tag, "onclick");
        if (onclick != NULL) {
            if (!c_identifier(onclick)) {
                fail(p, "Button '%s' onclick must name a non-keyword function", w->id);
                return 0;
            }
            if (strlen(onclick) >= sizeof(w->onclick)) {
                fail(p, "Button '%s' onclick function name is too long", w->id);
                return 0;
            }
            strcpy(w->onclick, onclick);
        }
    }
    if (kind == W_TEXT_FIELD || kind == W_CHECKBOX || kind == W_RADIO_BUTTON) {
        onchange = attribute(tag, "onchange");
        if (onchange != NULL) {
            if (!c_identifier(onchange)) {
                fail(p, "TextField '%s' onchange must name a non-keyword function", w->id);
                return 0;
            }
            if (strlen(onchange) >= sizeof(w->onchange)) {
                fail(p, "TextField '%s' onchange function name is too long", w->id);
                return 0;
            }
            strcpy(w->onchange, onchange);
        }
    }
    if (kind == W_RADIO_BUTTON) {
        group = required_attr(p, tag, "group");
        if (group == NULL) { return 0; }
        if (!c_identifier(group) || strlen(group) >= sizeof(w->group)) {
            fail(p, "RadioButton group must be a short, non-keyword identifier");
            return 0;
        }
        strcpy(w->group, group);
        w->group_id = radio_group_id(layout, group);
    }
    if ((kind == W_CHECKBOX || kind == W_RADIO_BUTTON) &&
        !parse_boolean(p, tag, "checked", 0, &w->checked)) { return 0; }
    width_required = kind == W_RECT || button_widget_kind(kind) ||
        kind == W_TEXT_FIELD || kind == W_LIST_BOX || kind == W_COMBO_BOX ||
        (kind == W_LABEL && parent >= 0);
    height_required = kind == W_RECT || button_widget_kind(kind) ||
        kind == W_TEXT_FIELD || kind == W_LIST_BOX ||
        (kind == W_LABEL && parent >= 0);
    if (kind == W_COMBO_BOX) {
        if (parent >= 0 && (layout->nodes[parent].kind == NODE_GRID ||
            layout->nodes[parent].kind == NODE_TABLE_CELL) &&
            attribute(tag, "width") == NULL) { fill_width = 1; }
        else if (!parse_dimension(p, tag, "width", 1, 0, 1024,
            parent >= 0, &w->width, &fill_width)) { return 0; }
        w->height = 24;
    } else if (kind == W_LABEL && parent < 0) {
        if (!parse_dimension(p, tag, "width", 0, 0, 1024, 0,
                &w->width, &fill_width) ||
            !parse_dimension(p, tag, "height", 0, 16, 768, 0,
                &w->height, &fill_height)) { return 0; }
    } else if (width_required || height_required) {
        int default_fill = parent >= 0 &&
            (layout->nodes[parent].kind == NODE_GRID ||
             layout->nodes[parent].kind == NODE_TABLE_CELL);
        if (default_fill && attribute(tag, "width") == NULL) fill_width = 1;
        else if (!parse_dimension(p, tag, "width", width_required, 0, 1024,
                parent >= 0, &w->width, &fill_width)) { return 0; }
        if (default_fill && attribute(tag, "height") == NULL) fill_height = 1;
        else if (!parse_dimension(p, tag, "height", height_required, 0, 768,
                parent >= 0, &w->height, &fill_height)) { return 0; }
    }
    if (!parse_integer(p, tag, "x", 0, parent < 0, 0, 1024, &w->x) ||
        !parse_integer(p, tag, "y", 0, parent < 0, 0, 768, &w->y)) { return 0; }
    if (kind == W_RECT || kind == W_LABEL) {
        if (!parse_color(p, tag, "color", 1, 0, &w->color)) { return 0; }
        if (kind == W_LABEL && w->style.has_text_color)
            w->color = w->style.text_color;
        if (kind == W_RECT && w->style.has_bgcolor)
            w->color = w->style.bgcolor;
        else if (kind == W_RECT && w->style.has_cellbg_color)
            w->color = w->style.cellbg_color;
    }
    if (kind == W_LABEL || button_widget_kind(kind) || kind == W_TEXT_FIELD) {
        text = attribute(tag, "text");
        if (kind != W_TEXT_FIELD && text == NULL) { fail(p, "<%s> requires attribute 'text'", tag->name); return 0; }
        if (text == NULL) { text = ""; }
        if (strlen(text) >= sizeof(w->text)) { fail(p, "text on widget '%s' is too long", w->id); return 0; }
        if (kind == W_TEXT_FIELD && !text_is_single_line(text)) { fail(p, "TextField '%s' text must be single-line", w->id); return 0; }
        strcpy(w->text, text);
    }
    if (kind == W_LABEL && parent < 0) {
        if (w->width == 0) w->width = (int)strlen(w->text) * 8;
        if (w->height == 0) w->height = 16;
    }
    if (kind == W_TEXT_FIELD) {
        if (!parse_integer(p, tag, "max", 80, 0, 2, 1024, &w->max)) { return 0; }
        if (strlen(w->text) >= (size_t)w->max) { fail(p, "TextField '%s' text does not fit max", w->id); return 0; }
    }
    if (button_widget_kind(kind) || kind == W_TEXT_FIELD || kind == W_LIST_BOX || kind == W_COMBO_BOX) {
        if (layout->controls >= MAX_CONTROLS) { fail(p, "layout exceeds Merlin's %d-control limit", MAX_CONTROLS); return 0; }
        w->control_index = layout->controls++;
    }
    node_index = add_layout_node(p, layout, NODE_WIDGET, parent,
        layout->count, w->x, w->y, w->width, w->height, 0, 0,
        fill_width, fill_height);
    if (node_index < 0) { return 0; }
    w->node_index = node_index;
    if (parent >= 0 &&
        !parse_grid_placement(p, layout, tag, parent,
            &layout->nodes[node_index])) { return 0; }
    layout->count++;
    return 1;
}

static int parse_layout_children(Parser *p, Layout *layout, int parent,
    const char *closing_name, int depth);
static int parse_function(Parser *p, Layout *layout, const Tag *tag);

static int parse_container(Parser *p, Layout *layout, const Tag *tag,
    int parent, int depth)
{
    static const char *const attrs[] = {
        "x", "y", "width", "height", "spacing", "padding",
        "row", "column", "rowspan", "colspan"
    };
    LayoutNodeKind kind;
    int x, y, width, height, spacing, padding, node;
    int fill_width = 0, fill_height = 0;
    if (tag->self_closing) {
        fail(p, "layout container <%s> must contain children", tag->name);
        return 0;
    }
    if (depth >= MAX_LAYOUT_DEPTH) {
        fail(p, "layout container nesting exceeds %d levels", MAX_LAYOUT_DEPTH);
        return 0;
    }
    if (layout->container_count >= MAX_CONTAINERS) {
        fail(p, "layout exceeds %d layout containers", MAX_CONTAINERS);
        return 0;
    }
    if (parent >= 0 && (attribute(tag, "x") != NULL || attribute(tag, "y") != NULL)) {
        fail(p, "nested layout containers are positioned by their parent; omit x and y");
        return 0;
    }
    if (parent >= 0 && layout->nodes[parent].kind != NODE_VBOX &&
        layout->nodes[parent].kind != NODE_HBOX &&
        layout->nodes[parent].kind != NODE_GRID &&
        layout->nodes[parent].kind != NODE_TABLE_CELL) {
        fail(p, "layout containers must be inside a layout container, Grid, or Table Cell");
        return 0;
    }
    if (!attr_allowed(p, tag, attrs, sizeof(attrs) / sizeof(attrs[0]))) { return 0; }
    if (!parse_integer(p, tag, "x", 0, parent < 0, 0, 1024, &x) ||
        !parse_integer(p, tag, "y", 0, parent < 0, 0, 768, &y)) { return 0; }
    if (parent >= 0 && (layout->nodes[parent].kind == NODE_GRID ||
        layout->nodes[parent].kind == NODE_TABLE_CELL)) {
        if (attribute(tag, "width") == NULL) fill_width = 1;
        else if (!parse_dimension(p, tag, "width", 1, 0, 1024, 1,
            &width, &fill_width)) { return 0; }
        if (attribute(tag, "height") == NULL) fill_height = 1;
        else if (!parse_dimension(p, tag, "height", 1, 0, 768, 1,
            &height, &fill_height)) { return 0; }
    } else if (!parse_dimension(p, tag, "width", 1, 0, 1024,
        parent >= 0, &width, &fill_width) ||
        !parse_dimension(p, tag, "height", 1, 0, 768,
        parent >= 0, &height, &fill_height)) { return 0; }
    if (!parse_integer(p, tag, "spacing", 0, 0, 0, 256, &spacing) ||
        !parse_integer(p, tag, "padding", 0, 0, 0, 256, &padding)) { return 0; }
    kind = !strcmp(tag->name, "VBox") ? NODE_VBOX : NODE_HBOX;
    node = add_layout_node(p, layout, kind, parent, -1, x, y, width, height,
        spacing, padding, fill_width, fill_height);
    if (node < 0) { return 0; }
    if (!parse_style(p, tag, &layout->nodes[node].style)) { return 0; }
    if (layout->nodes[node].style.has_padding) {
        layout->nodes[node].padding = layout->nodes[node].style.padding;
    }
    if (parent >= 0 && !parse_grid_placement(p, layout, tag, parent,
        &layout->nodes[node])) { return 0; }
    layout->container_count++;
    return parse_layout_children(p, layout, node, tag->name, depth + 1);
}

static int parse_grid(Parser *p, Layout *layout, const Tag *tag, int parent,
    int depth)
{
    static const char *const attrs[] = {
        "x", "y", "width", "height", "rows", "columns", "row-gap",
        "column-gap", "padding", "row", "column", "rowspan", "colspan"
    };
    int x, y, width, height, rows, columns, row_gap, column_gap, padding;
    int fill_width = 0, fill_height = 0, node;
    if (tag->self_closing) { fail(p, "<Grid> must contain placed children"); return 0; }
    if (depth >= MAX_LAYOUT_DEPTH) {
        fail(p, "layout container nesting exceeds %d levels", MAX_LAYOUT_DEPTH);
        return 0;
    }
    if (layout->container_count >= MAX_CONTAINERS) {
        fail(p, "layout exceeds %d layout containers", MAX_CONTAINERS);
        return 0;
    }
    if (parent >= 0 && layout->nodes[parent].kind != NODE_VBOX &&
        layout->nodes[parent].kind != NODE_HBOX &&
        layout->nodes[parent].kind != NODE_GRID &&
        layout->nodes[parent].kind != NODE_TABLE_CELL) {
        fail(p, "Grid must be inside a layout container or Table Cell");
        return 0;
    }
    if (parent >= 0 && (attribute(tag, "x") != NULL || attribute(tag, "y") != NULL)) {
        fail(p, "nested Grid is positioned by its parent; omit x and y");
        return 0;
    }
    if (!attr_allowed(p, tag, attrs, sizeof(attrs) / sizeof(attrs[0])) ||
        !parse_integer(p, tag, "x", 0, parent < 0, 0, 1024, &x) ||
        !parse_integer(p, tag, "y", 0, parent < 0, 0, 768, &y)) { return 0; }
    if (parent >= 0 && (layout->nodes[parent].kind == NODE_GRID ||
        layout->nodes[parent].kind == NODE_TABLE_CELL)) {
        if (attribute(tag, "width") == NULL) fill_width = 1;
        else if (!parse_dimension(p, tag, "width", 1, 0, 1024, 1,
            &width, &fill_width)) { return 0; }
        if (attribute(tag, "height") == NULL) fill_height = 1;
        else if (!parse_dimension(p, tag, "height", 1, 0, 768, 1,
            &height, &fill_height)) { return 0; }
    } else if (!parse_dimension(p, tag, "width", 1, 0, 1024,
            parent >= 0, &width, &fill_width) ||
        !parse_dimension(p, tag, "height", 1, 0, 768,
            parent >= 0, &height, &fill_height)) { return 0; }
    if (!parse_integer(p, tag, "rows", 0, 1, 1, MAX_GRID_TRACKS, &rows) ||
        !parse_integer(p, tag, "columns", 0, 1, 1, MAX_GRID_TRACKS, &columns) ||
        !parse_integer(p, tag, "row-gap", 0, 0, 0, 256, &row_gap) ||
        !parse_integer(p, tag, "column-gap", 0, 0, 0, 256, &column_gap) ||
        !parse_integer(p, tag, "padding", 0, 0, 0, 256, &padding)) { return 0; }
    node = add_layout_node(p, layout, NODE_GRID, parent, -1, x, y, width,
        height, 0, padding, fill_width, fill_height);
    if (node < 0) { return 0; }
    if (!parse_style(p, tag, &layout->nodes[node].style)) { return 0; }
    if (layout->nodes[node].style.has_padding) {
        layout->nodes[node].padding = layout->nodes[node].style.padding;
    }
    layout->nodes[node].rows = rows;
    layout->nodes[node].columns = columns;
    layout->nodes[node].row_gap = row_gap;
    layout->nodes[node].column_gap = column_gap;
    if (parent >= 0 && !parse_grid_placement(p, layout, tag, parent,
        &layout->nodes[node])) { return 0; }
    layout->container_count++;
    return parse_layout_children(p, layout, node, "Grid", depth + 1);
}

static int parse_table_cell(Parser *p, Layout *layout, int row_node,
    const Tag *tag, int depth)
{
    static const char *const attrs[] = { "header" };
    int node, header = 0, first_child;
    if (!attr_allowed(p, tag, attrs, sizeof(attrs) / sizeof(attrs[0])) ||
        !parse_boolean(p, tag, "header", 0, &header)) { return 0; }
    if (layout->table_cells >= MAX_TABLE_CELLS) {
        fail(p, "layout exceeds %d Table cells", MAX_TABLE_CELLS);
        return 0;
    }
    node = add_layout_node(p, layout, NODE_TABLE_CELL, row_node, -1,
        0, 0, 0, 0, 0, 0, 0, 0);
    if (node < 0) { return 0; }
    if (!parse_style(p, tag, &layout->nodes[node].style)) { return 0; }
    layout->nodes[node].header = header;
    if (layout->nodes[node].style.has_padding)
        layout->nodes[node].padding = layout->nodes[node].style.padding;
    layout->table_cells++;
    if (!tag->self_closing &&
        !parse_layout_children(p, layout, node, "Cell", depth + 1)) { return 0; }
    first_child = layout->nodes[node].first_child;
    if (first_child >= 0 && layout->nodes[first_child].next_sibling >= 0) {
        fail(p, "each Table Cell may contain at most one widget or nested container");
        return 0;
    }
    return 1;
}

static int parse_table_row(Parser *p, Layout *layout, int table_node,
    const Tag *tag, int depth)
{
    int node, cells = 0;
    if (!attr_allowed(p, tag, NULL, 0)) {
        if (!p->error[0]) fail(p, "<Row> must contain Table Cells");
        return 0;
    }
    if (tag->self_closing) {
        fail(p, "<Row> must have no attributes and must contain Table Cells");
        return 0;
    }
    if (layout->table_rows >= MAX_TABLE_ROWS) {
        fail(p, "layout exceeds %d Table rows", MAX_TABLE_ROWS);
        return 0;
    }
    node = add_layout_node(p, layout, NODE_TABLE_ROW, table_node, -1,
        0, 0, 0, 0, 0, 0, 0, 0);
    if (node < 0) { return 0; }
    if (!parse_style(p, tag, &layout->nodes[node].style)) { return 0; }
    layout->table_rows++;
    for (;;) {
        Tag child;
        skip_misc(p);
        if (p->error[0]) { return 0; }
        if (at_end(p)) { fail(p, "missing </Row>"); return 0; }
        if (starts_with(p, "</")) {
            char close_name[NAME_CAP];
            take(p); take(p);
            if (!read_name(p, close_name, sizeof(close_name))) { return 0; }
            skip_space(p);
            if (take(p) != '>') { fail(p, "expected '>' after closing tag"); return 0; }
            if (strcmp(close_name, "Row")) {
                fail(p, "expected </Row>, found </%s>", close_name);
                return 0;
            }
            break;
        }
        if (peek(p) != '<') {
            if (!xml_space(peek(p))) { fail(p, "Table rows may only contain Cell elements"); return 0; }
            take(p); continue;
        }
        if (!parse_tag(p, &child)) { return 0; }
        if (strcmp(child.name, "Cell")) {
            fail(p, "<Row> may only contain <Cell> elements");
            return 0;
        }
        if (cells >= MAX_GRID_TRACKS) {
            fail(p, "Table row exceeds %d columns", MAX_GRID_TRACKS);
            return 0;
        }
        if (!parse_table_cell(p, layout, node, &child, depth + 1)) { return 0; }
        layout->nodes[layout->nodes[node].last_child].column = cells;
        cells++;
    }
    if (cells != layout->nodes[table_node].columns) {
        fail(p, "Table Row contains %d Cells; Table requires %d", cells,
            layout->nodes[table_node].columns);
        return 0;
    }
    return 1;
}

static int parse_table(Parser *p, Layout *layout, const Tag *tag, int parent,
    int depth)
{
    static const char *const attrs[] = {
        "x", "y", "width", "height", "rows", "columns", "row-gap",
        "column-gap", "padding", "background", "header-bg", "border-color",
        "row", "column", "rowspan", "colspan"
    };
    int x, y, width, height, rows, columns, row_gap, column_gap, padding;
    int fill_width = 0, fill_height = 0, node, found_rows = 0;
    if (tag->self_closing) { fail(p, "<Table> must contain Row elements"); return 0; }
    if (depth >= MAX_LAYOUT_DEPTH) {
        fail(p, "layout container nesting exceeds %d levels", MAX_LAYOUT_DEPTH);
        return 0;
    }
    if (layout->container_count >= MAX_CONTAINERS) {
        fail(p, "layout exceeds %d layout containers", MAX_CONTAINERS);
        return 0;
    }
    if (parent >= 0 && layout->nodes[parent].kind != NODE_VBOX &&
        layout->nodes[parent].kind != NODE_HBOX &&
        layout->nodes[parent].kind != NODE_GRID &&
        layout->nodes[parent].kind != NODE_TABLE_CELL) {
        fail(p, "Table must be inside a layout container, Grid, or Table Cell");
        return 0;
    }
    if (parent >= 0 && (attribute(tag, "x") != NULL || attribute(tag, "y") != NULL)) {
        fail(p, "nested Table is positioned by its parent; omit x and y");
        return 0;
    }
    if (!attr_allowed(p, tag, attrs, sizeof(attrs) / sizeof(attrs[0])) ||
        !parse_integer(p, tag, "x", 0, parent < 0, 0, 1024, &x) ||
        !parse_integer(p, tag, "y", 0, parent < 0, 0, 768, &y)) { return 0; }
    if (parent >= 0 && (layout->nodes[parent].kind == NODE_GRID ||
        layout->nodes[parent].kind == NODE_TABLE_CELL)) {
        if (attribute(tag, "width") == NULL) fill_width = 1;
        else if (!parse_dimension(p, tag, "width", 1, 0, 1024, 1,
            &width, &fill_width)) { return 0; }
        if (attribute(tag, "height") == NULL) fill_height = 1;
        else if (!parse_dimension(p, tag, "height", 1, 0, 768, 1,
            &height, &fill_height)) { return 0; }
    } else if (!parse_dimension(p, tag, "width", 1, 0, 1024,
            parent >= 0, &width, &fill_width) ||
        !parse_dimension(p, tag, "height", 1, 0, 768,
            parent >= 0, &height, &fill_height)) { return 0; }
    if (!parse_integer(p, tag, "rows", 0, 1, 1, MAX_TABLE_ROWS, &rows) ||
        !parse_integer(p, tag, "columns", 0, 1, 1, MAX_GRID_TRACKS, &columns) ||
        !parse_integer(p, tag, "row-gap", 0, 0, 0, 256, &row_gap) ||
        !parse_integer(p, tag, "column-gap", 0, 0, 0, 256, &column_gap) ||
        !parse_integer(p, tag, "padding", 4, 0, 0, 256, &padding)) { return 0; }
    if (rows * columns > MAX_TABLE_CELLS) {
        fail(p, "Table exceeds %d total cells", MAX_TABLE_CELLS);
        return 0;
    }
    node = add_layout_node(p, layout, NODE_TABLE, parent, -1, x, y, width,
        height, 0, padding, fill_width, fill_height);
    if (node < 0) { return 0; }
    if (!parse_style(p, tag, &layout->nodes[node].style)) { return 0; }
    if (layout->nodes[node].style.has_padding) {
        layout->nodes[node].padding = layout->nodes[node].style.padding;
    }
    layout->nodes[node].rows = rows;
    layout->nodes[node].columns = columns;
    layout->nodes[node].row_gap = row_gap;
    layout->nodes[node].column_gap = column_gap;
    if (layout->nodes[node].style.has_border_spacing) {
        layout->nodes[node].column_gap = layout->nodes[node].style.border_spacing;
        layout->nodes[node].row_gap = layout->nodes[node].style.border_spacing_y;
    }
    if (layout->nodes[node].style.border_collapse == STYLE_COLLAPSE_COLLAPSE) {
        layout->nodes[node].column_gap = 0;
        layout->nodes[node].row_gap = 0;
    }
    if (!parse_color(p, tag, "background", 0, 0xffffffu,
        &layout->nodes[node].color) ||
        !parse_color(p, tag, "header-bg", 0, 0xd8dde6u,
        &layout->nodes[node].header_color) ||
        !parse_color(p, tag, "border-color", 0, 0x808080u,
        &layout->nodes[node].border_color)) { return 0; }
    if (layout->nodes[node].style.has_bgcolor)
        layout->nodes[node].color = layout->nodes[node].style.bgcolor;
    if (layout->nodes[node].style.has_border_color)
        layout->nodes[node].border_color = layout->nodes[node].style.border_color;
    if (parent >= 0 && !parse_grid_placement(p, layout, tag, parent,
        &layout->nodes[node])) { return 0; }
    layout->container_count++;
    for (;;) {
        Tag child;
        skip_misc(p);
        if (p->error[0]) { return 0; }
        if (at_end(p)) { fail(p, "missing </Table>"); return 0; }
        if (starts_with(p, "</")) {
            char close_name[NAME_CAP];
            take(p); take(p);
            if (!read_name(p, close_name, sizeof(close_name))) { return 0; }
            skip_space(p);
            if (take(p) != '>') { fail(p, "expected '>' after closing tag"); return 0; }
            if (strcmp(close_name, "Table")) {
                fail(p, "expected </Table>, found </%s>", close_name);
                return 0;
            }
            break;
        }
        if (peek(p) != '<') {
            if (!xml_space(peek(p))) { fail(p, "Table may only contain Row elements"); return 0; }
            take(p); continue;
        }
        if (!parse_tag(p, &child)) { return 0; }
        if (strcmp(child.name, "Row")) {
            fail(p, "<Table> may only contain <Row> elements");
            return 0;
        }
        if (found_rows >= rows) {
            fail(p, "Table contains more rows than its rows attribute");
            return 0;
        }
        if (!parse_table_row(p, layout, node, &child, depth + 1)) { return 0; }
        found_rows++;
    }
    if (found_rows != rows) {
        fail(p, "Table contains %d Rows; its rows attribute is %d", found_rows, rows);
        return 0;
    }
    return 1;
}

static int parse_layout_children(Parser *p, Layout *layout, int parent,
    const char *closing_name, int depth)
{
    for (;;) {
        Tag tag;
        skip_misc(p);
        if (p->error[0]) { return 0; }
        if (at_end(p)) {
            fail(p, "missing </%s>", closing_name);
            return 0;
        }
        if (starts_with(p, "</")) {
            char close_name[NAME_CAP];
            take(p); take(p);
            if (!read_name(p, close_name, sizeof(close_name))) { return 0; }
            skip_space(p);
            if (take(p) != '>') { fail(p, "expected '>' after closing tag"); return 0; }
            if (strcmp(close_name, closing_name)) {
                fail(p, "expected </%s>, found </%s>", closing_name, close_name);
                return 0;
            }
            return 1;
        }
        if (peek(p) != '<') {
            if (!xml_space(peek(p))) {
                fail(p, "text content is not allowed; put text in an attribute");
                return 0;
            }
            take(p);
            continue;
        }
        if (!parse_tag(p, &tag)) { return 0; }
        if (!strcmp(tag.name, "function")) {
            if (parent >= 0) {
                fail(p, "XML action functions must be direct children of <Window>");
                return 0;
            }
            if (!parse_function(p, layout, &tag)) { return 0; }
        } else if (!strcmp(tag.name, "VBox") || !strcmp(tag.name, "HBox")) {
            if (!parse_container(p, layout, &tag, parent, depth)) { return 0; }
        } else if (!strcmp(tag.name, "Grid")) {
            if (!parse_grid(p, layout, &tag, parent, depth)) { return 0; }
        } else if (!strcmp(tag.name, "Table")) {
            if (!parse_table(p, layout, &tag, parent, depth)) { return 0; }
        } else {
            WidgetKind kind;
            if (!tag.self_closing) {
                fail(p, "widget <%s> must be self-closing", tag.name);
                return 0;
            }
            if (!strcmp(tag.name, "Rect")) kind = W_RECT;
            else if (!strcmp(tag.name, "Label")) kind = W_LABEL;
            else if (!strcmp(tag.name, "Button")) kind = W_BUTTON;
            else if (!strcmp(tag.name, "CheckBox")) kind = W_CHECKBOX;
            else if (!strcmp(tag.name, "RadioButton")) kind = W_RADIO_BUTTON;
            else if (!strcmp(tag.name, "TextField")) kind = W_TEXT_FIELD;
            else if (!strcmp(tag.name, "ListBox")) kind = W_LIST_BOX;
            else if (!strcmp(tag.name, "ComboBox")) kind = W_COMBO_BOX;
            else {
                fail(p, "unsupported element <%s>", tag.name);
                return 0;
            }
            if (!add_widget(p, layout, kind, &tag, parent)) { return 0; }
        }
    }
}

static int resolve_layout_node(Parser *p, Layout *layout, int index,
    int depth);

static int apply_node_bounds(Layout *layout, int node_index)
{
    const LayoutNode *node = &layout->nodes[node_index];
    if (node->kind == NODE_WIDGET) {
        Widget *widget = &layout->widgets[node->widget_index];
        widget->x = node->x;
        widget->y = node->y;
        widget->width = node->width;
        widget->height = node->height;
    }
    return 1;
}

static int resolve_grid(Parser *p, Layout *layout, int index, int depth)
{
    LayoutNode *grid = &layout->nodes[index];
    unsigned char occupied[MAX_GRID_TRACKS][MAX_GRID_TRACKS] = {{ 0 }};
    int inner_width = grid->width - 2 * grid->padding;
    int inner_height = grid->height - 2 * grid->padding;
    int track_width, track_height, width_remainder, height_remainder;
    int available_width, available_height, child, row, column;
    if (depth > MAX_LAYOUT_DEPTH) {
        fail(p, "layout container nesting exceeds %d levels", MAX_LAYOUT_DEPTH);
        return 0;
    }
    if (inner_width <= 0 || inner_height <= 0) {
        fail(p, "Grid is too small for its padding");
        return 0;
    }
    available_width = inner_width - (grid->columns - 1) * grid->column_gap;
    available_height = inner_height - (grid->rows - 1) * grid->row_gap;
    if (available_width < grid->columns || available_height < grid->rows) {
        fail(p, "Grid gaps leave no positive size for every row and column");
        return 0;
    }
    track_width = available_width / grid->columns;
    track_height = available_height / grid->rows;
    width_remainder = available_width % grid->columns;
    height_remainder = available_height % grid->rows;
    for (child = grid->first_child; child >= 0;
        child = layout->nodes[child].next_sibling) {
        LayoutNode *item = &layout->nodes[child];
        int end_row = item->row + item->rowspan;
        int end_column = item->column + item->colspan;
        int cell_x, cell_y, cell_width = 0, cell_height = 0;
        if (item->row < 0 || item->column < 0 || item->rowspan < 1 ||
            item->colspan < 1 || end_row > grid->rows ||
            end_column > grid->columns) {
            fail(p, "Grid child row/column span lies outside the declared tracks");
            return 0;
        }
        for (row = item->row; row < end_row; row++) {
            for (column = item->column; column < end_column; column++) {
                if (occupied[row][column]) {
                    fail(p, "Grid children overlap at row %d, column %d", row, column);
                    return 0;
                }
                occupied[row][column] = 1;
            }
        }
        cell_x = grid->x + grid->padding;
        for (column = 0; column < item->column; column++)
            cell_x += track_width + (column < width_remainder ? 1 : 0) + grid->column_gap;
        for (column = item->column; column < end_column; column++)
            cell_width += track_width + (column < width_remainder ? 1 : 0) +
                (column + 1 < end_column ? grid->column_gap : 0);
        cell_y = grid->y + grid->padding;
        for (row = 0; row < item->row; row++)
            cell_y += track_height + (row < height_remainder ? 1 : 0) + grid->row_gap;
        for (row = item->row; row < end_row; row++)
            cell_height += track_height + (row < height_remainder ? 1 : 0) +
                (row + 1 < end_row ? grid->row_gap : 0);
        if (item->fill_width) item->width = cell_width;
        if (item->fill_height) item->height = cell_height;
        if (item->width <= 0 || item->height <= 0 ||
            item->width > cell_width || item->height > cell_height) {
            fail(p, "Grid child is larger than its row/column span");
            return 0;
        }
        item->x = cell_x;
        item->y = cell_y;
        apply_node_bounds(layout, child);
        if (!resolve_layout_node(p, layout, child, depth + 1)) return 0;
    }
    return 1;
}

static int resolve_table_cell(Parser *p, Layout *layout, int index, int depth)
{
    LayoutNode *cell = &layout->nodes[index];
    int child = cell->first_child;
    int inner_width = cell->width - 2 * cell->padding;
    int inner_height = cell->height - 2 * cell->padding;
    LayoutNode *item;
    if (child < 0) return 1;
    if (inner_width <= 0 || inner_height <= 0) {
        fail(p, "Table Cell is too small for its padding");
        return 0;
    }
    item = &layout->nodes[child];
    if (item->fill_width) item->width = inner_width;
    if (item->fill_height) item->height = inner_height;
    if (item->width <= 0 || item->height <= 0 ||
        item->width > inner_width || item->height > inner_height) {
        fail(p, "Table Cell child is larger than its padded cell");
        return 0;
    }
    item->x = cell->x + cell->padding;
    item->y = cell->y + cell->padding;
    apply_node_bounds(layout, child);
    return resolve_layout_node(p, layout, child, depth + 1);
}

static int measure_node_min_width(const Layout *layout, int index)
{
    const LayoutNode *node = &layout->nodes[index];
    int child;
    int width = 0;
    if (node->kind == NODE_WIDGET) {
        const Widget *widget = &layout->widgets[node->widget_index];
        if (widget->kind == W_RECT) width = widget->width;
        else if (widget->kind == W_LABEL || button_widget_kind(widget->kind))
            width = (int)strlen(widget->text) * 8 + 12;
        else if (widget->kind == W_TEXT_FIELD) width = 48;
        else if (widget->kind == W_COMBO_BOX) width = 40;
        else width = 24;
        if (widget->style.has_padding) width += 2 * widget->style.padding;
        if (widget->width > width) width = widget->width;
        return width;
    }
    if (node->kind == NODE_HBOX) width = node->padding * 2;
    else width = node->padding * 2;
    for (child = node->first_child; child >= 0;
        child = layout->nodes[child].next_sibling) {
        int child_width = measure_node_min_width(layout, child);
        if (node->kind == NODE_HBOX) width += child_width;
        else if (child_width > width) width = child_width;
    }
    if (node->kind == NODE_HBOX && node->first_child >= 0) {
        int count = 0;
        for (child = node->first_child; child >= 0;
            child = layout->nodes[child].next_sibling) count++;
        width += (count - 1) * node->spacing;
    }
    if (node->width > width) width = node->width;
    return width < 1 ? 1 : width;
}

static int resolve_table(Parser *p, Layout *layout, int index, int depth)
{
    LayoutNode *table = &layout->nodes[index];
    int available_width = table->width - (table->columns - 1) * table->column_gap;
    int available_height = table->height - (table->rows - 1) * table->row_gap;
    int cell_width, cell_height, width_remainder, height_remainder;
    int column_width[MAX_GRID_TRACKS];
    int row_index = 0, row_node;
    if (depth > MAX_LAYOUT_DEPTH) {
        fail(p, "layout container nesting exceeds %d levels", MAX_LAYOUT_DEPTH);
        return 0;
    }
    if (available_width < table->columns || available_height < table->rows) {
        fail(p, "Table gaps leave no positive size for every cell");
        return 0;
    }
    if (table->style.has_table_layout && table->style.table_layout == STYLE_TABLE_AUTO) {
        int minimum[MAX_GRID_TRACKS];
        int total_minimum = 0;
        int remainder;
        int column;
        for (column = 0; column < table->columns; column++) minimum[column] = 1;
        for (row_node = table->first_child; row_node >= 0;
            row_node = layout->nodes[row_node].next_sibling) {
            int cell_node;
            for (cell_node = layout->nodes[row_node].first_child; cell_node >= 0;
                cell_node = layout->nodes[cell_node].next_sibling) {
                const LayoutNode *cell = &layout->nodes[cell_node];
                int cell_padding = cell->style.has_padding ? cell->style.padding : table->padding;
                int preferred = cell->first_child < 0 ? 1 :
                    measure_node_min_width(layout, cell->first_child) + 2 * cell_padding;
                if (preferred > minimum[cell->column]) minimum[cell->column] = preferred;
            }
        }
        for (column = 0; column < table->columns; column++) total_minimum += minimum[column];
        if (total_minimum > available_width) {
            fail(p, "Table content needs %d pixels but its width provides %d", total_minimum, available_width);
            return 0;
        }
        remainder = available_width - total_minimum;
        for (column = 0; column < table->columns; column++) {
            int extra = (column + 1 == table->columns) ? remainder :
                ((available_width - total_minimum) * minimum[column]) / total_minimum;
            column_width[column] = minimum[column] + extra;
            remainder -= extra;
        }
    } else {
        cell_width = available_width / table->columns;
        width_remainder = available_width % table->columns;
        for (row_node = 0; row_node < table->columns; row_node++)
            column_width[row_node] = cell_width + (row_node < width_remainder ? 1 : 0);
    }
    cell_height = available_height / table->rows;
    height_remainder = available_height % table->rows;
    for (row_node = table->first_child; row_node >= 0;
        row_node = layout->nodes[row_node].next_sibling, row_index++) {
        LayoutNode *row = &layout->nodes[row_node];
        int column_index = 0, cell_node;
        row->x = table->x;
        row->y = table->y + row_index * (cell_height + table->row_gap) +
            (row_index < height_remainder ? row_index : height_remainder);
        row->width = table->width;
        row->height = cell_height + (row_index < height_remainder ? 1 : 0);
        for (cell_node = row->first_child; cell_node >= 0;
            cell_node = layout->nodes[cell_node].next_sibling, column_index++) {
            LayoutNode *cell = &layout->nodes[cell_node];
            int cell_x = table->x;
            int col;
            for (col = 0; col < column_index; col++)
                cell_x += column_width[col] + table->column_gap;
            cell->x = cell_x;
            cell->y = row->y;
            cell->width = column_width[column_index];
            cell->height = row->height;
            if (!cell->style.has_padding) cell->padding = table->padding;
            if (!resolve_table_cell(p, layout, cell_node, depth + 1)) return 0;
        }
    }
    return 1;
}

static int resolve_layout_node(Parser *p, Layout *layout, int index,
    int depth)
{
    LayoutNode *container = &layout->nodes[index];
    int vertical, child, count = 0, cursor, inner_width, inner_height;
    int available_main, fixed_main = 0, fill_count = 0;
    if (depth > MAX_LAYOUT_DEPTH) {
        fail(p, "layout container nesting exceeds %d levels", MAX_LAYOUT_DEPTH);
        return 0;
    }
    if (container->kind == NODE_WIDGET) { return 1; }
    if (container->kind == NODE_GRID) return resolve_grid(p, layout, index, depth);
    if (container->kind == NODE_TABLE) return resolve_table(p, layout, index, depth);
    if (container->kind == NODE_TABLE_CELL) return resolve_table_cell(p, layout, index, depth);
    if (container->kind != NODE_VBOX && container->kind != NODE_HBOX) {
        fail(p, "internal layout contains a Table Row outside Table resolution");
        return 0;
    }
    vertical = container->kind == NODE_VBOX;
    inner_width = container->width - 2 * container->padding;
    inner_height = container->height - 2 * container->padding;
    if (inner_width <= 0 || inner_height <= 0) {
        fail(p, "%s is too small for its padding", vertical ? "VBox" : "HBox");
        return 0;
    }
    for (child = container->first_child; child >= 0;
        child = layout->nodes[child].next_sibling) { count++; }
    if (count == 0) {
        fail(p, "%s must contain at least one widget or nested container",
            vertical ? "VBox" : "HBox");
        return 0;
    }
    available_main = vertical ? inner_height : inner_width;
    for (child = container->first_child; child >= 0;
        child = layout->nodes[child].next_sibling) {
        const LayoutNode *item = &layout->nodes[child];
        int fills_main = vertical ? item->fill_height : item->fill_width;
        if (fills_main) fill_count++;
        else fixed_main += vertical ? item->height : item->width;
    }
    fixed_main += (count - 1) * container->spacing;
    if (fixed_main > available_main) {
        fail(p, "%s fixed children and spacing exceed its main-axis size",
            vertical ? "VBox" : "HBox");
        return 0;
    }
    cursor = (vertical ? container->y : container->x) + container->padding;
    for (child = container->first_child; child >= 0;
        child = layout->nodes[child].next_sibling) {
        LayoutNode *item = &layout->nodes[child];
        int main_size, cross_size, cross_limit;
        if (vertical) {
            cross_limit = inner_width;
            if (item->fill_width) item->width = cross_limit;
            if (item->fill_height) {
                int remaining = available_main - fixed_main;
                item->height = remaining / fill_count;
                if (remaining % fill_count != 0) {
                    int fills_seen = 0, probe;
                    for (probe = container->first_child; probe >= 0 && probe != child;
                        probe = layout->nodes[probe].next_sibling) {
                        if (layout->nodes[probe].fill_height) fills_seen++;
                    }
                    if (fills_seen < remaining % fill_count) item->height++;
                }
            }
            cross_size = item->width;
            main_size = item->height;
            item->x = container->x + container->padding;
            item->y = cursor;
        } else {
            cross_limit = inner_height;
            if (item->fill_height) item->height = cross_limit;
            if (item->fill_width) {
                int remaining = available_main - fixed_main;
                item->width = remaining / fill_count;
                if (remaining % fill_count != 0) {
                    int fills_seen = 0, probe;
                    for (probe = container->first_child; probe >= 0 && probe != child;
                        probe = layout->nodes[probe].next_sibling) {
                        if (layout->nodes[probe].fill_width) fills_seen++;
                    }
                    if (fills_seen < remaining % fill_count) item->width++;
                }
            }
            cross_size = item->height;
            main_size = item->width;
            item->x = cursor;
            item->y = container->y + container->padding;
        }
        if (main_size <= 0 || cross_size <= 0 || cross_size > cross_limit) {
            fail(p, "%s child does not fit the container's available size",
                vertical ? "VBox" : "HBox");
            return 0;
        }
        if (item->kind == NODE_WIDGET) {
            Widget *widget = &layout->widgets[item->widget_index];
            widget->x = item->x;
            widget->y = item->y;
            widget->width = item->width;
            widget->height = item->height;
        }
        cursor += main_size;
        if (item->next_sibling >= 0) cursor += container->spacing;
        if (!resolve_layout_node(p, layout, child, depth + 1)) { return 0; }
    }
    return 1;
}

static int resolve_layout(Parser *p, Layout *layout)
{
    int index;
    for (index = layout->root_first_child; index >= 0;
        index = layout->nodes[index].next_sibling) {
        LayoutNode *node = &layout->nodes[index];
        if (node->x > layout->width || node->y > layout->height ||
            node->width > layout->width - node->x ||
            node->height > layout->height - node->y) {
            fail(p, "layout element lies outside the Window bounds");
            return 0;
        }
        if (node->kind != NODE_WIDGET &&
            !resolve_layout_node(p, layout, index, 1)) { return 0; }
    }
    for (index = 0; index < layout->count; index++) {
        Widget *w = &layout->widgets[index];
        if (w->x < 0 || w->y < 0 || w->x > layout->width || w->y > layout->height) {
            fail(p, "widget '%s' lies outside the Window bounds", w->id[0] ? w->id : "Rect");
            return 0;
        }
        if (w->kind == W_TEXT_FIELD && (w->width < 24 || w->height < 20)) {
            fail(p, "TextField '%s' must be at least 24x20", w->id); return 0;
        }
        if (w->kind == W_LIST_BOX && (w->width < 24 || w->height < 24)) {
            fail(p, "ListBox '%s' must be at least 24x24", w->id); return 0;
        }
        if (w->kind == W_COMBO_BOX && w->width < 40) {
            fail(p, "ComboBox '%s' must be at least 40 pixels wide", w->id); return 0;
        }
        if (w->kind == W_BUTTON && (w->width < 8 || w->height < 8)) {
            fail(p, "Button '%s' must be at least 8x8", w->id); return 0;
        }
        if ((w->kind == W_CHECKBOX || w->kind == W_RADIO_BUTTON) &&
            (w->height < 20 || w->width < 30 || strlen(w->text) > 256 ||
             strlen(w->text) > (size_t)(w->width - 30) / 8u)) {
            fail(p, "%s '%s' must be at least 30x20 and wide enough for its label",
                w->kind == W_CHECKBOX ? "CheckBox" : "RadioButton", w->id);
            return 0;
        }
        if ((w->kind == W_RECT || button_widget_kind(w->kind) ||
             w->kind == W_TEXT_FIELD || w->kind == W_LIST_BOX ||
             w->kind == W_COMBO_BOX ||
             (w->kind == W_LABEL && layout->nodes[w->node_index].parent >= 0)) &&
            (w->width <= 0 || w->height <= 0 ||
             w->width > layout->width - w->x ||
             w->height > layout->height - w->y)) {
            fail(p, "widget '%s' lies outside the Window bounds",
                w->id[0] ? w->id : "Rect");
            return 0;
        }
    }
    return 1;
}

static int find_widget_index(const Layout *layout, const char *id)
{
    int i;
    for (i = 0; i < layout->count; i++) {
        if (!strcmp(layout->widgets[i].id, id)) { return i; }
    }
    return -1;
}

static int find_function_index(const Layout *layout, const char *name)
{
    int i;
    for (i = 0; i < layout->function_count; i++) {
        if (!strcmp(layout->functions[i].name, name)) { return i; }
    }
    return -1;
}

static int has_value_binding(const char *text)
{
    return strstr(text, "${") != NULL;
}

static int layout_has_value_bindings(const Layout *layout)
{
    int i;
    for (i = 0; i < layout->action_count; i++) {
        const Action *action = &layout->actions[i];
        if ((action->kind == ACTION_SET_TEXT || action->kind == ACTION_ADD_ITEM) &&
            has_value_binding(action->text)) { return 1; }
    }
    return 0;
}

static int validate_value_bindings(Parser *p, const Layout *layout,
    const char *text)
{
    const char *cursor = text;
    while ((cursor = strstr(cursor, "${")) != NULL) {
        const char *end = strchr(cursor + 2, '}');
        char id[ID_CAP]; size_t length; int index;
        if (end == NULL) {
            fail(p, "unterminated MXML value binding; expected ${TextFieldId}");
            return 0;
        }
        length = (size_t)(end - (cursor + 2));
        if (length == 0 || length >= sizeof(id)) {
            fail(p, "MXML value binding must contain a short TextField id");
            return 0;
        }
        memcpy(id, cursor + 2, length); id[length] = '\0';
        if (!c_identifier(id)) {
            fail(p, "MXML value binding '%s' is not a non-keyword widget id", id);
            return 0;
        }
        index = find_widget_index(layout, id);
        if (index < 0 || (layout->widgets[index].kind != W_TEXT_FIELD &&
            layout->widgets[index].kind != W_CHECKBOX &&
            layout->widgets[index].kind != W_RADIO_BUTTON)) {
            fail(p, "MXML value binding '%s' must reference a TextField, CheckBox, or RadioButton", id);
            return 0;
        }
        cursor = end + 1;
    }
    return 1;
}

static int consume_empty_body(Parser *p, const char *element)
{
    for (;;) {
        skip_misc(p);
        if (p->error[0]) { return 0; }
        if (at_end(p)) { fail(p, "missing </%s>", element); return 0; }
        if (starts_with(p, "</")) {
            char close_name[NAME_CAP];
            take(p); take(p);
            if (!read_name(p, close_name, sizeof(close_name))) { return 0; }
            skip_space(p);
            if (take(p) != '>') { fail(p, "expected '>' after closing tag"); return 0; }
            if (strcmp(close_name, element)) {
                fail(p, "expected </%s>, found </%s>", element, close_name);
                return 0;
            }
            return 1;
        }
        if (!xml_space(peek(p))) {
            fail(p, "<%s> must be empty", element);
            return 0;
        }
        take(p);
    }
}

static int append_action(Parser *p, Layout *layout, XmlFunction *function,
    const Action *action)
{
    if (layout->action_count >= MAX_ACTIONS) {
        fail(p, "layout exceeds %d XML actions", MAX_ACTIONS);
        return 0;
    }
    layout->actions[layout->action_count++] = *action;
    function->action_count++;
    return 1;
}

static int parse_call(Parser *p, Layout *layout, XmlFunction *function,
    const Tag *tag)
{
    static const char *const allowed[] = { "func-name" };
    const char *name;
    Action action;
    if (!attr_allowed(p, tag, allowed, sizeof(allowed) / sizeof(allowed[0]))) { return 0; }
    name = required_attr(p, tag, "func-name");
    if (name == NULL) { return 0; }
    if (!c_identifier(name)) {
        fail(p, "<call> func-name must be a non-keyword function name");
        return 0;
    }
    if (strlen(name) >= sizeof(action.name)) {
        fail(p, "<call> function name is too long");
        return 0;
    }
    if (!tag->self_closing && !consume_empty_body(p, "call")) { return 0; }
    memset(&action, 0, sizeof(action));
    action.kind = ACTION_CALL;
    strcpy(action.name, name);
    action.reference_index = -1;
    return append_action(p, layout, function, &action);
}

static int parse_set_text(Parser *p, Layout *layout, XmlFunction *function,
    const Tag *tag)
{
    static const char *const allowed[] = { "id", "value" };
    const char *id, *value;
    Action action;
    if (!tag->self_closing) { fail(p, "<set-text> must be self-closing"); return 0; }
    if (!attr_allowed(p, tag, allowed, sizeof(allowed) / sizeof(allowed[0]))) { return 0; }
    id = required_attr(p, tag, "id");
    value = required_attr(p, tag, "value");
    if (id == NULL || value == NULL) { return 0; }
    if (!c_identifier(id) || strlen(id) >= sizeof(action.target_id)) {
        fail(p, "<set-text> id must be a short, non-keyword widget identifier");
        return 0;
    }
    if (strlen(value) >= sizeof(action.text)) {
        fail(p, "<set-text> value exceeds %u bytes", (unsigned int)sizeof(action.text) - 1);
        return 0;
    }
    memset(&action, 0, sizeof(action));
    action.kind = ACTION_SET_TEXT;
    strcpy(action.target_id, id);
    strcpy(action.text, value);
    action.reference_index = -1;
    return append_action(p, layout, function, &action);
}

static int parse_add_item(Parser *p, Layout *layout, XmlFunction *function,
    const Tag *tag)
{
    static const char *const allowed[] = { "id", "text", "value" };
    const char *id, *text;
    Action action;
    if (!tag->self_closing) { fail(p, "<add-item> must be self-closing"); return 0; }
    if (!attr_allowed(p, tag, allowed, sizeof(allowed) / sizeof(allowed[0]))) { return 0; }
    id = required_attr(p, tag, "id");
    text = required_attr(p, tag, "text");
    if (id == NULL || text == NULL) { return 0; }
    if (!c_identifier(id) || strlen(id) >= sizeof(action.target_id)) {
        fail(p, "<add-item> id must be a short, non-keyword widget identifier");
        return 0;
    }
    if (text[0] == '\0' || strlen(text) >= TEXT_CAP || !text_is_single_line(text) ||
        (!has_value_binding(text) && strlen(text) >= 64)) {
        fail(p, "<add-item> text must be a nonempty single-line string; literal text is limited to 63 bytes");
        return 0;
    }
    memset(&action, 0, sizeof(action));
    action.kind = ACTION_ADD_ITEM;
    strcpy(action.target_id, id);
    strcpy(action.text, text);
    action.reference_index = -1;
    if (!parse_integer(p, tag, "value", 0, 1, INT_MIN, INT_MAX, &action.value)) { return 0; }
    return append_action(p, layout, function, &action);
}

static int parse_select_item(Parser *p, Layout *layout, XmlFunction *function,
    const Tag *tag)
{
    static const char *const allowed[] = { "id", "index" };
    const char *id;
    Action action;
    if (!tag->self_closing) { fail(p, "<select-item> must be self-closing"); return 0; }
    if (!attr_allowed(p, tag, allowed, sizeof(allowed) / sizeof(allowed[0]))) { return 0; }
    id = required_attr(p, tag, "id");
    if (id == NULL) { return 0; }
    if (!c_identifier(id) || strlen(id) >= sizeof(action.target_id)) {
        fail(p, "<select-item> id must be a short, non-keyword widget identifier");
        return 0;
    }
    memset(&action, 0, sizeof(action));
    action.kind = ACTION_SELECT_ITEM;
    strcpy(action.target_id, id);
    action.reference_index = -1;
    if (!parse_integer(p, tag, "index", 0, 1, 0, 63, &action.value)) { return 0; }
    return append_action(p, layout, function, &action);
}

static int parse_function(Parser *p, Layout *layout, const Tag *tag)
{
    static const char *const allowed[] = { "func-name", "parameters" };
    const char *name, *parameters;
    XmlFunction *function;
    if (tag->self_closing) { fail(p, "<function> needs a closing tag"); return 0; }
    if (!attr_allowed(p, tag, allowed, sizeof(allowed) / sizeof(allowed[0]))) { return 0; }
    name = required_attr(p, tag, "func-name");
    parameters = required_attr(p, tag, "parameters");
    if (name == NULL || parameters == NULL) { return 0; }
    if (!c_identifier(name)) {
        fail(p, "function func-name must be a non-keyword C identifier");
        return 0;
    }
    if (strlen(name) >= sizeof(layout->functions[0].name)) {
        fail(p, "function name is too long");
        return 0;
    }
    if (parameters[0] != '\0') {
        fail(p, "XML action functions currently take no parameters; use parameters=\"\"");
        return 0;
    }
    if (find_function_index(layout, name) >= 0) {
        fail(p, "duplicate function '%s'", name);
        return 0;
    }
    if (layout->function_count >= MAX_FUNCTIONS) {
        fail(p, "layout exceeds %d XML functions", MAX_FUNCTIONS);
        return 0;
    }
    function = &layout->functions[layout->function_count++];
    memset(function, 0, sizeof(*function));
    strcpy(function->name, name);
    function->action_start = layout->action_count;
    for (;;) {
        Tag child;
        skip_misc(p);
        if (p->error[0]) { return 0; }
        if (at_end(p)) { fail(p, "missing </function>"); return 0; }
        if (starts_with(p, "</")) {
            char close_name[NAME_CAP];
            take(p); take(p);
            if (!read_name(p, close_name, sizeof(close_name))) { return 0; }
            skip_space(p);
            if (take(p) != '>') { fail(p, "expected '>' after closing tag"); return 0; }
            if (strcmp(close_name, "function")) {
                fail(p, "expected </function>, found </%s>", close_name);
                return 0;
            }
            return 1;
        }
        if (peek(p) != '<') {
            if (!xml_space(peek(p))) { fail(p, "function bodies contain XML actions, not text"); return 0; }
            take(p);
            continue;
        }
        if (!parse_tag(p, &child)) { return 0; }
        if (!strcmp(child.name, "call")) {
            if (!parse_call(p, layout, function, &child)) { return 0; }
        } else if (!strcmp(child.name, "set-text")) {
            if (!parse_set_text(p, layout, function, &child)) { return 0; }
        } else if (!strcmp(child.name, "add-item")) {
            if (!parse_add_item(p, layout, function, &child)) { return 0; }
        } else if (!strcmp(child.name, "select-item")) {
            if (!parse_select_item(p, layout, function, &child)) { return 0; }
        } else {
            fail(p, "unsupported XML action <%s>", child.name);
            return 0;
        }
    }
}

static int validate_function_calls(Parser *p, const Layout *layout, int index,
    unsigned char state[MAX_FUNCTIONS])
{
    const XmlFunction *function = &layout->functions[index];
    int i;
    if (state[index] == 2) { return 1; }
    if (state[index] == 1) {
        fail(p, "XML action function calls must not form a recursion cycle");
        return 0;
    }
    state[index] = 1;
    for (i = 0; i < function->action_count; i++) {
        const Action *action = &layout->actions[function->action_start + i];
        if (action->kind == ACTION_CALL &&
            !validate_function_calls(p, layout, action->reference_index, state)) {
            return 0;
        }
    }
    state[index] = 2;
    return 1;
}

static int validate_actions(Parser *p, Layout *layout)
{
    int i, j; unsigned char state[MAX_FUNCTIONS] = { 0 };
    for (i = 0; i < layout->count; i++) {
        Widget *widget = &layout->widgets[i];
        if (widget->onclick[0] && find_function_index(layout, widget->onclick) < 0) {
            fail(p, "widget '%s' onclick references unknown function '%s'", widget->id, widget->onclick);
            return 0;
        }
        if (widget->onchange[0] && find_function_index(layout, widget->onchange) < 0) {
            fail(p, "widget '%s' onchange references unknown function '%s'", widget->id, widget->onchange);
            return 0;
        }
        if (widget->kind == W_RADIO_BUTTON && widget->checked) {
            for (j = 0; j < i; j++) {
                const Widget *other = &layout->widgets[j];
                if (other->kind == W_RADIO_BUTTON && other->checked &&
                    other->group_id == widget->group_id) {
                    fail(p, "radio group '%s' has more than one initially checked option", widget->group);
                    return 0;
                }
            }
        }
    }
    for (i = 0; i < layout->action_count; i++) {
        Action *action = &layout->actions[i];
        if ((action->kind == ACTION_SET_TEXT || action->kind == ACTION_ADD_ITEM) &&
            !validate_value_bindings(p, layout, action->text)) { return 0; }
        if (action->kind == ACTION_CALL) {
            action->reference_index = find_function_index(layout, action->name);
            if (action->reference_index < 0) {
                fail(p, "<call> references unknown function '%s'", action->name);
                return 0;
            }
        } else {
            Widget *widget;
            action->reference_index = find_widget_index(layout, action->target_id);
            if (action->reference_index < 0) {
                fail(p, "XML action references unknown widget '%s'", action->target_id);
                return 0;
            }
            widget = &layout->widgets[action->reference_index];
            if (action->kind == ACTION_SET_TEXT) {
                if (widget->kind != W_LABEL && !button_widget_kind(widget->kind) &&
                    widget->kind != W_TEXT_FIELD) {
                    fail(p, "<set-text> target '%s' is not a text-capable widget", action->target_id);
                    return 0;
                }
                if (strlen(action->text) >= TEXT_CAP ||
                    (widget->kind == W_TEXT_FIELD && !has_value_binding(action->text) &&
                     strlen(action->text) >= (size_t)widget->max)) {
                    fail(p, "<set-text> value is too long for widget '%s'", action->target_id);
                    return 0;
                }
            } else if (action->kind == ACTION_ADD_ITEM || action->kind == ACTION_SELECT_ITEM) {
                if (widget->kind != W_LIST_BOX && widget->kind != W_COMBO_BOX) {
                    fail(p, "XML item action target '%s' is not a ListBox or ComboBox", action->target_id);
                    return 0;
                }
            }
        }
    }
    if (layout->onload[0] && find_function_index(layout, layout->onload) < 0) {
        fail(p, "Window onload references unknown function '%s'", layout->onload);
        return 0;
    }
    for (i = 0; i < layout->function_count; i++) {
        if (!validate_function_calls(p, layout, i, state)) { return 0; }
    }
    return 1;
}

static int parse_layout(Parser *p, Layout *layout)
{
    Tag tag; const char *const window_attrs[] = { "title", "width", "height", "bg", "onload" };
    const char *title, *onload; int closed = 0;
    memset(layout, 0, sizeof(*layout)); layout->bg = 0xc0c0c0u;
    if (p->length >= 3 && (unsigned char)p->data[0] == 0xef &&
        (unsigned char)p->data[1] == 0xbb && (unsigned char)p->data[2] == 0xbf) { p->pos = 3; p->column = 4; }
    skip_misc(p);
    if (p->error[0]) { return 0; }
    if (peek(p) != '<' || (p->pos + 1 < p->length && p->data[p->pos + 1] == '/')) {
        fail(p, "document must have one <Window> root element"); return 0;
    }
    if (!parse_tag(p, &tag)) { return 0; }
    if (strcmp(tag.name, "Window")) { fail(p, "root element must be <Window>"); return 0; }
    if (tag.self_closing) { fail(p, "<Window> must contain a layout"); return 0; }
    if (!attr_allowed(p, &tag, window_attrs, sizeof(window_attrs)/sizeof(window_attrs[0]))) { return 0; }
    if (!parse_style(p, &tag, &layout->style)) { return 0; }
    title = required_attr(p, &tag, "title");
    if (title == NULL || strlen(title) == 0 || strlen(title) > 31 || !text_is_single_line(title)) {
        if (!p->error[0]) { fail(p, "Window title must contain 1..31 single-line bytes (Merlin SDK limit)"); }
        return 0;
    }
    strcpy(layout->title, title);
    onload = attribute(&tag, "onload");
    if (onload != NULL) {
        if (!c_identifier(onload) || strlen(onload) >= sizeof(layout->onload)) {
            fail(p, "Window onload must name a short, non-keyword function");
            return 0;
        }
        strcpy(layout->onload, onload);
    }
    if (!parse_integer(p, &tag, "width", 0, 1, 64, 1024, &layout->width) ||
        !parse_integer(p, &tag, "height", 0, 1, 48, 768, &layout->height) ||
        !parse_color(p, &tag, "bg", 0, 0xc0c0c0u, &layout->bg)) { return 0; }
    if (layout->style.has_bgcolor) layout->bg = layout->style.bgcolor;
    else if (layout->style.has_cellbg_color) layout->bg = layout->style.cellbg_color;
    layout->root_first_child = -1;
    layout->root_last_child = -1;
    if (!parse_layout_children(p, layout, -1, "Window", 0)) { return 0; }
    if (layout->style.has_padding) {
        int child;
        for (child = layout->root_first_child; child >= 0;
            child = layout->nodes[child].next_sibling) {
            LayoutNode *item = &layout->nodes[child];
            item->x += layout->style.padding;
            item->y += layout->style.padding;
            if (item->x + item->width + layout->style.padding > layout->width ||
                item->y + item->height + layout->style.padding > layout->height) {
                fail(p, "Window padding moves a top-level item outside the client area");
                return 0;
            }
        }
    }
    closed = 1;
    if (p->error[0]) { return 0; }
    skip_misc(p);
    if (p->error[0]) { return 0; }
    if (!at_end(p)) { fail(p, "content after </Window>"); return 0; }
    if (!closed || !resolve_layout(p, layout)) { return 0; }
    return validate_actions(p, layout);
}

static void inherit_text_style(UiStyle *to, const UiStyle *from)
{
    if (!to->has_text_color && from->has_text_color) {
        to->text_color = from->text_color;
        to->has_text_color = 1;
    }
    if (!to->has_text_highlight_color && from->has_text_highlight_color) {
        to->text_highlight_color = from->text_highlight_color;
        to->has_text_highlight_color = 1;
    }
    if (!to->has_cell_text_highlight_color && from->has_cell_text_highlight_color) {
        to->cell_text_highlight_color = from->cell_text_highlight_color;
        to->has_cell_text_highlight_color = 1;
    }
    if (!to->has_cellbg_color && from->has_cellbg_color) {
        to->cellbg_color = from->cellbg_color;
        to->has_cellbg_color = 1;
    }
    if (!to->has_selection_bgcolor && from->has_selection_bgcolor) {
        to->selection_bgcolor = from->selection_bgcolor;
        to->has_selection_bgcolor = 1;
    }
    if (!to->has_text_align && from->has_text_align) {
        to->text_align = from->text_align; to->has_text_align = 1;
    }
    if (!to->has_vertical_align && from->has_vertical_align) {
        to->vertical_align = from->vertical_align; to->has_vertical_align = 1;
    }
    if (!to->has_font_weight && from->has_font_weight) {
        to->font_weight = from->font_weight; to->has_font_weight = 1;
    }
    if (to->font_family[0] == '\0' && from->font_family[0] != '\0')
        strcpy(to->font_family, from->font_family);
}

static void inherit_layout_text(Layout *layout, int node_index,
    const UiStyle *parent_style)
{
    LayoutNode *node = &layout->nodes[node_index];
    UiStyle effective = node->style;
    int child;
    inherit_text_style(&effective, parent_style);
    if (node->kind == NODE_TABLE_CELL && !node->style.has_bgcolor) {
        const LayoutNode *row = &layout->nodes[node->parent];
        const LayoutNode *table = &layout->nodes[row->parent];
        if (node->style.has_cellbg_color) {
            node->style.bgcolor = node->style.cellbg_color;
            node->style.has_bgcolor = 1;
        } else if (row->style.has_bgcolor) {
            node->style.bgcolor = row->style.bgcolor;
            node->style.has_bgcolor = 1;
        } else if (parent_style->has_cellbg_color) {
            node->style.bgcolor = parent_style->cellbg_color;
            node->style.has_bgcolor = 1;
        } else if (node->header) {
            node->style.bgcolor = table->header_color;
            node->style.has_bgcolor = 1;
        } else {
            node->style.bgcolor = table->color;
            node->style.has_bgcolor = 1;
        }
        if (node->style.bgimage[0] == '\0' && row->style.bgimage[0] != '\0') {
            strcpy(node->style.bgimage, row->style.bgimage);
            node->style.image_index = -1;
        }
        effective.bgcolor = node->style.bgcolor;
        effective.has_bgcolor = 1;
    }
    if (node->kind == NODE_WIDGET) {
        Widget *widget = &layout->widgets[node->widget_index];
        UiStyle widget_style = widget->style;
        inherit_text_style(&widget_style, &effective);
        widget->style = widget_style;
        return;
    }
    for (child = node->first_child; child >= 0;
        child = layout->nodes[child].next_sibling) {
        inherit_layout_text(layout, child, &effective);
    }
}

static void apply_table_styles(Layout *layout)
{
    int node;
    for (node = layout->root_first_child; node >= 0;
        node = layout->nodes[node].next_sibling)
        inherit_layout_text(layout, node, &layout->style);
}

static int make_asset_path(const char *input, const char *relative,
    char *output, size_t capacity)
{
    const char *slash_a = strrchr(input, '/');
    const char *slash_b = strrchr(input, '\\');
    const char *slash = slash_a;
    size_t directory_length;
    if (relative[0] == '/' || relative[0] == '\\' ||
        (isalpha((unsigned char)relative[0]) && relative[1] == ':')) {
        if (strlen(relative) >= capacity) return 0;
        strcpy(output, relative);
        return 1;
    }
    if (slash_b != NULL && (slash == NULL || slash_b > slash)) slash = slash_b;
    directory_length = slash == NULL ? 0 : (size_t)(slash - input + 1);
    if (directory_length + strlen(relative) >= capacity) return 0;
    if (directory_length != 0) memcpy(output, input, directory_length);
    strcpy(output + directory_length, relative);
    return 1;
}

static int load_style_asset(Layout *layout, UiStyle *style, const char *input,
    int width, int height)
{
    char path[PATH_CAP];
    unsigned char *decoded = NULL;
    unsigned source_width = 0, source_height = 0;
    unsigned error;
    size_t pixels, i;
    int asset_index;
    if (style->bgimage[0] == '\0') return 1;
    if (width <= 0 || height <= 0 || (unsigned long long)width * height > MAX_IMAGE_PIXELS) {
        fprintf(stderr, "xml2code: bgimage target must be 1..%u pixels\n",
            (unsigned int)MAX_IMAGE_PIXELS);
        return 0;
    }
    if (!make_asset_path(input, style->bgimage, path, sizeof(path))) {
        fprintf(stderr, "xml2code: bgimage path is too long\n"); return 0;
    }
    for (asset_index = 0; asset_index < layout->image_count; asset_index++) {
        ImageAsset *asset = &layout->images[asset_index];
        if (asset->width == (unsigned int)width && asset->height == (unsigned int)height &&
            !strcmp(asset->path, path)) {
            style->image_index = asset_index; return 1;
        }
    }
    if (layout->image_count >= MAX_IMAGES) {
        fprintf(stderr, "xml2code: layout exceeds %d embedded PNG assets\n", MAX_IMAGES);
        return 0;
    }
    error = lodepng_decode32_file(&decoded, &source_width, &source_height, path);
    if (error != 0 || decoded == NULL || source_width == 0 || source_height == 0 ||
        (unsigned long long)source_width * source_height > 16777216ull) {
        fprintf(stderr, "xml2code: cannot decode bgimage '%s' (PNG error %u)\n",
            path, error);
        free(decoded); return 0;
    }
    pixels = (size_t)width * (size_t)height;
    if (layout->total_image_pixels + pixels > MAX_TOTAL_IMAGE_PIXELS) {
        fprintf(stderr, "xml2code: embedded PNGs exceed %u total pixels\n",
            (unsigned int)MAX_TOTAL_IMAGE_PIXELS);
        free(decoded); return 0;
    }
    layout->images[layout->image_count].pixels =
        (unsigned int *)malloc(pixels * sizeof(unsigned int));
    if (layout->images[layout->image_count].pixels == NULL) {
        fprintf(stderr, "xml2code: out of memory embedding bgimage '%s'\n", path);
        free(decoded); return 0;
    }
    for (i = 0; i < pixels; i++) {
        unsigned x = (unsigned)(i % (size_t)width);
        unsigned y = (unsigned)(i / (size_t)width);
        unsigned sx = (unsigned)(((unsigned long long)x * source_width) / (unsigned)width);
        unsigned sy = (unsigned)(((unsigned long long)y * source_height) / (unsigned)height);
        size_t source = ((size_t)sy * source_width + sx) * 4;
        unsigned alpha = decoded[source + 3];
        unsigned base = style->has_bgcolor ? style->bgcolor : layout->bg;
        unsigned br = (base >> 16) & 255, bg = (base >> 8) & 255, bb = base & 255;
        unsigned r = (decoded[source] * alpha + br * (255 - alpha) + 127) / 255;
        unsigned g = (decoded[source + 1] * alpha + bg * (255 - alpha) + 127) / 255;
        unsigned b = (decoded[source + 2] * alpha + bb * (255 - alpha) + 127) / 255;
        layout->images[layout->image_count].pixels[i] = (r << 16) | (g << 8) | b;
    }
    free(decoded);
    if (strlen(path) >= sizeof(layout->images[0].path)) {
        fprintf(stderr, "xml2code: bgimage path is too long\n");
        free(layout->images[layout->image_count].pixels);
        layout->images[layout->image_count].pixels = NULL;
        return 0;
    }
    strcpy(layout->images[layout->image_count].path, path);
    layout->images[layout->image_count].width = (unsigned int)width;
    layout->images[layout->image_count].height = (unsigned int)height;
    style->image_index = layout->image_count++;
    layout->total_image_pixels += pixels;
    return 1;
}

static int load_layout_images(Layout *layout, const char *input)
{
    int i;
    if (!load_style_asset(layout, &layout->style, input,
        layout->width, layout->height)) return 0;
    for (i = 0; i < layout->node_count; i++) {
        LayoutNode *node = &layout->nodes[i];
        if (!load_style_asset(layout, &node->style, input,
            node->width, node->height)) return 0;
    }
    for (i = 0; i < layout->count; i++) {
        Widget *widget = &layout->widgets[i];
        if (!load_style_asset(layout, &widget->style, input,
            widget->width, widget->height)) return 0;
    }
    return 1;
}

static void free_layout_images(Layout *layout)
{
    int i;
    for (i = 0; i < layout->image_count; i++) free(layout->images[i].pixels);
}

static void c_string(FILE *out, const char *s)
{
    const unsigned char *p = (const unsigned char *)s;
    fputc('"', out);
    while (*p) {
        unsigned char c = *p++;
        if (c == '"') fputs("\\\"", out);
        else if (c == '\\') fputs("\\\\", out);
        else if (c == '\n') fputs("\\n", out);
        else if (c == '\r') fputs("\\r", out);
        else if (c == '\t') fputs("\\t", out);
        else if (c < 0x20 || c == 0x7f) fprintf(out, "\\%03o", (unsigned int)c);
        else fputc(c, out);
    }
    fputc('"', out);
}

static void upper_identifier(char *dest, size_t capacity, const char *src)
{
    size_t i = 0;
    while (src[i] && i + 1 < capacity) {
        unsigned char c = (unsigned char)src[i];
        dest[i] = (char)(isalnum(c) || c == '_' ? toupper(c) : '_'); i++;
    }
    dest[i] = '\0';
}

static const char *base_name(const char *path)
{
    const char *a = strrchr(path, '/');
    const char *b = strrchr(path, '\\');
    if (b != NULL && (a == NULL || b > a)) { a = b; }
    return a ? a + 1 : path;
}

static int make_prefix(const char *stem, char *out, size_t cap)
{
    const char *base = base_name(stem);
    size_t i, n = strlen(base), prefix = 0;
    if (n == 0) { base = "generated"; n = strlen(base); }
    if (cap == 0) { return 0; }
    if (isdigit((unsigned char)base[0]) || base[0] == '_') { prefix = 2; }
    if (n + prefix >= cap) { return 0; }
    if (prefix != 0) { out[0] = 'u'; out[1] = '_'; }
    for (i = 0; i < n; i++) {
        unsigned char c = (unsigned char)base[i];
        out[prefix + i] = (char)(((c >= 'A' && c <= 'Z') ||
            (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_') ? c : '_');
    }
    out[prefix + n] = '\0';
    return 1;
}

static void emit_image_assets(FILE *out, const Layout *layout)
{
    int image;
    for (image = 0; image < layout->image_count; image++) {
        const ImageAsset *asset = &layout->images[image];
        size_t count = (size_t)asset->width * asset->height;
        size_t pixel;
        fprintf(out, "static const unsigned int xml2code_bgimage_%d[%lu] = {\n",
            image, (unsigned long)count);
        for (pixel = 0; pixel < count; pixel++) {
            if (pixel % 8 == 0) fputs("    ", out);
            fprintf(out, "0x%06Xu,%s", asset->pixels[pixel],
                pixel % 8 == 7 || pixel + 1 == count ? "\n" : " ");
        }
        fputs("};\n\n", out);
    }
}

static int is_control(const Widget *w);

static int style_for_control(const UiStyle *style)
{
    return style->has_bgcolor || style->has_text_color ||
        style->has_text_highlight_color || style->has_cellbg_color ||
        style->has_cell_text_highlight_color || style->has_selection_bgcolor ||
        style->has_border_color || style->has_text_align ||
        style->has_vertical_align || style->font_weight == STYLE_WEIGHT_BOLD ||
        style->has_padding || style->has_border_width || style->image_index >= 0;
}

static void emit_control_style(FILE *out, const Widget *widget)
{
    const UiStyle *style = &widget->style;
    unsigned int flags = 0;
    if (!style_for_control(style) || !is_control(widget)) return;
    if (style->has_bgcolor) flags |= 1u;
    if (style->has_text_color) flags |= 2u;
    if (style->has_text_highlight_color) flags |= 4u;
    if (style->has_cellbg_color) flags |= 8u;
    if (style->has_cell_text_highlight_color) flags |= 16u;
    if (style->has_border_color) flags |= 32u;
    if (style->has_selection_bgcolor) flags |= 64u;
    if (style->has_text_align) flags |= 128u;
    if (style->has_vertical_align) flags |= 256u;
    if (style->font_weight == STYLE_WEIGHT_BOLD) flags |= 512u;
    if (style->has_padding) flags |= 1024u;
    if (style->has_border_width) flags |= 2048u;
    if (style->image_index >= 0) flags |= 4096u;
    fprintf(out, "    { MerlinUIStyle xml_style_%s; memset(&xml_style_%s, 0, sizeof(xml_style_%s));\n",
        widget->id, widget->id, widget->id);
    fprintf(out, "      xml_style_%s.flags = %uu;\n", widget->id, flags);
    if (style->has_bgcolor) fprintf(out, "      xml_style_%s.bgcolor = 0x%06Xu;\n", widget->id, style->bgcolor);
    if (style->has_text_color) fprintf(out, "      xml_style_%s.text_color = 0x%06Xu;\n", widget->id, style->text_color);
    if (style->has_text_highlight_color) fprintf(out, "      xml_style_%s.text_highlight_color = 0x%06Xu;\n", widget->id, style->text_highlight_color);
    if (style->has_cellbg_color) fprintf(out, "      xml_style_%s.cellbg_color = 0x%06Xu;\n", widget->id, style->cellbg_color);
    if (style->has_cell_text_highlight_color) fprintf(out, "      xml_style_%s.cell_text_highlight_color = 0x%06Xu;\n", widget->id, style->cell_text_highlight_color);
    if (style->has_border_color) fprintf(out, "      xml_style_%s.border_color = 0x%06Xu;\n", widget->id, style->border_color);
    if (style->has_selection_bgcolor) fprintf(out, "      xml_style_%s.selection_bgcolor = 0x%06Xu;\n", widget->id, style->selection_bgcolor);
    if (style->has_text_align) fprintf(out, "      xml_style_%s.text_align = %d;\n", widget->id, style->text_align);
    if (style->has_vertical_align) fprintf(out, "      xml_style_%s.vertical_align = %d;\n", widget->id, style->vertical_align);
    if (style->font_weight == STYLE_WEIGHT_BOLD) fprintf(out, "      xml_style_%s.font_weight = MERLIN_FONT_WEIGHT_BOLD;\n", widget->id);
    if (style->has_padding) fprintf(out, "      xml_style_%s.padding = %d;\n", widget->id, style->padding);
    if (style->has_border_width) fprintf(out, "      xml_style_%s.border_width = %d;\n", widget->id, style->border_width);
    if (style->image_index >= 0) {
        fprintf(out, "      xml_style_%s.bgimage = xml2code_bgimage_%d; xml_style_%s.image_width = %d; xml_style_%s.image_height = %d;\n",
            widget->id, style->image_index, widget->id, widget->width,
            widget->id, widget->height);
    }
    if (button_widget_kind(widget->kind))
        fprintf(out, "      if (merlin_gui_button_set_style(&ui->button_%s, &xml_style_%s) < 0) goto fail; }\n",
            widget->id, widget->id);
    else if (widget->kind == W_TEXT_FIELD)
        fprintf(out, "      if (TextFieldSetStyle(ui->textfield_%s, &xml_style_%s) < 0) goto fail; }\n",
            widget->id, widget->id);
    else if (widget->kind == W_LIST_BOX)
        fprintf(out, "      if (ListBoxSetStyle(ui->listbox_%s, &xml_style_%s) < 0) goto fail; }\n",
            widget->id, widget->id);
    else if (widget->kind == W_COMBO_BOX)
        fprintf(out, "      if (ComboBoxSetStyle(ui->combobox_%s, &xml_style_%s) < 0) goto fail; }\n",
            widget->id, widget->id);
}

static void emit_border(FILE *out, int x, int y, int width, int height,
    const UiStyle *style)
{
    int thickness;
    if (!style->has_border_color || width <= 0 || height <= 0) return;
    thickness = style->has_border_width ? style->border_width : 1;
    if (thickness <= 0) return;
    fprintf(out, "    { int xml2code_edge; for (xml2code_edge = 0; xml2code_edge < %d && xml2code_edge * 2 < %d && xml2code_edge * 2 < %d; xml2code_edge++) {\n"
        "        if (merlin_gui_draw_line(%d + xml2code_edge, %d + xml2code_edge, %d - 1 - xml2code_edge, %d + xml2code_edge, 0x%06Xu) < 0 ||\n"
        "            merlin_gui_draw_line(%d + xml2code_edge, %d + xml2code_edge, %d + xml2code_edge, %d - 1 - xml2code_edge, 0x%06Xu) < 0 ||\n"
        "            merlin_gui_draw_line(%d + xml2code_edge, %d - 1 - xml2code_edge, %d - 1 - xml2code_edge, %d - 1 - xml2code_edge, 0x%06Xu) < 0 ||\n"
        "            merlin_gui_draw_line(%d - 1 - xml2code_edge, %d + xml2code_edge, %d - 1 - xml2code_edge, %d - 1 - xml2code_edge, 0x%06Xu) < 0) return -1;\n"
        "    } }\n",
        thickness, width, height,
        x, y, x + width, y, style->border_color,
        x, y, x, y + height, style->border_color,
        x, y + height, x + width, y + height, style->border_color,
        x + width, y, x + width, y + height, style->border_color);
}

static int is_text_or_button(const Widget *w)
{
    return w->kind == W_LABEL || button_widget_kind(w->kind);
}

static int is_control(const Widget *w)
{
    return button_widget_kind(w->kind) || w->kind == W_TEXT_FIELD ||
        w->kind == W_LIST_BOX || w->kind == W_COMBO_BOX;
}

static void emit_struct(FILE *out, const Layout *layout, const char *prefix)
{
    int i;
    fprintf(out, "typedef struct %sUI {\n    MerlinUIContext *context;\n    int initialized;\n    int defer_draw;\n", prefix);
    for (i = 0; i < layout->count; i++) {
        const Widget *w = &layout->widgets[i];
        if (button_widget_kind(w->kind)) fprintf(out, "    NewButton button_%s;\n    char text_%s[%d];\n", w->id, w->id, TEXT_CAP);
        else if (w->kind == W_LABEL) fprintf(out, "    char text_%s[%d];\n", w->id, TEXT_CAP);
        else if (w->kind == W_TEXT_FIELD) fprintf(out, "    MerlinTextField *textfield_%s;\n", w->id);
        else if (w->kind == W_LIST_BOX) fprintf(out, "    MerlinListBox *listbox_%s;\n", w->id);
        else if (w->kind == W_COMBO_BOX) fprintf(out, "    MerlinComboBox *combobox_%s;\n", w->id);
    }
    fprintf(out, "} %sUI;\n\n", prefix);
}

static void emit_callback_decls(FILE *out, const Layout *layout)
{
    int i;
    for (i = 0; i < layout->count; i++) {
        const Widget *w = &layout->widgets[i];
        if (is_control(w)) {
            fprintf(out, "void on_%s_click(void);\n", w->id);
            fprintf(out, "void on_%s_change(void);\n", w->id);
        }
    }
}

static void emit_header(FILE *out, const Layout *layout, const char *prefix,
    const char *guard, enum OutputMode mode)
{
    int i;
    fprintf(out, "/* Generated by xml2code. Edit the XML, not this file. */\n#ifndef %s\n#define %s\n\n#include \"merlin.h\"\n\n", guard, guard);
    if (mode == MODE_SPLIT) {
        emit_struct(out, layout, prefix);
        fprintf(out, "int %s_ui_init(%sUI *ui);\n", prefix, prefix);
        fprintf(out, "int %s_ui_draw(%sUI *ui);\n", prefix, prefix);
        fprintf(out, "int %s_ui_handle_event(%sUI *ui, const merlin_window_event *event);\n", prefix, prefix);
        fprintf(out, "void %s_ui_destroy(%sUI *ui);\n", prefix, prefix);
        for (i = 0; i < layout->count; i++) {
            const Widget *w = &layout->widgets[i];
            if (is_text_or_button(w) || w->kind == W_TEXT_FIELD)
                fprintf(out, "int %s_ui_set_%s(%sUI *ui, const char *text);\n", prefix, w->id, prefix);
            if (w->kind == W_TEXT_FIELD)
                fprintf(out, "const char *%s_ui_get_%s(const %sUI *ui);\n", prefix, w->id, prefix);
            if (w->kind == W_CHECKBOX || w->kind == W_RADIO_BUTTON) {
                fprintf(out, "int %s_ui_get_%s_checked(const %sUI *ui);\n", prefix, w->id, prefix);
                fprintf(out, "int %s_ui_set_%s_checked(%sUI *ui, int checked);\n", prefix, w->id, prefix);
            }
            if (w->kind == W_LIST_BOX || w->kind == W_COMBO_BOX) {
                fprintf(out, "int %s_ui_add_%s(%sUI *ui, const char *label, int value);\n", prefix, w->id, prefix);
                fprintf(out, "int %s_ui_select_%s(%sUI *ui, int index);\n", prefix, w->id, prefix);
            }
        }
        emit_callback_decls(out, layout);
    } else {
        fprintf(out, "int %s_ui_run(void);\n", prefix);
        for (i = 0; i < layout->count; i++) {
            const Widget *w = &layout->widgets[i];
            if (is_text_or_button(w) || w->kind == W_TEXT_FIELD)
                fprintf(out, "int %s_ui_set_%s(const char *text);\n", prefix, w->id);
            if (w->kind == W_TEXT_FIELD)
                fprintf(out, "const char *%s_ui_get_%s(void);\n", prefix, w->id);
            if (w->kind == W_CHECKBOX || w->kind == W_RADIO_BUTTON) {
                fprintf(out, "int %s_ui_get_%s_checked(void);\n", prefix, w->id);
                fprintf(out, "int %s_ui_set_%s_checked(int checked);\n", prefix, w->id);
            }
            if (w->kind == W_LIST_BOX || w->kind == W_COMBO_BOX) {
                fprintf(out, "int %s_ui_add_%s(const char *label, int value);\n", prefix, w->id);
                fprintf(out, "int %s_ui_select_%s(int index);\n", prefix, w->id);
            }
        }
        emit_callback_decls(out, layout);
    }
    fputs("\n#endif\n", out);
}

static void emit_weak_callbacks(FILE *out, const Layout *layout)
{
    int i;
    for (i = 0; i < layout->count; i++) {
        const Widget *w = &layout->widgets[i];
        if (is_control(w)) {
            fprintf(out, "__attribute__((weak)) void on_%s_click(void) { }\n", w->id);
            fprintf(out, "__attribute__((weak)) void on_%s_change(void) { }\n", w->id);
        }
    }
    fputc('\n', out);
}

static void emit_value_binding_helpers(FILE *out, const Layout *layout,
    const char *prefix)
{
    int i;
    if (!layout_has_value_bindings(layout)) { return; }
    fprintf(out, "static const char *%s_ui_bound_value(const %sUI *ui, const char *id)\n{\n    if (ui == 0 || !ui->initialized || id == 0) return 0;\n", prefix, prefix);
    for (i = 0; i < layout->count; i++) {
        const Widget *w = &layout->widgets[i];
        if (w->kind == W_TEXT_FIELD) {
            fputs("    if (strcmp(id, ", out); c_string(out, w->id);
            fprintf(out, ") == 0) return TextFieldGetValue(ui->textfield_%s);\n", w->id);
        } else if (w->kind == W_CHECKBOX || w->kind == W_RADIO_BUTTON) {
            fputs("    if (strcmp(id, ", out); c_string(out, w->id);
            fprintf(out, ") == 0) return merlin_gui_button_is_checked(&ui->button_%s) ? \"true\" : \"false\";\n", w->id);
        }
    }
    fputs("    return 0;\n}\n\n", out);
    fprintf(out, "static int %s_ui_format_text(char *dst, unsigned int capacity, const char *format, const %sUI *ui)\n{\n    const char *p = format;\n    unsigned int used = 0;\n    if (dst == 0 || capacity == 0 || format == 0 || ui == 0) return -1;\n    while (*p) {\n        if (p[0] == '$' && p[1] == '{') {\n            char id[64];\n            unsigned int id_length = 0;\n            const char *value;\n            unsigned int value_length;\n            p += 2;\n            while (*p && *p != '}') {\n                if (id_length + 1 >= sizeof(id)) return -1;\n                id[id_length++] = *p++;\n            }\n            if (*p != '}' || id_length == 0) return -1;\n            id[id_length] = '\\0';\n            p++;\n            value = %s_ui_bound_value(ui, id);\n            if (value == 0) return -1;\n            value_length = strlen(value);\n            if (value_length >= capacity - used) return -1;\n            memcpy(dst + used, value, value_length);\n            used += value_length;\n        } else {\n            if (used >= capacity - 1) return -1;\n            dst[used++] = *p++;\n        }\n    }\n    dst[used] = '\\0';\n    return 0;\n}\n\n", prefix, prefix, prefix);
}

static void emit_source_preamble(FILE *out, const Layout *layout,
    const char *prefix, const char *header_name, enum OutputMode mode)
{
    int i;
    if (mode != MODE_DIRECT) fprintf(out, "/* Generated by xml2code from the layout; no runtime XML parsing. */\n#include \"%s\"\n\n", header_name);
    else fputs("/* Generated by xml2code from the layout; no runtime XML parsing. */\n#include \"merlin.h\"\n\n", out);
    emit_image_assets(out, layout);
    if (mode != MODE_SPLIT) emit_struct(out, layout, prefix);
    emit_weak_callbacks(out, layout);
    emit_value_binding_helpers(out, layout, prefix);
    fprintf(out, "static int %s_ui_copy_text(char *dst, unsigned int capacity, const char *src)\n{\n", prefix);
    fputs("    unsigned int n;\n    if (dst == 0 || src == 0 || capacity == 0) return -1;\n    n = strlen(src);\n    if (n >= capacity) return -1;\n    memcpy(dst, src, n + 1);\n    return 0;\n}\n\n", out);
    fprintf(out, "static int %s_ui_init_internal(%sUI *ui);\n", prefix, prefix);
    fprintf(out, "static int %s_ui_draw_internal(%sUI *ui);\n", prefix, prefix);
    fprintf(out, "static int %s_ui_event_internal(%sUI *ui, const merlin_window_event *event);\n", prefix, prefix);
    fprintf(out, "static void %s_ui_destroy_internal(%sUI *ui);\n\n", prefix, prefix);
    if (mode == MODE_FULL) {
        fprintf(out, "static %sUI %s_ui_state;\n\n", prefix, prefix);
    } else if (mode == MODE_DIRECT) {
        fprintf(out, "static %sUI %s_ui_state;\n\n", prefix, prefix);
    } else {
        fprintf(out, "static %sUI *%s_xml_action_ui;\n\n", prefix, prefix);
    }
    for (i = 0; i < layout->function_count; i++) {
        fprintf(out, "static int %s_xml_action_%s(void);\n", prefix,
            layout->functions[i].name);
    }
    if (layout->function_count != 0) { fputc('\n', out); }
}

static void emit_init(FILE *out, const Layout *layout, const char *prefix,
    enum OutputMode mode)
{
    int i;
    fprintf(out, "static int %s_ui_init_internal(%sUI *ui)\n{\n    if (ui == 0) return -1;\n    memset(ui, 0, sizeof(*ui));\n    ui->context = NewUIContext();\n    if (ui->context == 0) return -1;\n", prefix, prefix);
    for (i = 0; i < layout->count; i++) {
        const Widget *w = &layout->widgets[i];
        if (w->kind == W_LABEL || button_widget_kind(w->kind)) {
            fprintf(out, "    if (%s_ui_copy_text(ui->text_%s, sizeof(ui->text_%s), ", prefix, w->id, w->id);
            c_string(out, w->text); fputs(") < 0) goto fail;\n", out);
        }
        if (w->kind == W_BUTTON) {
            fprintf(out, "    if (merlin_gui_button_init(&ui->button_%s, %d, %d, %d, %d, ui->text_%s, 0) < 0 || UIAddButton(ui->context, &ui->button_%s) < 0) goto fail;\n",
                w->id, w->x, w->y, w->width, w->height, w->id, w->id);
        } else if (w->kind == W_CHECKBOX || w->kind == W_RADIO_BUTTON) {
            fprintf(out, "    if (merlin_gui_button_init(&ui->button_%s, %d, %d, %d, %d, ui->text_%s, 0) < 0 || merlin_gui_button_set_type(&ui->button_%s, %s, %d) < 0 || merlin_gui_button_set_checked(&ui->button_%s, %d) < 0 || UIAddButton(ui->context, &ui->button_%s) < 0) goto fail;\n",
                w->id, w->x, w->y, w->width, w->height, w->id, w->id,
                w->kind == W_CHECKBOX ? "MERLIN_BUTTON_TYPE_CHECKBOX" : "MERLIN_BUTTON_TYPE_RADIO",
                w->kind == W_RADIO_BUTTON ? w->group_id : 0,
                w->id, w->checked, w->id);
        } else if (w->kind == W_TEXT_FIELD) {
            fprintf(out, "    ui->textfield_%s = NewTextField(%d, %d, %d, %d, ", w->id, w->x, w->y, w->width, w->height);
            c_string(out, w->text); fprintf(out, ", %d);\n    if (ui->textfield_%s == 0 || UIAddTextField(ui->context, ui->textfield_%s) < 0) goto fail;\n", w->max, w->id, w->id);
        } else if (w->kind == W_LIST_BOX) {
            fprintf(out, "    ui->listbox_%s = NewListBox(%d, %d, %d, %d);\n    if (ui->listbox_%s == 0 || UIAddListBox(ui->context, ui->listbox_%s) < 0) goto fail;\n",
                w->id, w->x, w->y, w->width, w->height, w->id, w->id);
        } else if (w->kind == W_COMBO_BOX) {
            fprintf(out, "    ui->combobox_%s = NewComboBox(%d, %d, %d);\n    if (ui->combobox_%s == 0 || UIAddComboBox(ui->context, ui->combobox_%s) < 0) goto fail;\n",
                w->id, w->x, w->y, w->width, w->id, w->id);
        }
        emit_control_style(out, w);
    }
    fputs("    ui->initialized = 1;\n", out);
    if (mode == MODE_SPLIT) {
        fprintf(out, "    %s_xml_action_ui = ui;\n", prefix);
    }
    if (layout->onload[0]) {
        fputs("    ui->defer_draw = 1;\n", out);
        fprintf(out, "    if (%s_xml_action_%s() < 0) goto fail;\n",
            prefix, layout->onload);
        fputs("    ui->defer_draw = 0;\n", out);
    }
    fputs("    return 0;\nfail:\n", out);
    if (mode == MODE_SPLIT) {
        fprintf(out, "    if (%s_xml_action_ui == ui) %s_xml_action_ui = 0;\n",
            prefix, prefix);
    }
    fprintf(out, "    %s_ui_destroy_internal(ui);\n    return -1;\n}\n\n", prefix);
}

static void emit_draw(FILE *out, const Layout *layout, const char *prefix,
    enum OutputMode mode)
{
    int i; int has_controls = 0;
    fprintf(out, "static int %s_ui_draw_internal(%sUI *ui)\n{\n    if (ui == 0 || !ui->initialized) return -1;\n", prefix, prefix);
    if (layout->style.image_index >= 0) {
        fprintf(out, "    if (merlin_gui_draw_pixels(0, 0, %d, %d, xml2code_bgimage_%d) < 0) return -1;\n",
            layout->width, layout->height, layout->style.image_index);
    } else {
        fprintf(out, "    if (merlin_gui_fill_rect(0, 0, %d, %d, 0x%06Xu) < 0) return -1;\n",
            layout->width, layout->height, layout->bg);
    }
    emit_border(out, 0, 0, layout->width, layout->height, &layout->style);
    for (i = 0; i < layout->node_count; i++) {
        const LayoutNode *node = &layout->nodes[i];
        if (node->kind == NODE_TABLE) {
            fprintf(out, "    if (merlin_gui_fill_rect(%d, %d, %d, %d, 0x%06Xu) < 0) return -1;\n",
                node->x, node->y, node->width, node->height, node->color);
        } else if (node->kind != NODE_WIDGET &&
            (node->style.has_bgcolor || node->style.has_cellbg_color)) {
            fprintf(out, "    if (merlin_gui_fill_rect(%d, %d, %d, %d, 0x%06Xu) < 0) return -1;\n",
                node->x, node->y, node->width, node->height,
                node->style.has_bgcolor ? node->style.bgcolor : node->style.cellbg_color);
        }
        if (node->kind != NODE_WIDGET && node->style.image_index >= 0) {
            fprintf(out, "    if (merlin_gui_draw_pixels(%d, %d, %d, %d, xml2code_bgimage_%d) < 0) return -1;\n",
                node->x, node->y, node->width, node->height,
                node->style.image_index);
        }
        if (node->kind != NODE_WIDGET && node->style.has_border_color) {
            int width = node->style.has_border_width ? node->style.border_width : 1;
            int edge;
            for (edge = 0; edge < width; edge++) {
                fprintf(out, "    if (merlin_gui_draw_line(%d, %d, %d, %d, 0x%06Xu) < 0 || merlin_gui_draw_line(%d, %d, %d, %d, 0x%06Xu) < 0 || merlin_gui_draw_line(%d, %d, %d, %d, 0x%06Xu) < 0 || merlin_gui_draw_line(%d, %d, %d, %d, 0x%06Xu) < 0) return -1;\n",
                    node->x + edge, node->y + edge, node->x + node->width - 1 - edge, node->y + edge, node->style.border_color,
                    node->x + edge, node->y + edge, node->x + edge, node->y + node->height - 1 - edge, node->style.border_color,
                    node->x + edge, node->y + node->height - 1 - edge, node->x + node->width - 1 - edge, node->y + node->height - 1 - edge, node->style.border_color,
                    node->x + node->width - 1 - edge, node->y + edge, node->x + node->width - 1 - edge, node->y + node->height - 1 - edge, node->style.border_color);
            }
        }
    }
    for (i = 0; i < layout->node_count; i++) {
        const LayoutNode *cell = &layout->nodes[i];
        if (cell->kind == NODE_TABLE_CELL) {
            const LayoutNode *row = &layout->nodes[cell->parent];
            const LayoutNode *table = &layout->nodes[row->parent];
            unsigned int background = cell->style.has_bgcolor ? cell->style.bgcolor :
                (cell->header ? table->header_color : table->color);
            UiStyle cell_border = cell->style;
            if (!cell_border.has_border_color) {
                cell_border.has_border_color = 1;
                cell_border.border_color = table->border_color;
            }
            if (!cell_border.has_border_width && table->style.has_border_width) {
                cell_border.has_border_width = 1;
                cell_border.border_width = table->style.border_width;
            }
            fprintf(out, "    if (merlin_gui_fill_rect(%d, %d, %d, %d, 0x%06Xu) < 0) return -1;\n",
                cell->x, cell->y, cell->width, cell->height, background);
            emit_border(out, cell->x, cell->y, cell->width, cell->height,
                &cell_border);
            if (cell->style.image_index >= 0)
                fprintf(out, "    if (merlin_gui_draw_pixels(%d, %d, %d, %d, xml2code_bgimage_%d) < 0) return -1;\n",
                    cell->x, cell->y, cell->width, cell->height,
                    cell->style.image_index);
        }
    }
    for (i = 0; i < layout->count; i++) {
        const Widget *w = &layout->widgets[i];
        if (w->kind == W_RECT) {
            if (w->style.image_index >= 0)
                fprintf(out, "    if (merlin_gui_draw_pixels(%d, %d, %d, %d, xml2code_bgimage_%d) < 0) return -1;\n",
                    w->x, w->y, w->width, w->height, w->style.image_index);
            else
                fprintf(out, "    if (merlin_gui_fill_rect(%d, %d, %d, %d, 0x%06Xu) < 0) return -1;\n", w->x, w->y, w->width, w->height, w->color);
            emit_border(out, w->x, w->y, w->width, w->height, &w->style);
        } else if (w->kind == W_LABEL) {
            int padding = w->style.has_padding ? w->style.padding : 0;
            int label_width = w->width > 0 ? w->width : (int)strlen(w->text) * 8;
            int label_height = w->height > 0 ? w->height : 16;
            int text_x = w->x + padding;
            int text_y = w->y + padding + (label_height - 2 * padding - 16) / 2;
            unsigned int color = w->style.has_text_color ? w->style.text_color : w->color;
            if (w->style.image_index >= 0)
                fprintf(out, "    if (merlin_gui_draw_pixels(%d, %d, %d, %d, xml2code_bgimage_%d) < 0) return -1;\n",
                    w->x, w->y, w->width, w->height, w->style.image_index);
            else if (w->style.has_bgcolor || w->style.has_cellbg_color)
                fprintf(out, "    if (merlin_gui_fill_rect(%d, %d, %d, %d, 0x%06Xu) < 0) return -1;\n",
                    w->x, w->y, w->width, w->height,
                    w->style.has_bgcolor ? w->style.bgcolor : w->style.cellbg_color);
            if (w->style.has_text_align) {
                if (w->style.text_align == STYLE_ALIGN_CENTER)
                    text_x += (label_width - 2 * padding - (int)strlen(w->text) * 8) / 2;
                else if (w->style.text_align == STYLE_ALIGN_RIGHT)
                    text_x += label_width - 2 * padding - (int)strlen(w->text) * 8;
            }
            if (w->style.has_vertical_align) {
                if (w->style.vertical_align == STYLE_VALIGN_TOP) text_y = w->y + padding;
                else if (w->style.vertical_align == STYLE_VALIGN_BOTTOM)
                    text_y = w->y + label_height - padding - 16;
            }
            fprintf(out, "    if (merlin_gui_draw_text(%d, %d, 0x%06Xu, ui->text_%s) < 0) return -1;\n",
                text_x, text_y, color, w->id);
            if (w->style.font_weight == STYLE_WEIGHT_BOLD)
                fprintf(out, "    if (merlin_gui_draw_text(%d, %d, 0x%06Xu, ui->text_%s) < 0) return -1;\n",
                    text_x + 1, text_y, color, w->id);
            emit_border(out, w->x, w->y, label_width, label_height, &w->style);
        }
        if (is_control(w)) { has_controls = 1; }
    }
    if (has_controls) fputs("    return UIDraw(ui->context);\n", out);
    else fputs("    return merlin_gui_present();\n", out);
    fputs("}\n\n", out);
    fprintf(out, "static int %s_ui_event_internal(%sUI *ui, const merlin_window_event *event)\n{\n    int activated = -1;\n    int action;\n    if (ui == 0 || !ui->initialized || event == 0) return -1;\n    action = UIHandleEvent(ui->context, event, &activated);\n", prefix, prefix);
    if (mode == MODE_SPLIT) { fprintf(out, "    %s_xml_action_ui = ui;\n", prefix); }
    fputs("    if (action == MERLIN_UI_EVENT_ACTIVATED) {\n", out);
    for (i = 0; i < layout->count; i++) {
        const Widget *w = &layout->widgets[i];
        if (button_widget_kind(w->kind)) {
            fprintf(out, "        if (activated == %d) {\n", w->control_index);
            if (w->onclick[0]) {
                fprintf(out, "            if (%s_xml_action_%s() < 0) return -1;\n",
                    prefix, w->onclick);
            } else {
                fprintf(out, "            on_%s_click();\n", w->id);
            }
            if (w->kind == W_CHECKBOX || w->kind == W_RADIO_BUTTON) {
                fprintf(out, "            on_%s_change();\n", w->id);
                if (w->onchange[0]) {
                    fprintf(out, "            if (%s_xml_action_%s() < 0) return -1;\n",
                        prefix, w->onchange);
                }
            }
            fputs("        }\n", out);
        } else if (is_control(w)) {
            fprintf(out, "        if (activated == %d) on_%s_click();\n",
                w->control_index, w->id);
        }
    }
    fputs("    } else if (action == MERLIN_UI_EVENT_CHANGED) {\n", out);
    for (i = 0; i < layout->count; i++) {
        const Widget *w = &layout->widgets[i];
        if (is_control(w)) {
            fprintf(out, "        if (UIGetFocus(ui->context) == %d) { on_%s_change();\n",
                w->control_index, w->id);
            if (w->kind == W_TEXT_FIELD && w->onchange[0]) {
                fprintf(out, "            if (%s_xml_action_%s() < 0) return -1;\n",
                    prefix, w->onchange);
            }
            fputs("        }\n", out);
        }
    }
    fputs("    }\n    return action;\n}\n\n", out);
}

static void emit_text_action_prep(FILE *out, const Action *action,
    const char *prefix, enum OutputMode mode, int action_index,
    unsigned int capacity)
{
    char ui_expression[ID_CAP + 32];
    if (!has_value_binding(action->text)) { return; }
    if (mode == MODE_SPLIT) {
        snprintf(ui_expression, sizeof(ui_expression), "%s_xml_action_ui", prefix);
    } else {
        snprintf(ui_expression, sizeof(ui_expression), "&%s_ui_state", prefix);
    }
    fprintf(out, "        char xml_text_%d[%u];\n        if (%s_ui_format_text(xml_text_%d, sizeof(xml_text_%d), ",
        action_index, capacity, prefix, action_index, action_index);
    c_string(out, action->text);
    fprintf(out, ", %s) < 0) return -1;\n", ui_expression);
}

static void emit_text_action_value(FILE *out, const Action *action,
    int action_index)
{
    if (has_value_binding(action->text)) fprintf(out, "xml_text_%d", action_index);
    else c_string(out, action->text);
}

static void emit_xml_actions(FILE *out, const Layout *layout,
    const char *prefix, enum OutputMode mode)
{
    int i, j;
    for (i = 0; i < layout->function_count; i++) {
        const XmlFunction *function = &layout->functions[i];
        fprintf(out, "static int %s_xml_action_%s(void)\n{\n", prefix,
            function->name);
        for (j = 0; j < function->action_count; j++) {
            int action_index = function->action_start + j;
            const Action *action = &layout->actions[action_index];
            if (action->kind == ACTION_CALL) {
                fprintf(out, "    if (%s_xml_action_%s() < 0) return -1;\n", prefix,
                    layout->functions[action->reference_index].name);
            } else if (mode == MODE_SPLIT) {
                if (action->kind == ACTION_SET_TEXT) {
                    fprintf(out, "    if (%s_xml_action_ui == 0) return -1;\n", prefix);
                    emit_text_action_prep(out, action, prefix, mode, action_index, TEXT_CAP);
                    fprintf(out, "    if (%s_ui_set_%s(%s_xml_action_ui, ", prefix, action->target_id, prefix);
                    emit_text_action_value(out, action, action_index);
                    fputs(") < 0) return -1;\n", out);
                } else if (action->kind == ACTION_ADD_ITEM) {
                    fprintf(out, "    if (%s_xml_action_ui == 0) return -1;\n", prefix);
                    emit_text_action_prep(out, action, prefix, mode, action_index, 64);
                    fprintf(out, "    if (%s_ui_add_%s(%s_xml_action_ui, ", prefix, action->target_id, prefix);
                    emit_text_action_value(out, action, action_index);
                    fprintf(out, ", %d) < 0) return -1;\n", action->value);
                } else {
                    fprintf(out, "    if (%s_xml_action_ui == 0 || %s_ui_select_%s(%s_xml_action_ui, %d) < 0) return -1;\n",
                        prefix, prefix, action->target_id, prefix, action->value);
                }
            } else {
                if (action->kind == ACTION_SET_TEXT) {
                    emit_text_action_prep(out, action, prefix, mode, action_index, TEXT_CAP);
                    fprintf(out, "    if (%s_ui_set_%s(", prefix, action->target_id);
                    emit_text_action_value(out, action, action_index);
                    fputs(") < 0) return -1;\n", out);
                } else if (action->kind == ACTION_ADD_ITEM) {
                    emit_text_action_prep(out, action, prefix, mode, action_index, 64);
                    fprintf(out, "    if (%s_ui_add_%s(", prefix, action->target_id);
                    emit_text_action_value(out, action, action_index);
                    fprintf(out, ", %d) < 0) return -1;\n", action->value);
                } else {
                    fprintf(out, "    if (%s_ui_select_%s(%d) < 0) return -1;\n",
                        prefix, action->target_id, action->value);
                }
            }
        }
        fputs("    return 0;\n}\n\n", out);
    }
}

static void emit_destroy(FILE *out, const Layout *layout, const char *prefix)
{
    int i;
    fprintf(out, "static void %s_ui_destroy_internal(%sUI *ui)\n{\n    if (ui == 0) return;\n", prefix, prefix);
    for (i = 0; i < layout->count; i++) {
        const Widget *w = &layout->widgets[i];
        if (w->kind == W_TEXT_FIELD) fprintf(out, "    TextFieldDestroy(ui->textfield_%s);\n", w->id);
        else if (w->kind == W_LIST_BOX) fprintf(out, "    ListBoxDestroy(ui->listbox_%s);\n", w->id);
        else if (w->kind == W_COMBO_BOX) fprintf(out, "    ComboBoxDestroy(ui->combobox_%s);\n", w->id);
    }
    fputs("    UIDestroy(ui->context);\n    memset(ui, 0, sizeof(*ui));\n}\n\n", out);
}

static void emit_checkable_functions(FILE *out, const Layout *layout,
    const Widget *widget, const char *prefix, int split)
{
    int i;
    if (split) {
        fprintf(out, "int %s_ui_get_%s_checked(const %sUI *ui)\n{\n    return ui == 0 || !ui->initialized ? 0 : merlin_gui_button_is_checked(&ui->button_%s);\n}\n\n",
            prefix, widget->id, prefix, widget->id);
        fprintf(out, "int %s_ui_set_%s_checked(%sUI *ui, int checked)\n{\n    if (ui == 0 || !ui->initialized) return -1;\n",
            prefix, widget->id, prefix);
    } else {
        fprintf(out, "int %s_ui_get_%s_checked(void)\n{\n    return %s_ui_state.initialized ? merlin_gui_button_is_checked(&%s_ui_state.button_%s) : 0;\n}\n\n",
            prefix, widget->id, prefix, prefix, widget->id);
        fprintf(out, "int %s_ui_set_%s_checked(int checked)\n{\n    %sUI *ui = &%s_ui_state;\n    if (!ui->initialized) return -1;\n",
            prefix, widget->id, prefix, prefix);
    }
    if (widget->kind == W_RADIO_BUTTON) {
        fputs("    if (checked) {\n", out);
        for (i = 0; i < layout->count; i++) {
            const Widget *other = &layout->widgets[i];
            if (other->kind == W_RADIO_BUTTON && other->group_id == widget->group_id &&
                strcmp(other->id, widget->id)) {
                fprintf(out, "        if (merlin_gui_button_set_checked(&ui->button_%s, 0) < 0) return -1;\n", other->id);
            }
        }
        fprintf(out, "        if (merlin_gui_button_set_checked(&ui->button_%s, 1) < 0) return -1;\n    } else if (merlin_gui_button_set_checked(&ui->button_%s, 0) < 0) return -1;\n",
            widget->id, widget->id);
    } else {
        fprintf(out, "    if (merlin_gui_button_set_checked(&ui->button_%s, checked) < 0) return -1;\n",
            widget->id);
    }
    if (split) {
        fputs("    return 0;\n}\n\n", out);
    } else {
        fprintf(out, "    return ui->defer_draw ? 0 : %s_ui_draw_internal(ui);\n}\n\n", prefix);
    }
}

static void emit_public_widget_functions(FILE *out, const Layout *layout,
    const char *prefix, enum OutputMode mode)
{
    int i; int split = mode == MODE_SPLIT;
    for (i = 0; i < layout->count; i++) {
        const Widget *w = &layout->widgets[i];
        if (is_text_or_button(w)) {
            fprintf(out, "int %s_ui_set_%s(%s%sUI *ui, const char *text)\n{\n    if (ui == 0 || !ui->initialized || text == 0) return -1;\n", prefix, w->id, split ? "" : "", split ? prefix : "");
            if (!split) { /* no-op: the conditional signature below is emitted separately */ }
            fprintf(out, "    if (%s_ui_copy_text(ui->text_%s, sizeof(ui->text_%s), text) < 0) return -1;\n", prefix, w->id, w->id);
            if (button_widget_kind(w->kind)) fprintf(out, "    ui->button_%s.label = ui->text_%s;\n", w->id, w->id);
            fputs("    return 0;\n}\n\n", out);
        } else if (w->kind == W_TEXT_FIELD) {
            fprintf(out, "int %s_ui_set_%s(%s%sUI *ui, const char *text)\n{\n    if (ui == 0 || !ui->initialized) return -1;\n    return TextFieldSetValue(ui->textfield_%s, text);\n}\n\n",
                prefix, w->id, split ? "" : "", split ? prefix : "", w->id);
            fprintf(out, "const char *%s_ui_get_%s(const %s%sUI *ui)\n{\n    return ui == 0 || !ui->initialized ? 0 : TextFieldGetValue(ui->textfield_%s);\n}\n\n",
                prefix, w->id, split ? "" : "", split ? prefix : "", w->id);
        } else if (w->kind == W_LIST_BOX) {
            fprintf(out, "int %s_ui_add_%s(%s%sUI *ui, const char *label, int value)\n{\n    return ui == 0 || !ui->initialized ? -1 : ListBoxAddItem(ui->listbox_%s, label, value);\n}\n\n",
                prefix, w->id, split ? "" : "", split ? prefix : "", w->id);
            fprintf(out, "int %s_ui_select_%s(%s%sUI *ui, int index)\n{\n    return ui == 0 || !ui->initialized ? -1 : ListBoxSetSelected(ui->listbox_%s, index);\n}\n\n",
                prefix, w->id, split ? "" : "", split ? prefix : "", w->id);
        } else if (w->kind == W_COMBO_BOX) {
            fprintf(out, "int %s_ui_add_%s(%s%sUI *ui, const char *label, int value)\n{\n    return ui == 0 || !ui->initialized ? -1 : ComboBoxAddItem(ui->combobox_%s, label, value);\n}\n\n",
                prefix, w->id, split ? "" : "", split ? prefix : "", w->id);
            fprintf(out, "int %s_ui_select_%s(%s%sUI *ui, int index)\n{\n    return ui == 0 || !ui->initialized ? -1 : ComboBoxSetSelected(ui->combobox_%s, index);\n}\n\n",
                prefix, w->id, split ? "" : "", split ? prefix : "", w->id);
        }
        if (w->kind == W_CHECKBOX || w->kind == W_RADIO_BUTTON) {
            emit_checkable_functions(out, layout, w, prefix, split);
        }
    }
}

static void emit_public_widget_functions_full(FILE *out, const Layout *layout,
    const char *prefix)
{
    int i;
    for (i = 0; i < layout->count; i++) {
        const Widget *w = &layout->widgets[i];
        if (is_text_or_button(w)) {
            fprintf(out, "int %s_ui_set_%s(const char *text)\n{\n    %sUI *ui = &%s_ui_state;\n    if (!ui->initialized || text == 0) return -1;\n", prefix, w->id, prefix, prefix);
            fprintf(out, "    if (%s_ui_copy_text(ui->text_%s, sizeof(ui->text_%s), text) < 0) return -1;\n", prefix, w->id, w->id);
            if (button_widget_kind(w->kind)) fprintf(out, "    ui->button_%s.label = ui->text_%s;\n", w->id, w->id);
            fprintf(out, "    return ui->defer_draw ? 0 : %s_ui_draw_internal(ui);\n}\n\n", prefix);
        } else if (w->kind == W_TEXT_FIELD) {
            fprintf(out, "int %s_ui_set_%s(const char *text)\n{\n    %sUI *ui = &%s_ui_state;\n    if (!ui->initialized) return -1;\n    if (TextFieldSetValue(ui->textfield_%s, text) < 0) return -1;\n    return ui->defer_draw ? 0 : %s_ui_draw_internal(ui);\n}\n\n",
                prefix, w->id, prefix, prefix, w->id, prefix);
            fprintf(out, "const char *%s_ui_get_%s(void)\n{\n    return %s_ui_state.initialized ? TextFieldGetValue(%s_ui_state.textfield_%s) : 0;\n}\n\n",
                prefix, w->id, prefix, prefix, w->id);
        } else if (w->kind == W_LIST_BOX) {
            fprintf(out, "int %s_ui_add_%s(const char *label, int value)\n{\n    int result;\n    if (!%s_ui_state.initialized) return -1;\n    result = ListBoxAddItem(%s_ui_state.listbox_%s, label, value);\n    if (result >= 0 && !%s_ui_state.defer_draw) (void)%s_ui_draw_internal(&%s_ui_state);\n    return result;\n}\n\n",
                prefix, w->id, prefix, prefix, w->id, prefix, prefix, prefix);
            fprintf(out, "int %s_ui_select_%s(int index)\n{\n    if (!%s_ui_state.initialized) return -1;\n    if (ListBoxSetSelected(%s_ui_state.listbox_%s, index) < 0) return -1;\n    return %s_ui_state.defer_draw ? 0 : %s_ui_draw_internal(&%s_ui_state);\n}\n\n",
                prefix, w->id, prefix, prefix, w->id, prefix, prefix, prefix);
        } else if (w->kind == W_COMBO_BOX) {
            fprintf(out, "int %s_ui_add_%s(const char *label, int value)\n{\n    int result;\n    if (!%s_ui_state.initialized) return -1;\n    result = ComboBoxAddItem(%s_ui_state.combobox_%s, label, value);\n    if (result >= 0 && !%s_ui_state.defer_draw) (void)%s_ui_draw_internal(&%s_ui_state);\n    return result;\n}\n\n",
                prefix, w->id, prefix, prefix, w->id, prefix, prefix, prefix);
            fprintf(out, "int %s_ui_select_%s(int index)\n{\n    if (!%s_ui_state.initialized) return -1;\n    if (ComboBoxSetSelected(%s_ui_state.combobox_%s, index) < 0) return -1;\n    return %s_ui_state.defer_draw ? 0 : %s_ui_draw_internal(&%s_ui_state);\n}\n\n",
                prefix, w->id, prefix, prefix, w->id, prefix, prefix, prefix);
        }
        if (w->kind == W_CHECKBOX || w->kind == W_RADIO_BUTTON) {
            emit_checkable_functions(out, layout, w, prefix, 0);
        }
    }
}

static void emit_common(FILE *out, const Layout *layout, const char *prefix,
    const char *header_name, enum OutputMode mode)
{
    emit_source_preamble(out, layout, prefix, header_name, mode);
    emit_init(out, layout, prefix, mode);
    emit_draw(out, layout, prefix, mode);
    emit_destroy(out, layout, prefix);
    if (mode == MODE_SPLIT) {
        emit_public_widget_functions(out, layout, prefix, mode);
        emit_xml_actions(out, layout, prefix, mode);
        fprintf(out, "int %s_ui_init(%sUI *ui) { return %s_ui_init_internal(ui); }\n", prefix, prefix, prefix);
        fprintf(out, "int %s_ui_draw(%sUI *ui) { return %s_ui_draw_internal(ui); }\n", prefix, prefix, prefix);
        fprintf(out, "int %s_ui_handle_event(%sUI *ui, const merlin_window_event *event) { %s_xml_action_ui = ui; return %s_ui_event_internal(ui, event); }\n", prefix, prefix, prefix, prefix);
        fprintf(out, "void %s_ui_destroy(%sUI *ui) { if (%s_xml_action_ui == ui) %s_xml_action_ui = 0; %s_ui_destroy_internal(ui); }\n", prefix, prefix, prefix, prefix, prefix);
    } else if (mode == MODE_FULL) {
        emit_public_widget_functions_full(out, layout, prefix);
        emit_xml_actions(out, layout, prefix, mode);
        fprintf(out, "int %s_ui_run(void)\n{\n    merlin_window_event event;\n    int result;\n", prefix);
        fputs("    if (merlin_window_open(", out); c_string(out, layout->title);
        fprintf(out, ", %d, %d) < 0) return 1;\n", layout->width, layout->height);
        fprintf(out, "    if (%s_ui_init_internal(&%s_ui_state) < 0) { merlin_window_close(); return 1; }\n", prefix, prefix);
        fprintf(out, "    if (%s_ui_draw_internal(&%s_ui_state) < 0) { %s_ui_destroy_internal(&%s_ui_state); merlin_window_close(); return 1; }\n", prefix, prefix, prefix, prefix);
        fputs("    for (;;) {\n        result = merlin_window_wait_event(&event);\n        if (result < 0) { ", out);
        fprintf(out, "%s_ui_destroy_internal(&%s_ui_state); merlin_window_close(); return 1; }\n", prefix, prefix);
        fputs("        if (event.type == MERLIN_EVENT_KEY_DOWN &&\n            (event.key == 27 || event.key == 'q' || event.key == 'Q')) {\n", out);
        fprintf(out, "            %s_ui_destroy_internal(&%s_ui_state);\n", prefix, prefix);
        fputs("            merlin_window_close();\n            return 0;\n        }\n", out);
        fprintf(out, "        if (%s_ui_event_internal(&%s_ui_state, &event) < 0) { %s_ui_destroy_internal(&%s_ui_state); merlin_window_close(); return 1; }\n", prefix, prefix, prefix, prefix);
        fprintf(out, "        if (%s_ui_draw_internal(&%s_ui_state) < 0) { %s_ui_destroy_internal(&%s_ui_state); merlin_window_close(); return 1; }\n    }\n}\n", prefix, prefix, prefix, prefix);
    } else {
        emit_public_widget_functions_full(out, layout, prefix);
        emit_xml_actions(out, layout, prefix, mode);
        fprintf(out, "int build_ui(void) { return %s_ui_init_internal(&%s_ui_state); }\n", prefix, prefix);
        fputs("static int run_generated_ui(void)\n{\n    merlin_window_event event;\n    int result;\n", out);
        fputs("    if (merlin_window_open(", out); c_string(out, layout->title);
        fprintf(out, ", %d, %d) < 0) return 1;\n", layout->width, layout->height);
        fputs("    if (build_ui() < 0) { merlin_window_close(); return 1; }\n", out);
        fprintf(out, "    if (%s_ui_draw_internal(&%s_ui_state) < 0) { %s_ui_destroy_internal(&%s_ui_state); merlin_window_close(); return 1; }\n", prefix, prefix, prefix, prefix);
        fputs("    for (;;) {\n        result = merlin_window_wait_event(&event);\n", out);
        fprintf(out, "        if (result < 0) { %s_ui_destroy_internal(&%s_ui_state); merlin_window_close(); return 1; }\n", prefix, prefix);
        fprintf(out, "        if (event.type == MERLIN_EVENT_KEY_DOWN &&\n            (event.key == 27 || event.key == 'q' || event.key == 'Q')) {\n            %s_ui_destroy_internal(&%s_ui_state);\n            merlin_window_close();\n            return 0;\n        }\n", prefix, prefix);
        fprintf(out, "        if (%s_ui_event_internal(&%s_ui_state, &event) < 0) { %s_ui_destroy_internal(&%s_ui_state); merlin_window_close(); return 1; }\n", prefix, prefix, prefix, prefix);
        fprintf(out, "        if (%s_ui_draw_internal(&%s_ui_state) < 0) { %s_ui_destroy_internal(&%s_ui_state); merlin_window_close(); return 1; }\n    }\n}\n\n", prefix, prefix, prefix, prefix);
        fputs("int main(void) { return run_generated_ui(); }\n", out);
    }
}

static int write_one(const char *path, int header, const Layout *layout,
    const char *prefix, const char *guard, const char *header_name,
    enum OutputMode mode)
{
    char tmp[PATH_CAP + 16]; FILE *f; int ok;
    if (snprintf(tmp, sizeof(tmp), "%s.tmp", path) >= (int)sizeof(tmp)) {
        fprintf(stderr, "xml2code: output path is too long\n"); return 0;
    }
    f = fopen(tmp, "wb");
    if (!f) { fprintf(stderr, "xml2code: cannot create '%s': %s\n", tmp, strerror(errno)); return 0; }
    if (header) emit_header(f, layout, prefix, guard, mode);
    else emit_common(f, layout, prefix, header_name, mode);
    {
        int had_error = ferror(f);
        int close_error = fclose(f);
        ok = !had_error && close_error == 0;
    }
    if (!ok) { fprintf(stderr, "xml2code: failed writing '%s'\n", tmp); remove(tmp); return 0; }
    if (rename(tmp, path) != 0) {
        fprintf(stderr, "xml2code: cannot install '%s': %s\n", path, strerror(errno)); remove(tmp); return 0;
    }
    return 1;
}

static int load_file(const char *path, char **data, size_t *length)
{
    FILE *f = fopen(path, "rb"); long size; char *buffer;
    if (!f) { fprintf(stderr, "xml2code: cannot open '%s': %s\n", path, strerror(errno)); return 0; }
    if (fseek(f, 0, SEEK_END) != 0 || (size = ftell(f)) < 0 || (unsigned long)size > XML_LIMIT || fseek(f, 0, SEEK_SET) != 0) {
        fprintf(stderr, "xml2code: input must be a readable file no larger than %u bytes\n", XML_LIMIT); fclose(f); return 0;
    }
    buffer = (char *)malloc((size_t)size + 1);
    if (!buffer) { fprintf(stderr, "xml2code: out of memory\n"); fclose(f); return 0; }
    if (fread(buffer, 1, (size_t)size, f) != (size_t)size) {
        fprintf(stderr, "xml2code: failed reading '%s'\n", path); free(buffer); fclose(f); return 0;
    }
    if (fclose(f) != 0) { fprintf(stderr, "xml2code: failed closing '%s'\n", path); free(buffer); return 0; }
    if (memchr(buffer, '\0', (size_t)size) != NULL) { fprintf(stderr, "xml2code: input contains a NUL byte\n"); free(buffer); return 0; }
    buffer[size] = '\0'; *data = buffer; *length = (size_t)size; return 1;
}

static int make_path(char *out, size_t cap, const char *stem, const char *suffix)
{
    int n = snprintf(out, cap, "%s%s", stem, suffix);
    return n >= 0 && (size_t)n < cap;
}

static void usage(FILE *f)
{
    fputs("xml2code - Merlin ahead-of-time UI generator\n"
          "Usage: xml2code [MODE] <input.xml|input.mxml|input.mxui> [-o <prefix-or-output.c>]\n\n"
          "Modes:\n"
          "  (default)          Generate <prefix>_ui.h and <prefix>_ui.c;\n"
          "                     generated code owns the window and event loop.\n"
          "  -use-direct-gen    Generate widget bindings only; app owns main/window loop.\n"
          "  -gen-direct        Generate one standalone C file with build_ui() and main().\n\n"
          "-o is an output stem; an optional trailing .c is stripped. Paired modes\n"
          "write <stem>_ui.h/.c; -gen-direct writes <stem>.c. Without -o, the\n"
          "input path without its .xml, .mxml, or .mxui extension is the stem.\n", f);
}

static int parse_cli(int argc, char **argv, enum OutputMode *mode,
    const char **input, const char **outarg)
{
    int i; *mode = MODE_FULL; *input = NULL; *outarg = NULL;
    for (i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "-h") || !strcmp(argv[i], "--help")) { usage(stdout); return 2; }
        else if (!strcmp(argv[i], "-use-direct-gen")) {
            if (*mode != MODE_FULL) { fprintf(stderr, "xml2code: select only one generation mode\n"); return 0; }
            *mode = MODE_SPLIT;
        } else if (!strcmp(argv[i], "-gen-direct")) {
            if (*mode != MODE_FULL) { fprintf(stderr, "xml2code: select only one generation mode\n"); return 0; }
            *mode = MODE_DIRECT;
        } else if (!strcmp(argv[i], "-o")) {
            if (*outarg != NULL || i + 1 >= argc) { fprintf(stderr, "xml2code: -o requires one output stem\n"); return 0; }
            *outarg = argv[++i];
        } else if (argv[i][0] == '-') {
            fprintf(stderr, "xml2code: unknown option '%s'\n", argv[i]); return 0;
        } else if (*input == NULL) { *input = argv[i]; }
        else { fprintf(stderr, "xml2code: only one input XML file is supported\n"); return 0; }
    }
    if (*input == NULL) { usage(stderr); return 0; }
    return 1;
}

int main(int argc, char **argv)
{
    enum OutputMode mode; const char *input, *outarg; char *xml = NULL;
    size_t length; Parser parser; Layout layout; char stem[PATH_CAP], prefix[ID_CAP];
    char prefix_upper[ID_CAP + 8], guard[ID_CAP + 16];
    char source_path[PATH_CAP], header_path[PATH_CAP], header_name[PATH_CAP];
    size_t stem_len, input_extension_length; int cli;
    cli = parse_cli(argc, argv, &mode, &input, &outarg);
    if (cli == 2) { return 0; }
    if (cli == 0) { return 2; }
    input_extension_length = layout_extension_length(input);
    if (input_extension_length == 0) {
        fprintf(stderr, "xml2code: input extension must be .xml, .mxml, or .mxui\n");
        return 2;
    }
    if (!load_file(input, &xml, &length)) { return 1; }
    memset(&parser, 0, sizeof(parser)); parser.data = xml; parser.length = length; parser.line = 1; parser.column = 1;
    if (!parse_layout(&parser, &layout)) {
        fprintf(stderr, "xml2code: %s\n", parser.error[0] ? parser.error : "invalid XML layout");
        free(xml); return 1;
    }
    apply_table_styles(&layout);
    if (!load_layout_images(&layout, input)) {
        free_layout_images(&layout);
        free(xml);
        return 1;
    }
    if (outarg != NULL) {
        if (strlen(outarg) >= sizeof(stem)) { fprintf(stderr, "xml2code: output stem is too long\n"); free(xml); return 2; }
        strcpy(stem, outarg);
    } else {
        if (strlen(input) >= sizeof(stem)) { fprintf(stderr, "xml2code: input path is too long\n"); free(xml); return 2; }
        strcpy(stem, input);
        stem_len = strlen(stem);
        stem[stem_len - input_extension_length] = '\0';
    }
    stem_len = strlen(stem);
    if (stem_len >= 2 && stem[stem_len - 2] == '.' &&
        tolower((unsigned char)stem[stem_len - 1]) == 'c') { stem[stem_len - 2] = '\0'; }
    if (!make_prefix(stem, prefix, sizeof(prefix))) {
        fprintf(stderr, "xml2code: output basename is too long to form C identifiers\n");
        free(xml); return 2;
    }
    upper_identifier(prefix_upper, sizeof(prefix_upper), prefix);
    if (snprintf(guard, sizeof(guard), "XML2CODE_%s_UI_H", prefix_upper) >= (int)sizeof(guard)) {
        fprintf(stderr, "xml2code: generated include guard too long\n"); free(xml); return 2;
    }
    if (mode == MODE_DIRECT) {
        if (!make_path(source_path, sizeof(source_path), stem, ".c")) { fprintf(stderr, "xml2code: output path is too long\n"); free(xml); return 2; }
        if (!write_one(source_path, 0, &layout, prefix, guard, "", mode)) { free(xml); return 1; }
        printf("Generated %s\n", source_path);
    } else {
        if (!make_path(source_path, sizeof(source_path), stem, "_ui.c") ||
            !make_path(header_path, sizeof(header_path), stem, "_ui.h")) {
            fprintf(stderr, "xml2code: output path is too long\n"); free(xml); return 2;
        }
        strcpy(header_name, base_name(header_path));
        if (!write_one(header_path, 1, &layout, prefix, guard, header_name, mode) ||
            !write_one(source_path, 0, &layout, prefix, guard, header_name, mode)) {
            free(xml); return 1;
        }
        printf("Generated %s and %s\n", header_path, source_path);
    }
    free_layout_images(&layout);
    free(xml);
    return 0;
}
