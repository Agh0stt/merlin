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

#define XML_LIMIT (1024u * 1024u)
#define MAX_WIDGETS 128
#define MAX_CONTAINERS 64
#define MAX_LAYOUT_NODES (MAX_WIDGETS + MAX_CONTAINERS)
#define MAX_LAYOUT_DEPTH 32
#define MAX_CONTROLS 32
#define MAX_FUNCTIONS 32
#define MAX_ACTIONS 128
#define MAX_ATTRS 16
#define NAME_CAP 96
#define VALUE_CAP 4096
#define ID_CAP 64
#define TEXT_CAP 1024
#define PATH_CAP 4096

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
    int control_index;
    int node_index;
} Widget;

typedef enum LayoutNodeKind {
    NODE_WIDGET, NODE_VBOX, NODE_HBOX
} LayoutNodeKind;

typedef struct LayoutNode {
    LayoutNodeKind kind;
    int parent, first_child, last_child, next_sibling;
    int widget_index;
    int x, y, width, height, spacing, padding;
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
    Widget widgets[MAX_WIDGETS];
    LayoutNode nodes[MAX_LAYOUT_NODES];
    int count, controls;
    int node_count, container_count;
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
    int i; size_t j;
    for (i = 0; i < tag->attr_count; i++) {
        for (j = 0; j < count; j++) {
            if (!strcmp(tag->attrs[i].name, allowed[j])) { break; }
        }
        if (j == count) { fail(p, "unknown attribute '%s' on <%s>", tag->attrs[i].name, tag->name); return 0; }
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
    static const char *const rect_attrs[] = { "x", "y", "width", "height", "color" };
    static const char *const label_attrs[] = { "id", "x", "y", "width", "height", "color", "text" };
    static const char *const button_attrs[] = { "id", "x", "y", "width", "height", "text", "onclick" };
    static const char *const checkbox_attrs[] = { "id", "x", "y", "width", "height", "text", "checked", "onclick", "onchange" };
    static const char *const radio_attrs[] = { "id", "x", "y", "width", "height", "text", "checked", "group", "onclick", "onchange" };
    static const char *const field_attrs[] = { "id", "x", "y", "width", "height", "text", "max", "onchange" };
    static const char *const list_attrs[] = { "id", "x", "y", "width", "height" };
    static const char *const combo_attrs[] = { "id", "x", "y", "width" };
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
        layout->nodes[parent].kind != NODE_HBOX) {
        fail(p, "widgets may only be placed inside VBox or HBox");
        return 0;
    }
    w = &layout->widgets[layout->count]; memset(w, 0, sizeof(*w)); w->kind = kind;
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
        if (!parse_dimension(p, tag, "width", 1, 0, 1024, parent >= 0,
            &w->width, &fill_width)) { return 0; }
        w->height = 24;
    } else if (kind == W_LABEL && parent < 0) {
        if (!parse_dimension(p, tag, "width", 0, 0, 1024, 0,
                &w->width, &fill_width) ||
            !parse_dimension(p, tag, "height", 0, 16, 768, 0,
                &w->height, &fill_height)) { return 0; }
    } else if (width_required || height_required) {
        if (!parse_dimension(p, tag, "width", width_required, 0, 1024,
                parent >= 0, &w->width, &fill_width) ||
            !parse_dimension(p, tag, "height", height_required, 0, 768,
                parent >= 0, &w->height, &fill_height)) { return 0; }
    }
    if (!parse_integer(p, tag, "x", 0, parent < 0, 0, 1024, &w->x) ||
        !parse_integer(p, tag, "y", 0, parent < 0, 0, 768, &w->y)) { return 0; }
    if (kind == W_RECT || kind == W_LABEL) {
        if (!parse_color(p, tag, "color", 1, 0, &w->color)) { return 0; }
    }
    if (kind == W_LABEL || button_widget_kind(kind) || kind == W_TEXT_FIELD) {
        text = attribute(tag, "text");
        if (kind != W_TEXT_FIELD && text == NULL) { fail(p, "<%s> requires attribute 'text'", tag->name); return 0; }
        if (text == NULL) { text = ""; }
        if (strlen(text) >= sizeof(w->text)) { fail(p, "text on widget '%s' is too long", w->id); return 0; }
        if (kind == W_TEXT_FIELD && !text_is_single_line(text)) { fail(p, "TextField '%s' text must be single-line", w->id); return 0; }
        strcpy(w->text, text);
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
        "x", "y", "width", "height", "spacing", "padding"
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
        layout->nodes[parent].kind != NODE_HBOX) {
        fail(p, "layout containers may only be nested in VBox or HBox");
        return 0;
    }
    if (!attr_allowed(p, tag, attrs, sizeof(attrs) / sizeof(attrs[0]))) { return 0; }
    if (!parse_integer(p, tag, "x", 0, parent < 0, 0, 1024, &x) ||
        !parse_integer(p, tag, "y", 0, parent < 0, 0, 768, &y) ||
        !parse_dimension(p, tag, "width", 1, 0, 1024, parent >= 0,
            &width, &fill_width) ||
        !parse_dimension(p, tag, "height", 1, 0, 768, parent >= 0,
            &height, &fill_height) ||
        !parse_integer(p, tag, "spacing", 0, 0, 0, 256, &spacing) ||
        !parse_integer(p, tag, "padding", 0, 0, 0, 256, &padding)) { return 0; }
    kind = !strcmp(tag->name, "VBox") ? NODE_VBOX : NODE_HBOX;
    node = add_layout_node(p, layout, kind, parent, -1, x, y, width, height,
        spacing, padding, fill_width, fill_height);
    if (node < 0) { return 0; }
    layout->container_count++;
    return parse_layout_children(p, layout, node, tag->name, depth + 1);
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
    layout->root_first_child = -1;
    layout->root_last_child = -1;
    if (!parse_layout_children(p, layout, -1, "Window", 0)) { return 0; }
    closed = 1;
    if (p->error[0]) { return 0; }
    skip_misc(p);
    if (p->error[0]) { return 0; }
    if (!at_end(p)) { fail(p, "content after </Window>"); return 0; }
    if (!closed || !resolve_layout(p, layout)) { return 0; }
    return validate_actions(p, layout);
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
    fprintf(out, "    if (merlin_gui_fill_rect(0, 0, %d, %d, 0x%06Xu) < 0) return -1;\n",
        layout->width, layout->height, layout->bg);
    for (i = 0; i < layout->count; i++) {
        const Widget *w = &layout->widgets[i];
        if (w->kind == W_RECT)
            fprintf(out, "    if (merlin_gui_fill_rect(%d, %d, %d, %d, 0x%06Xu) < 0) return -1;\n", w->x, w->y, w->width, w->height, w->color);
        else if (w->kind == W_LABEL)
            fprintf(out, "    if (merlin_gui_draw_text(%d, %d, 0x%06Xu, ui->text_%s) < 0) return -1;\n", w->x, w->y, w->color, w->id);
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
    free(xml);
    return 0;
}
