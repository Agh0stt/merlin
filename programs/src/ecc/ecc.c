#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>
#include "xfpack.h"

/* ECC: a deliberately small, portable C99-hosted compiler for 32-bit x86. */
#define TOKEN_TEXT 512
#define MAX_VARS 256
#define MAX_PARAMS 32
#define MAX_ARGS 32
#define MAX_LOOPS 128
#define MAX_STRINGS 512
#define MAX_INCLUDE_DEPTH 16
#define MAX_INCLUDE_FILES 64
#define MAX_INCLUDE_DIRS 16
#define ECC_PATH_CAP 512
#define ECC_SOURCE_LIMIT (4u * 1024u * 1024u)

typedef enum { T_EOF, T_ID, T_NUM, T_STR, T_CHAR, T_PUNCT } TokenKind;
typedef struct { TokenKind kind; char text[TOKEN_TEXT]; int line; long number; } Token;
typedef struct { char name[TOKEN_TEXT]; int offset; int parameter; int scope; } Variable;
typedef struct { char name[TOKEN_TEXT]; long value; int initialized; } Global;
typedef struct { char name[TOKEN_TEXT]; long value; } Constant;
typedef struct { char bytes[TOKEN_TEXT]; int length; int label; } StringLiteral;
typedef struct { char *data; size_t length; size_t capacity; } SourceBuffer;

static char *source;
static size_t source_len, source_pos;
static int source_line = 1;
static Token tok, look;
static FILE *out;
static char *assembly;
static size_t assembly_len, assembly_cap;
static Variable vars[MAX_VARS];
static int var_count, local_slots, max_slots, current_scope;
static int call_temp_depth;
static Global globals[MAX_VARS];
static int global_count;
static Constant constants[MAX_VARS];
static int constant_count;
static StringLiteral strings[MAX_STRINGS];
static int string_count;
static int label_id, loop_break[MAX_LOOPS], loop_continue[MAX_LOOPS], loop_depth;
static int failed;
static char error_message[256];
static int target_merlin;
static char include_dirs[MAX_INCLUDE_DIRS][ECC_PATH_CAP];
static int include_dir_count;
static char included_files[MAX_INCLUDE_FILES][ECC_PATH_CAP];
static int included_file_count;
static char typedef_names[MAX_VARS][TOKEN_TEXT];
static int typedef_count;
static char preprocess_error[256];

static int ch_at(size_t p) { return p < source_len ? (unsigned char)source[p] : 0; }
static int ident_start(int c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_'; }
static int ident_part(int c) { return ident_start(c) || (c >= '0' && c <= '9'); }
static void copy_text(char *dst, size_t capacity, const char *src) {
    size_t i = 0; if (!capacity) return;
    while (src[i] && i + 1 < capacity) { dst[i] = src[i]; i++; }
    dst[i] = 0;
}
static void set_error(const char *message) {
    if (!failed) { failed = 1; copy_text(error_message, sizeof(error_message), message); }
}

static int source_buffer_append(SourceBuffer *buffer, const char *data, size_t length) {
    size_t needed, capacity;
    char *grown;
    if (length > ECC_SOURCE_LIMIT || buffer->length > ECC_SOURCE_LIMIT - length) return 0;
    needed = buffer->length + length + 1;
    if (needed > buffer->capacity) {
        capacity = buffer->capacity ? buffer->capacity : 4096;
        while (capacity < needed) {
            if (capacity > ECC_SOURCE_LIMIT / 2) { capacity = ECC_SOURCE_LIMIT + 1; break; }
            capacity *= 2;
        }
        if (capacity > ECC_SOURCE_LIMIT + 1) return 0;
        grown = (char *)realloc(buffer->data, capacity);
        if (!grown) return 0;
        buffer->data = grown; buffer->capacity = capacity;
    }
    memcpy(buffer->data + buffer->length, data, length);
    buffer->length += length; buffer->data[buffer->length] = 0;
    return 1;
}

static int path_is_absolute(const char *path) {
    return path[0] == '/' || path[0] == '\\' ||
        (ident_start((unsigned char)path[0]) && path[1] == ':');
}
static int path_exists(const char *path) {
    FILE *file = fopen(path, "rb");
    if (!file) return 0;
    fclose(file); return 1;
}
static int join_path(char *result, size_t capacity, const char *directory,
                     const char *name) {
    size_t length = strlen(directory);
    int written = snprintf(result, capacity, "%s%s%s", directory,
        (length && directory[length - 1] != '/' && directory[length - 1] != '\\') ? "/" : "", name);
    return written >= 0 && (size_t)written < capacity;
}
static int find_include_path(const char *including_file, const char *name,
                             int quoted, char *result, size_t capacity) {
    char directory[ECC_PATH_CAP];
    const char *slash, *backslash;
    int i;
    if (path_is_absolute(name)) {
        if (strlen(name) >= capacity) return 0;
        copy_text(result, capacity, name); return path_exists(result);
    }
    slash = strrchr(including_file, '/'); backslash = strrchr(including_file, '\\');
    if (backslash && (!slash || backslash > slash)) slash = backslash;
    if (quoted && slash) {
        size_t length = (size_t)(slash - including_file);
        if (length < sizeof(directory)) {
            if (!length && *slash == '/') { directory[0] = '/'; directory[1] = 0; length = 1; }
            else { memcpy(directory, including_file, length); directory[length] = 0; }
            if (join_path(result, capacity, directory, name) && path_exists(result)) return 1;
        }
    } else if (quoted && join_path(result, capacity, ".", name) && path_exists(result)) return 1;
    for (i = 0; i < include_dir_count; ++i)
        if (join_path(result, capacity, include_dirs[i], name) && path_exists(result)) return 1;
    if (join_path(result, capacity, "include", name) && path_exists(result)) return 1;
    if (join_path(result, capacity, "/include", name) && path_exists(result)) return 1;
    return 0;
}
static int was_included(const char *path) {
    int i;
    for (i = 0; i < included_file_count; ++i)
        if (!strcmp(included_files[i], path)) return 1;
    return 0;
}
static int preprocess_file(const char *path, SourceBuffer *output, int depth);
static const char *skip_space(const char *p) {
    while (*p == ' ' || *p == '\t' || *p == '\r') p++;
    return p;
}
static int integer_digit(int c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}
static unsigned int parse_integer_bits(const char *text, const char **end) {
    const char *p = text;
    unsigned int value = 0;
    int base = 10, digits = 0, digit;
    if (p[0] == '0' && (p[1] == 'x' || p[1] == 'X')) { base = 16; p += 2; }
    else if (p[0] == '0' && p[1] >= '0' && p[1] <= '7') { base = 8; p++; digits = 1; }
    while ((digit = integer_digit((unsigned char)*p)) >= 0 && digit < base) {
        value = value * (unsigned int)base + (unsigned int)digit; p++; digits++;
    }
    if (!digits && text[0] == '0' && text[1] != 'x' && text[1] != 'X') digits = 1;
    if (end) *end = digits ? p : text;
    return value;
}
static int process_directive(const char *line, const char *path,
                             SourceBuffer *output, int depth) {
    const char *p = skip_space(line);
    char directive[32]; size_t d = 0;
    if (*p != '#') return 0;
    p = skip_space(p + 1);
    while (ident_part((unsigned char)*p) && d + 1 < sizeof(directive)) directive[d++] = *p++;
    directive[d] = 0; p = skip_space(p);
    if (!strcmp(directive, "include")) {
        char name[ECC_PATH_CAP], resolved[ECC_PATH_CAP]; size_t n = 0;
        int quoted; char delimiter;
        if (*p != '"' && *p != '<') {
            snprintf(preprocess_error, sizeof(preprocess_error), "%s: malformed #include", path); return -1;
        }
        quoted = *p == '"'; delimiter = quoted ? '"' : '>'; p++;
        while (*p && *p != delimiter && n + 1 < sizeof(name)) name[n++] = *p++;
        name[n] = 0;
        if (*p != delimiter || !n) {
            snprintf(preprocess_error, sizeof(preprocess_error), "%s: malformed or oversized #include", path); return -1;
        }
        if (!find_include_path(path, name, quoted, resolved, sizeof(resolved))) {
            snprintf(preprocess_error, sizeof(preprocess_error), "%s: cannot find include '%s' (use -I DIR)", path, name); return -1;
        }
        if (!preprocess_file(resolved, output, depth + 1)) return -1;
        return source_buffer_append(output, "\n", 1) ? 1 : -1;
    }
    if (!strcmp(directive, "define")) {
        char name[TOKEN_TEXT]; size_t n = 0;
        const char *literal_start, *literal_end, *end, *number;
        int negative;
        unsigned int value;
        if (!ident_start((unsigned char)*p)) return 1;
        while (ident_part((unsigned char)*p) && n + 1 < sizeof(name)) name[n++] = *p++;
        name[n] = 0;
        if (*p == '(') return 1; /* function-like macro */
        p = skip_space(p);
        if (!*p || *p == '\n' || *p == '\r') return 1;
        literal_start = p; negative = *p == '-'; number = negative ? p + 1 : p;
        value = parse_integer_bits(number, &literal_end);
        if (literal_end == number) return 1;
        end = literal_end;
        while (*end == 'u' || *end == 'U' || *end == 'l' || *end == 'L') end++;
        end = skip_space(end);
        if (*end && *end != '\n' && *end != '\r' && strncmp(end, "//", 2)) return 1;
        (void)value;
        if (!source_buffer_append(output, "enum { ", 7) ||
            !source_buffer_append(output, name, strlen(name)) ||
            !source_buffer_append(output, " = ", 3) ||
            !source_buffer_append(output, literal_start, (size_t)(literal_end - literal_start)) ||
            !source_buffer_append(output, " };\n", 4)) return -1;
        return 1;
    }
    /* Include guards and other directives are ignored; files are included once. */
    return 1;
}
static int preprocess_file(const char *path, SourceBuffer *output, int depth) {
    FILE *file;
    long file_size;
    char *contents;
    size_t read_size, offset = 0;
    if (depth > MAX_INCLUDE_DEPTH) {
        snprintf(preprocess_error, sizeof(preprocess_error), "%s: include nesting exceeds %d", path, MAX_INCLUDE_DEPTH); return 0;
    }
    if (was_included(path)) return 1;
    if (included_file_count >= MAX_INCLUDE_FILES) {
        snprintf(preprocess_error, sizeof(preprocess_error), "too many included files (limit %d)", MAX_INCLUDE_FILES); return 0;
    }
    copy_text(included_files[included_file_count++], ECC_PATH_CAP, path);
    file = fopen(path, "rb");
    if (!file) { snprintf(preprocess_error, sizeof(preprocess_error), "cannot open '%s'", path); return 0; }
    if (fseek(file, 0, SEEK_END) != 0 || (file_size = ftell(file)) < 0 ||
        fseek(file, 0, SEEK_SET) != 0 || (unsigned long)file_size > ECC_SOURCE_LIMIT) {
        snprintf(preprocess_error, sizeof(preprocess_error), "cannot size '%s' or file exceeds %u bytes", path, ECC_SOURCE_LIMIT);
        fclose(file); return 0;
    }
    contents = (char *)malloc((size_t)file_size + 1);
    if (!contents) { snprintf(preprocess_error, sizeof(preprocess_error), "out of memory reading '%s'", path); fclose(file); return 0; }
    read_size = fread(contents, 1, (size_t)file_size, file); fclose(file);
    if (read_size != (size_t)file_size) { snprintf(preprocess_error, sizeof(preprocess_error), "failed reading '%s'", path); free(contents); return 0; }
    contents[read_size] = 0;
    while (offset < read_size) {
        size_t line_start = offset, line_length;
        int result;
        while (offset < read_size && contents[offset] != '\n') offset++;
        if (offset < read_size) offset++;
        line_length = offset - line_start;
        {
            char saved = contents[offset ? offset - 1 : offset];
            if (offset > line_start && saved == '\n') contents[offset - 1] = 0;
            result = process_directive(contents + line_start, path, output, depth);
            if (offset > line_start && saved == '\n') contents[offset - 1] = saved;
        }
        if (result < 0) { free(contents); return 0; }
        if (!result && !source_buffer_append(output, contents + line_start, line_length)) {
            snprintf(preprocess_error, sizeof(preprocess_error), "preprocessed source exceeds %u bytes", ECC_SOURCE_LIMIT);
            free(contents); return 0;
        }
    }
    free(contents); return 1;
}

static Token lex_token(void) {
    Token t; size_t i = 0; int c;
    memset(&t, 0, sizeof(t));
    for (;;) {
        c = ch_at(source_pos);
        if (c == '\n') { source_line++; source_pos++; continue; }
        if (c == ' ' || c == '\t' || c == '\r' || c == '\f') { source_pos++; continue; }
        if (c == '#') { while ((c = ch_at(source_pos)) && c != '\n') source_pos++; continue; }
        if (c == '/' && ch_at(source_pos + 1) == '/') { while ((c = ch_at(source_pos)) && c != '\n') source_pos++; continue; }
        if (c == '/' && ch_at(source_pos + 1) == '*') {
            source_pos += 2;
            while (ch_at(source_pos) && !(ch_at(source_pos) == '*' && ch_at(source_pos + 1) == '/')) {
                if (ch_at(source_pos) == '\n') source_line++;
                source_pos++;
            }
            if (!ch_at(source_pos)) set_error("unterminated block comment");
            else source_pos += 2;
            continue;
        }
        break;
    }
    t.line = source_line; c = ch_at(source_pos);
    if (!c) { t.kind = T_EOF; return t; }
    if (ident_start(c)) {
        t.kind = T_ID;
        while (ident_part(ch_at(source_pos))) {
            if (i + 1 < sizeof(t.text)) t.text[i++] = (char)ch_at(source_pos);
            source_pos++;
        }
        return t;
    }
    if (c >= '0' && c <= '9') {
        char number[128]; size_t n = 0;
        t.kind = T_NUM;
        while (ident_part(ch_at(source_pos))) {
            if (n + 1 < sizeof(number)) number[n++] = (char)ch_at(source_pos);
            source_pos++;
        }
        number[n] = 0; t.number = (long)(int)parse_integer_bits(number, NULL);
        copy_text(t.text, sizeof(t.text), number); return t;
    }
    if (c == '"' || c == '\'') {
        int quote = c; t.kind = quote == '"' ? T_STR : T_CHAR; source_pos++;
        while ((c = ch_at(source_pos)) && c != quote && c != '\n') {
            source_pos++;
            if (c == '\\') {
                c = ch_at(source_pos); if (!c) break; source_pos++;
                if (c == 'n') c = '\n'; else if (c == 'r') c = '\r'; else if (c == 't') c = '\t';
                else if (c == '0') c = 0; else if (c == '\\' || c == '\'' || c == '"') { }
                else if (c == 'x') {
                    int value = 0, digits = 0, d;
                    while ((d = ch_at(source_pos)) && digits < 2) {
                        if (d >= '0' && d <= '9') d -= '0';
                        else if (d >= 'a' && d <= 'f') d = d - 'a' + 10;
                        else if (d >= 'A' && d <= 'F') d = d - 'A' + 10;
                        else break;
                        value = value * 16 + d; source_pos++; digits++;
                    }
                    c = value;
                }
            }
            if (i + 1 < sizeof(t.text)) t.text[i++] = (char)c;
        }
        if (ch_at(source_pos) != quote) set_error("unterminated string or character literal");
        else source_pos++;
        if (t.kind == T_CHAR) { t.number = i ? (unsigned char)t.text[0] : 0; t.text[0] = 0; }
        return t;
    }
    t.kind = T_PUNCT;
    if (c == '.' && ch_at(source_pos + 1) == '.' && ch_at(source_pos + 2) == '.') {
        copy_text(t.text, sizeof(t.text), "..."); source_pos += 3; return t;
    }
    if ((c == '=' && ch_at(source_pos + 1) == '=') || (c == '!' && ch_at(source_pos + 1) == '=') ||
        (c == '<' && (ch_at(source_pos + 1) == '=' || ch_at(source_pos + 1) == '<')) ||
        (c == '>' && (ch_at(source_pos + 1) == '=' || ch_at(source_pos + 1) == '>')) ||
        (c == '&' && ch_at(source_pos + 1) == '&') || (c == '|' && ch_at(source_pos + 1) == '|') ||
        ((c == '+' || c == '-') && ch_at(source_pos + 1) == c)) {
        t.text[0] = (char)c; t.text[1] = (char)ch_at(source_pos + 1); source_pos += 2; return t;
    }
    t.text[0] = (char)c; source_pos++; return t;
}

static void advance(void) { tok = look; look = lex_token(); }
static int is(const char *text) { return strcmp(tok.text, text) == 0; }
static int accept(const char *text) { if (is(text)) { advance(); return 1; } return 0; }
static void expect(const char *text) {
    if (!accept(text)) { char msg[200]; snprintf(msg, sizeof(msg), "line %d: expected '%.40s', got '%.80s'", tok.line, text, tok.text); set_error(msg); }
}
static void emit_raw(const char *text, size_t n) {
    size_t needed = assembly_len + n + 1;
    if (needed > assembly_cap) {
        size_t cap = assembly_cap ? assembly_cap : 4096;
        while (cap < needed) cap *= 2;
        assembly = (char *)realloc(assembly, cap);
        if (!assembly) { assembly_cap = assembly_len = 0; set_error("out of memory while generating assembly"); return; }
        assembly_cap = cap;
    }
    memcpy(assembly + assembly_len, text, n); assembly_len += n; assembly[assembly_len] = 0;
}
static void emit(const char *text) { emit_raw(text, strlen(text)); }
static void emitf(const char *format, ...) {
    char temp[1024]; va_list ap; int n;
    va_start(ap, format); n = vsnprintf(temp, sizeof(temp), format, ap); va_end(ap);
    if (n < 0) { set_error("assembly formatting failed"); return; }
    if ((size_t)n < sizeof(temp)) emit_raw(temp, (size_t)n);
    else { char *large = (char *)malloc((size_t)n + 1); if (!large) { set_error("out of memory"); return; }
        va_start(ap, format); vsnprintf(large, (size_t)n + 1, format, ap); va_end(ap); emit_raw(large, (size_t)n); free(large); }
}
static int new_label(void) { return label_id++; }
static int is_typedef_name(const char *name) {
    int i;
    for (i = 0; i < typedef_count; ++i) if (!strcmp(typedef_names[i], name)) return 1;
    return 0;
}
static void add_typedef_name(const char *name) {
    if (!name[0] || is_typedef_name(name)) return;
    if (typedef_count >= MAX_VARS) { set_error("too many typedef names in translation unit"); return; }
    copy_text(typedef_names[typedef_count++], sizeof(typedef_names[0]), name);
}
static int type_start(void) {
    return is("void") || is("char") || is("short") || is("int") || is("long") || is("signed") ||
        is("unsigned") || is("const") || is("volatile") || is("static") || is("extern") || is("register") ||
        is("struct") || is("union") || is("enum") || (tok.kind == T_ID && is_typedef_name(tok.text));
}
static void parse_type(void) {
    int consumed = 0;
    while (is("const") || is("volatile") || is("static") || is("extern") || is("register") ||
           is("signed") || is("unsigned") || is("short") || is("long")) { advance(); consumed = 1; }
    if (is("void") || is("char") || is("int")) { advance(); consumed = 1; }
    else if (is("struct") || is("union") || is("enum")) {
        advance(); consumed = 1;
        if (tok.kind == T_ID) advance();
    } else if (tok.kind == T_ID && is_typedef_name(tok.text)) { advance(); consumed = 1; }
    if (!consumed) set_error("expected a C type (supported: void, char, int, and common modifiers)");
    while (accept("*")) { /* 32-bit data pointers share the integer representation. */ }
}
static int find_var(const char *name) {
    int i; for (i = var_count - 1; i >= 0; --i) if (!strcmp(vars[i].name, name)) return i; return -1;
}
static int find_global(const char *name) {
    int i; for (i = 0; i < global_count; ++i) if (!strcmp(globals[i].name, name)) return i; return -1;
}
static int find_constant(const char *name) {
    int i; for (i = 0; i < constant_count; ++i) if (!strcmp(constants[i].name, name)) return i; return -1;
}
static long signed32_negate(long value) { return (long)(int)(0u - (unsigned int)value); }
static int add_var(const char *name, int parameter, int param_index) {
    Variable *v;
    if (var_count >= MAX_VARS) { set_error("too many variables in one function"); return 0; }
    v = &vars[var_count++]; copy_text(v->name, sizeof(v->name), name);
    v->parameter = parameter; v->scope = current_scope;
    if (parameter) v->offset = 8 + param_index * 4;
    else { v->offset = -(++local_slots * 4); if (local_slots > max_slots) max_slots = local_slots; }
    return 1;
}
static void emit_load(const char *name) {
    int idx = find_var(name), g, c;
    if (idx >= 0) emitf("\tmovl %d(%%ebp), %%eax\n", vars[idx].offset);
    else if ((g = find_global(name)) >= 0) emitf("\tmovl %s, %%eax\n", globals[g].name);
    else if ((c = find_constant(name)) >= 0) emitf("\tmovl $%ld, %%eax\n", constants[c].value);
    else { char msg[200]; snprintf(msg, sizeof(msg), "line %d: undeclared variable '%.96s'", tok.line, name); set_error(msg); }
}
static void emit_store(const char *name) {
    int idx = find_var(name), g;
    if (idx >= 0) emitf("\tmovl %%eax, %d(%%ebp)\n", vars[idx].offset);
    else if ((g = find_global(name)) >= 0) emitf("\tmovl %%eax, %s\n", globals[g].name);
    else if (find_constant(name) >= 0) set_error("cannot assign to an enum or numeric #define constant");
    else { char msg[200]; snprintf(msg, sizeof(msg), "line %d: undeclared variable '%.96s'", tok.line, name); set_error(msg); }
}
static void emit_adjust(const char *name, int amount) {
    int idx = find_var(name), g;
    if (idx >= 0) emitf("\taddl $%d, %d(%%ebp)\n", amount, vars[idx].offset);
    else if ((g = find_global(name)) >= 0) emitf("\taddl $%d, %s\n", amount, globals[g].name);
    else if (find_constant(name) >= 0) set_error("cannot modify an enum or numeric #define constant");
    else { char msg[180]; snprintf(msg, sizeof(msg), "line %d: undeclared variable '%.96s'", tok.line, name); set_error(msg); }
}

static int precedence(void) {
    if (is("||")) return 1;
    if (is("&&")) return 2;
    if (is("==") || is("!=")) return 3;
    if (is("<") || is(">") || is("<=") || is(">=")) return 4;
    if (is("+") || is("-")) return 5;
    if (is("*") || is("/") || is("%")) return 6;
    return 0;
}
static void expression(void);
static void primary(void) {
    if (tok.kind == T_NUM || tok.kind == T_CHAR) { emitf("\tmovl $%ld, %%eax\n", tok.number); advance(); return; }
    if (tok.kind == T_STR) {
        int n; if (string_count >= MAX_STRINGS) { set_error("too many string literals"); return; }
        n = string_count++; strings[n].length = (int)strlen(tok.text); strings[n].label = n;
        memcpy(strings[n].bytes, tok.text, (size_t)strings[n].length + 1);
        emitf("\tmovl $.LECCSTR%d, %%eax\n", n); advance(); return;
    }
    if (accept("(")) { expression(); expect(")"); return; }
    if (tok.kind == T_ID) {
        char name[TOKEN_TEXT]; copy_text(name, sizeof(name), tok.text);
        if (!strcmp(look.text, "++") || !strcmp(look.text, "--")) {
            int amount = !strcmp(look.text, "++") ? 1 : -1;
            advance(); advance(); emit_load(name); emit_adjust(name, amount); return;
        }
        advance();
        if (accept("(")) {
            int count = 0, base, i;
            if (local_slots + MAX_ARGS >= MAX_VARS) { set_error("too many call temporaries"); return; }
            base = local_slots + call_temp_depth;
            if (!is(")")) {
                do {
                    if (count >= MAX_ARGS) { set_error("function calls are limited to 32 arguments"); break; }
                    expression();
                    emitf("\tmovl %%eax, %d(%%ebp)\n", -(base + count + 1) * 4);
                    count++; call_temp_depth++;
                    if (local_slots + call_temp_depth > max_slots) max_slots = local_slots + call_temp_depth;
                } while (accept(","));
            }
            expect(")");
            for (i = count - 1; i >= 0; --i) { emitf("\tmovl %d(%%ebp), %%eax\n\tpushl %%eax\n", -(base + i + 1) * 4); }
            emitf("\tcall %s\n", name);
            if (count) emitf("\taddl $%d, %%esp\n", count * 4);
            call_temp_depth -= count;
            return;
        }
        emit_load(name); return;
    }
    { char msg[180]; snprintf(msg, sizeof(msg), "line %d: expected an expression, got '%.100s'", tok.line, tok.text); set_error(msg); }
}
static void unary(void) {
    if (accept("-")) { unary(); emit("\tnegl %eax\n"); return; }
    if (accept("!")) { unary(); emit("\ttestl %eax, %eax\n\tsete %al\n\tmovzbl %al, %eax\n"); return; }
    if (accept("~")) { unary(); emit("\tnotl %eax\n"); return; }
    if (accept("+")) { unary(); return; }
    if (accept("*")) { unary(); emit("\tmovl (%eax), %eax\n"); return; }
    if (accept("&")) {
        if (tok.kind != T_ID) { set_error("address-of currently requires a variable name"); return; }
        { char name[TOKEN_TEXT]; int idx, g; copy_text(name, sizeof(name), tok.text); advance();
          idx = find_var(name); g = find_global(name);
          if (idx >= 0) emitf("\tleal %d(%%ebp), %%eax\n", vars[idx].offset);
          else if (g >= 0) emitf("\tmovl $%s, %%eax\n", globals[g].name);
          else set_error("address-of refers to an undeclared variable"); }
        return;
    }
    if (is("++") || is("--")) {
        int amount = is("++") ? 1 : -1; char name[TOKEN_TEXT];
        advance(); if (tok.kind != T_ID) { set_error("prefix increment/decrement requires a variable"); return; }
        copy_text(name, sizeof(name), tok.text); advance(); emit_load(name); emit_adjust(name, amount); emit_load(name); return;
    }
    primary();
}
static void binary(int min_prec) {
    unary();
    for (;;) {
        int prec = precedence(), done_label;
        char oper[3];
        if (prec < min_prec) break;
        copy_text(oper, sizeof(oper), tok.text); advance();
        if (!strcmp(oper, "&&")) {
            done_label = new_label(); emit("\ttestl %eax, %eax\n"); emitf("\tje .LECCL%d\n", done_label);
            binary(prec + 1); emit("\ttestl %eax, %eax\n\tsetne %al\n\tmovzbl %al, %eax\n");
            emitf("\tjmp .LECCL%d_end\n.LECCL%d:\n\txorl %%eax, %%eax\n.LECCL%d_end:\n", done_label, done_label, done_label); continue;
        }
        if (!strcmp(oper, "||")) {
            done_label = new_label(); emit("\ttestl %eax, %eax\n"); emitf("\tjne .LECCL%d\n", done_label);
            binary(prec + 1); emit("\ttestl %eax, %eax\n\tsetne %al\n\tmovzbl %al, %eax\n");
            emitf("\tjmp .LECCL%d_end\n.LECCL%d:\n\tmovl $1, %%eax\n.LECCL%d_end:\n", done_label, done_label, done_label); continue;
        }
        emit("\tpushl %eax\n"); binary(prec + 1); emit("\tmovl %eax, %ecx\n\tpopl %eax\n");
        if (!strcmp(oper, "+")) emit("\taddl %ecx, %eax\n");
        else if (!strcmp(oper, "-")) emit("\tsubl %ecx, %eax\n");
        else if (!strcmp(oper, "*")) emit("\timull %ecx, %eax\n");
        else if (!strcmp(oper, "/") || !strcmp(oper, "%")) {
            emit("\tcltd\n\tidivl %ecx\n"); if (!strcmp(oper, "%")) emit("\tmovl %edx, %eax\n");
        } else {
            emit("\tcmpl %ecx, %eax\n");
            if (!strcmp(oper, "==")) emit("\tsete %al\n"); else if (!strcmp(oper, "!=")) emit("\tsetne %al\n");
            else if (!strcmp(oper, "<")) emit("\tsetl %al\n"); else if (!strcmp(oper, ">")) emit("\tsetg %al\n");
            else if (!strcmp(oper, "<=")) emit("\tsetle %al\n"); else emit("\tsetge %al\n");
            emit("\tmovzbl %al, %eax\n");
        }
    }
}
static void expression(void) {
    if (tok.kind == T_ID && !strcmp(look.text, "=")) {
        char name[TOKEN_TEXT]; copy_text(name, sizeof(name), tok.text);
        advance(); expect("="); expression(); emit_store(name); return;
    }
    binary(1);
}
static int declaration(void) {
    char name[TOKEN_TEXT];
    if (!type_start()) return 0;
    parse_type();
    if (tok.kind != T_ID) { set_error("expected a variable name after type"); return 1; }
    copy_text(name, sizeof(name), tok.text); advance();
    if (find_var(name) >= 0 && vars[find_var(name)].scope == current_scope) set_error("duplicate variable in this scope");
    add_var(name, 0, 0);
    if (accept("=")) { expression(); emit_store(name); }
    expect(";"); return 1;
}
static void typedef_declaration(void) {
    char alias[TOKEN_TEXT] = "";
    int brace_depth = 0;
    advance();
    while (tok.kind != T_EOF && !failed) {
        if (tok.kind == T_ID) copy_text(alias, sizeof(alias), tok.text);
        if (is("{")) brace_depth++;
        else if (is("}")) { if (brace_depth) brace_depth--; }
        else if (is(";") && brace_depth == 0) {
            advance(); add_typedef_name(alias); return;
        }
        advance();
    }
    set_error("unterminated typedef declaration");
}
static void add_constant(const char *name, long value) {
    if (find_global(name) >= 0 || find_constant(name) >= 0) {
        set_error("duplicate enumerator or numeric macro name"); return;
    }
    if (constant_count >= MAX_VARS) { set_error("too many global constants"); return; }
    copy_text(constants[constant_count].name, sizeof(constants[constant_count].name), name);
    constants[constant_count++].value = value;
}
static void enum_declaration(void) {
    long next_value = 0;
    advance(); /* enum */
    if (tok.kind == T_ID) advance(); /* optional tag */
    if (!accept("{")) {
        while (tok.kind != T_EOF && !accept(";")) advance();
        return;
    }
    while (tok.kind != T_EOF && !is("}") && !failed) {
        char name[TOKEN_TEXT];
        long value = next_value;
        if (tok.kind != T_ID) { set_error("expected an enumerator name"); break; }
        copy_text(name, sizeof(name), tok.text); advance();
        if (accept("=")) {
            int negative = accept("-");
            if (tok.kind == T_NUM || tok.kind == T_CHAR) {
                value = negative ? signed32_negate(tok.number) : tok.number; advance();
            } else if (tok.kind == T_ID && find_constant(tok.text) >= 0) {
                long previous = constants[find_constant(tok.text)].value;
                value = negative ? signed32_negate(previous) : previous; advance();
            } else { set_error("enum values must be integer constants or earlier enumerators"); break; }
        }
        add_constant(name, value); next_value = value + 1;
        if (accept(",")) continue;
        if (!is("}")) { set_error("expected ',' or '}' in enum declaration"); break; }
    }
    expect("}");
    if (tok.kind == T_ID) advance(); /* optional enum object name */
    expect(";");
}
static void statement(void);
static void block(void) {
    int saved_vars = var_count; current_scope++; expect("{");
    while (tok.kind != T_EOF && !is("}")) statement();
    expect("}"); var_count = saved_vars; current_scope--;
}
static void condition_jump_false(int label) { emit("\ttestl %eax, %eax\n"); emitf("\tje .LECCL%d\n", label); }
static void statement(void) {
    if (failed) return;
    if (is("{")) { block(); return; }
    if (accept(";")) return;
    if (accept("return")) {
        if (!is(";")) expression(); else emit("\txorl %eax, %eax\n");
        expect(";"); emit("\tmovl %ebp, %esp\n\tpopl %ebp\n\tret\n"); return;
    }
    if (accept("if")) {
        int otherwise = new_label(), done = new_label(); expect("("); expression(); expect(")"); condition_jump_false(otherwise);
        statement(); if (accept("else")) { emitf("\tjmp .LECCL%d\n.LECCL%d:\n", done, otherwise); statement(); emitf(".LECCL%d:\n", done); }
        else emitf(".LECCL%d:\n", otherwise);
        return;
    }
    if (accept("while")) {
        int begin = new_label(), end = new_label(); expect("("); emitf(".LECCL%d:\n", begin); expression(); expect(")"); condition_jump_false(end);
        if (loop_depth >= MAX_LOOPS) set_error("loop nesting limit exceeded"); else { loop_break[loop_depth] = end; loop_continue[loop_depth++] = begin; statement(); loop_depth--; }
        emitf("\tjmp .LECCL%d\n.LECCL%d:\n", begin, end); return;
    }
    if (accept("for")) {
        int begin = new_label(), update = new_label(), end = new_label(); size_t mark; char *inc = NULL; size_t inc_len = 0;
        expect("("); if (!is(";")) { if (!declaration()) { expression(); expect(";"); } } else advance();
        emitf(".LECCL%d:\n", begin);
        if (!is(";")) { expression(); condition_jump_false(end); } else emit("\tmovl $1, %eax\n"); expect(";");
        mark = assembly_len;
        if (!is(")")) { expression(); emit("\t# for-loop increment\n"); }
        inc_len = assembly_len - mark;
        if (inc_len) { inc = (char *)malloc(inc_len); if (!inc) set_error("out of memory"); else memcpy(inc, assembly + mark, inc_len); }
        assembly_len = mark; assembly[assembly_len] = 0; expect(")");
        if (loop_depth >= MAX_LOOPS) set_error("loop nesting limit exceeded"); else { loop_break[loop_depth] = end; loop_continue[loop_depth++] = update; statement(); loop_depth--; }
        emitf(".LECCL%d:\n", update); if (inc && inc_len) emit_raw(inc, inc_len); free(inc);
        emitf("\tjmp .LECCL%d\n.LECCL%d:\n", begin, end); return;
    }
    if (accept("break")) { expect(";"); if (!loop_depth) set_error("break used outside a loop"); else emitf("\tjmp .LECCL%d\n", loop_break[loop_depth - 1]); return; }
    if (accept("continue")) { expect(";"); if (!loop_depth) set_error("continue used outside a loop"); else emitf("\tjmp .LECCL%d\n", loop_continue[loop_depth - 1]); return; }
    if (declaration()) return;
    expression(); expect(";");
}

static void function(void) {
    char name[TOKEN_TEXT]; int params = 0, is_prototype;
    copy_text(name, sizeof(name), tok.text); advance(); expect("(");
    var_count = local_slots = max_slots = current_scope = loop_depth = call_temp_depth = 0;
    if (!is(")")) {
        if (is("void") && !strcmp(look.text, ")")) advance();
        else do {
            if (accept("...")) break;
            if (params >= MAX_PARAMS) { set_error("functions are limited to 32 parameters"); break; }
            parse_type();
            if (tok.kind == T_ID) { add_var(tok.text, 1, params); advance(); }
            else if (tok.kind != T_PUNCT || !is(",")) { /* unnamed prototype parameter */ }
            params++;
        } while (accept(","));
    }
    expect(")"); is_prototype = accept(";");
    if (is_prototype) { var_count = 0; return; }
    emit("\t.text\n\t.globl "); emit(name); emit("\n"); emit(name); emit(":\n\tpushl %ebp\n\tmovl %esp, %ebp\n");
    {
        size_t patch; emit("\tsubl $0, %esp\n"); patch = assembly_len - strlen(", %esp\n") - 1;
        block();
        emit("\txorl %eax, %eax\n\tmovl %ebp, %esp\n\tpopl %ebp\n\tret\n");
        {
            char frame[32]; size_t old_len = 1, new_len;
            snprintf(frame, sizeof(frame), "%d", max_slots * 4); new_len = strlen(frame);
            if (new_len > old_len) {
                size_t tail = assembly_len - (patch + old_len);
                char *grown = (char *)realloc(assembly, assembly_len + new_len - old_len + 1);
                if (!grown) set_error("out of memory patching function frame");
                else { assembly = grown; assembly_cap = assembly_len + new_len - old_len + 1;
                    memmove(assembly + patch + new_len, assembly + patch + old_len, tail + 1);
                    assembly_len += new_len - old_len; }
            } else if (new_len < old_len) {
                size_t tail = assembly_len - (patch + old_len);
                memmove(assembly + patch + new_len, assembly + patch + old_len, tail + 1);
                assembly_len -= old_len - new_len;
            }
            memcpy(assembly + patch, frame, new_len);
        }
    }
}
static void top_level(void) {
    while (tok.kind != T_EOF && !failed) {
        if (accept(";")) continue;
        if (is("typedef")) { typedef_declaration(); continue; }
        if (is("enum")) { enum_declaration(); continue; }
        if (!type_start()) { char msg[180]; snprintf(msg, sizeof(msg), "line %d: expected top-level function or variable declaration", tok.line); set_error(msg); break; }
        parse_type();
        if (tok.kind != T_ID) { set_error("expected a top-level identifier"); break; }
        if (!strcmp(look.text, "(")) { function(); continue; }
        if (global_count >= MAX_VARS) { set_error("too many global variables"); break; }
        if (find_constant(tok.text) >= 0) { set_error("global variable conflicts with an enum or numeric #define constant"); break; }
        copy_text(globals[global_count].name, sizeof(globals[global_count].name), tok.text); advance();
        globals[global_count].initialized = 0; globals[global_count].value = 0;
        if (accept("=")) {
            int neg = accept("-");
            if (tok.kind == T_NUM || tok.kind == T_CHAR) {
                globals[global_count].value = neg ? signed32_negate(tok.number) : tok.number;
                globals[global_count].initialized = 1; advance();
            } else if (tok.kind == T_ID && find_constant(tok.text) >= 0) {
                long value = constants[find_constant(tok.text)].value;
                globals[global_count].value = neg ? signed32_negate(value) : value;
                globals[global_count].initialized = 1; advance();
            } else set_error("global initializer must be an integer constant");
        }
        expect(";"); global_count++;
    }
}
static int read_file(const char *path) {
    SourceBuffer expanded;
    memset(&expanded, 0, sizeof(expanded));
    if (!preprocess_file(path, &expanded, 0)) {
        fprintf(stderr, "ecc: %s\n", preprocess_error[0] ? preprocess_error : "source preprocessing failed");
        free(expanded.data); return 0;
    }
    source = expanded.data; source_len = expanded.length; source_pos = 0; source_line = 1;
    return 1;
}
static void write_assembly(FILE *f) {
    int i, j;
    fputs("\t.file \"ecc-output.s\"\n", f);
    if (global_count) {
        for (i = 0; i < global_count; ++i) {
            fputs(globals[i].initialized ? "\t.data\n" : "\t.bss\n", f);
            fprintf(f, "\t.globl %s\n\t.align 4\n%s:\n", globals[i].name, globals[i].name);
            if (globals[i].initialized) fprintf(f, "\t.long %ld\n", globals[i].value); else fputs("\t.zero 4\n", f);
        }
    }
    if (string_count) {
        fputs("\t.section .rodata\n", f);
        for (i = 0; i < string_count; ++i) {
            fprintf(f, ".LECCSTR%d:\n\t.byte ", strings[i].label);
            for (j = 0; j < strings[i].length; ++j) fprintf(f, "%s%d", j ? "," : "", (unsigned char)strings[i].bytes[j]);
            fprintf(f, "%s0\n", strings[i].length ? "," : "");
        }
    }
    if (assembly_len) fwrite(assembly, 1, assembly_len, f);
    fputs("\t.section .note.GNU-stack,\"\",@progbits\n", f);
}
static int append_text(char *buffer, size_t capacity, size_t *length, const char *format, ...) {
    va_list ap; int written;
    if (*length >= capacity) return 0;
    va_start(ap, format); written = vsnprintf(buffer + *length, capacity - *length, format, ap); va_end(ap);
    if (written < 0 || (size_t)written >= capacity - *length) return 0;
    *length += (size_t)written; return 1;
}
static char *build_complete_assembly(size_t *length) {
    size_t capacity = assembly_len + 128, used = 0; int i, j; char *full;
    for (i = 0; i < global_count; ++i) capacity += strlen(globals[i].name) * 2 + 128;
    for (i = 0; i < string_count; ++i) capacity += (size_t)strings[i].length * 5 + 64;
    full = (char *)malloc(capacity); if (!full) return NULL;
    if (!append_text(full, capacity, &used, "\t.file \"ecc-output.s\"\n")) { free(full); return NULL; }
    for (i = 0; i < global_count; ++i) {
        if (!append_text(full, capacity, &used, "%s\t.globl %s\n\t.align 4\n%s:\n",
                globals[i].initialized ? "\t.data\n" : "\t.bss\n", globals[i].name, globals[i].name) ||
            !append_text(full, capacity, &used, globals[i].initialized ? "\t.long %ld\n" : "\t.zero 4\n", globals[i].value)) {
            free(full); return NULL;
        }
    }
    if (string_count && !append_text(full, capacity, &used, "\t.section .rodata\n")) { free(full); return NULL; }
    for (i = 0; i < string_count; ++i) {
        if (!append_text(full, capacity, &used, ".LECCSTR%d:\n\t.byte ", strings[i].label)) { free(full); return NULL; }
        for (j = 0; j < strings[i].length; ++j) {
            if (!append_text(full, capacity, &used, "%s%u", j ? "," : "", (unsigned char)strings[i].bytes[j])) { free(full); return NULL; }
        }
        if (!append_text(full, capacity, &used, "%s0\n", strings[i].length ? "," : "")) { free(full); return NULL; }
    }
    if (assembly_len + used >= capacity) { free(full); return NULL; }
    memcpy(full + used, assembly, assembly_len); used += assembly_len; full[used] = 0; *length = used;
    return full;
}
static void usage(void) {
    fputs("Eclipse C Compiler (ECC) 0.1\n"
          "Usage: ecc [-I DIR]... [-target linux-i386|merlin-i386] -ffreestanding -o output.s input.c\n"
          "Supports includes, numeric #define constants, enums, typedef names, and function prototypes.\n", stderr);
}
int main(int argc, char **argv) {
    const char *input = NULL, *output = NULL; int i; (void)out;
    for (i = 1; i < argc; ++i) {
        if (!strcmp(argv[i], "-o") && i + 1 < argc) output = argv[++i];
        else if (!strcmp(argv[i], "-I") && i + 1 < argc) {
            const char *directory = argv[++i];
            if (include_dir_count >= MAX_INCLUDE_DIRS || strlen(directory) >= ECC_PATH_CAP) {
                fprintf(stderr, "ecc: too many or oversized include directories\n"); return 2;
            }
            copy_text(include_dirs[include_dir_count++], ECC_PATH_CAP, directory);
        } else if (!strncmp(argv[i], "-I", 2) && argv[i][2]) {
            const char *directory = argv[i] + 2;
            if (include_dir_count >= MAX_INCLUDE_DIRS || strlen(directory) >= ECC_PATH_CAP) {
                fprintf(stderr, "ecc: too many or oversized include directories\n"); return 2;
            }
            copy_text(include_dirs[include_dir_count++], ECC_PATH_CAP, directory);
        }
        else if (!strcmp(argv[i], "-target") && i + 1 < argc) {
            const char *target = argv[++i];
            if (strcmp(target, "linux-i386") && strcmp(target, "merlin-i386")) { fprintf(stderr, "ecc: unsupported target '%s'\n", target); return 2; }
            target_merlin = !strcmp(target, "merlin-i386");
        } else if (!strcmp(argv[i], "-ffreestanding")) { /* Accepted: ECC emits no implicit startup or runtime. */ }
        else if (!strcmp(argv[i], "--help") || !strcmp(argv[i], "-h")) { usage(); return 0; }
        else if (argv[i][0] == '-') { fprintf(stderr, "ecc: unknown option '%s'\n", argv[i]); usage(); return 2; }
        else if (!input) input = argv[i]; else { fprintf(stderr, "ecc: multiple input files are not supported yet\n"); return 2; }
    }
    if (!input || !output) { usage(); return 2; }
    if (!read_file(input)) return 1;
    tok = lex_token(); look = lex_token();
    emit("\t.code32\n"); top_level();
    if (failed) { fprintf(stderr, "ecc:%d: %s\n", tok.line, error_message); return 1; }
    if (target_merlin && strlen(output) >= 3 && !strcmp(output + strlen(output) - 3, ".xf")) {
        char pack_error[256]; size_t full_len; char *full = build_complete_assembly(&full_len); (void)full_len;
        if (!full) { fprintf(stderr, "ecc: out of memory assembling Merlin image source\n"); return 1; }
        if (!ecc_write_merlin_xf(full, output, pack_error, sizeof(pack_error))) {
            free(full); fprintf(stderr, "ecc: Merlin executable generation failed: %s\n", pack_error); return 1;
        }
        free(full);
    } else {
        out = fopen(output, "wb"); if (!out) { fprintf(stderr, "ecc: cannot open output '%s'\n", output); return 1; }
        write_assembly(out); if (fclose(out) != 0) { fprintf(stderr, "ecc: failed writing output '%s'\n", output); return 1; }
    }
    return 0;
}
