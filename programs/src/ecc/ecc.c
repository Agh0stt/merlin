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
#define MAX_MACROS 512
#define MAX_MACRO_NAME 128
#define MAX_MACRO_VALUE 1024
#define MAX_MACRO_PARAMS 32
#define MAX_MACRO_TOKENS 65536
#define MAX_MACRO_EXPANSION_DEPTH 32
#define MAX_CONDITIONAL_DEPTH 64
#define ECC_DIRECTIVE_LIMIT 8192
#define ECC_PATH_CAP 512
#define ECC_SOURCE_LIMIT (4u * 1024u * 1024u)

typedef enum { T_EOF, T_ID, T_NUM, T_STR, T_CHAR, T_PUNCT } TokenKind;
typedef struct { TokenKind kind; char text[TOKEN_TEXT]; int line; long number; } Token;
typedef struct { char name[TOKEN_TEXT]; int offset; int parameter; int scope; } Variable;
typedef struct { char name[TOKEN_TEXT]; long value; int initialized; } Global;
typedef struct { char name[TOKEN_TEXT]; long value; } Constant;
typedef struct { char bytes[TOKEN_TEXT]; int length; int label; } StringLiteral;
typedef struct { char *data; size_t length; size_t capacity; } SourceBuffer;
typedef struct {
    char name[MAX_MACRO_NAME];
    char value[MAX_MACRO_VALUE];
    int function_like;
    int expanding;
    int parameter_count;
    int variadic;
    char parameters[MAX_MACRO_PARAMS][MAX_MACRO_NAME];
} Macro;
typedef struct {
    int parent_active;
    int branch_taken;
    int active;
    int else_seen;
} ConditionalFrame;
typedef struct {
    char *text;
    size_t length;
    int leading_space;
    int kind;
    int placemarker;
} MacroToken;
typedef struct {
    MacroToken *items;
    size_t count;
    size_t capacity;
} MacroTokenVector;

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
static Macro *macros;
static int macro_count;
static int macro_capacity;
static ConditionalFrame conditional_stack[MAX_CONDITIONAL_DEPTH];
static int conditional_depth;
static int preprocessor_in_block_comment;
static char typedef_names[MAX_VARS][TOKEN_TEXT];
static int typedef_count;
static char preprocess_error[256];
static char macro_expansion_error[160];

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
static int macro_index(const char *name) {
    int i;
    for (i = 0; i < macro_count; ++i)
        if (!strcmp(macros[i].name, name)) return i;
    return -1;
}
static int macro_is_defined(const char *name) { return macro_index(name) >= 0; }
static void release_macros(void) {
    free(macros); macros = NULL; macro_count = 0; macro_capacity = 0;
}
static int define_macro(const Macro *definition, const char *path, int line) {
    int index = macro_index(definition->name);
    if (index < 0) {
        if (macro_count >= MAX_MACROS) {
            snprintf(preprocess_error, sizeof(preprocess_error),
                "%s:%d: macro table full (limit %d)", path, line, MAX_MACROS);
            return 0;
        }
        if (macro_count == macro_capacity) {
            int new_capacity = macro_capacity ? macro_capacity * 2 : 32;
            Macro *grown;
            if (new_capacity > MAX_MACROS) new_capacity = MAX_MACROS;
            grown = (Macro *)realloc(macros, (size_t)new_capacity * sizeof(Macro));
            if (!grown) {
                snprintf(preprocess_error, sizeof(preprocess_error),
                    "%s:%d: out of memory growing macro table", path, line);
                return 0;
            }
            macros = grown; macro_capacity = new_capacity;
        }
        index = macro_count++;
        memset(&macros[index], 0, sizeof(macros[index]));
    }
    macros[index] = *definition;
    macros[index].expanding = 0;
    return 1;
}
static void undefine_macro(const char *name) {
    int index = macro_index(name);
    if (index >= 0) {
        macro_count--;
        if (index != macro_count) macros[index] = macros[macro_count];
    }
}
static int current_branch_active(void) {
    return conditional_depth ? conditional_stack[conditional_depth - 1].active : 1;
}
static void preprocess_error_at(const char *path, int line, const char *message) {
    snprintf(preprocess_error, sizeof(preprocess_error), "%s:%d: %s", path, line, message);
}
static int buffer_append_char(SourceBuffer *buffer, char c) {
    return source_buffer_append(buffer, &c, 1);
}
static int append_spaces(const char **cursor, SourceBuffer *output) {
    const char *p = *cursor;
    while (*p == ' ' || *p == '\t' || *p == '\r') {
        if (!buffer_append_char(output, *p++)) return 0;
    }
    *cursor = p;
    return 1;
}
static int expand_macro_text(const char *text, SourceBuffer *output,
                             int depth, int preserve_defined);
static void set_macro_expansion_error(const char *message) {
    if (!macro_expansion_error[0])
        copy_text(macro_expansion_error, sizeof(macro_expansion_error), message);
}
static int macro_parameter_index(const Macro *macro, const char *name) {
    int i;
    for (i = 0; i < macro->parameter_count; ++i)
        if (!strcmp(macro->parameters[i], name)) return i;
    return -1;
}
static int macro_store_argument(char **arguments, int *count,
                                const char *start, size_t length) {
    char *copy;
    if (*count >= MAX_ARGS) {
        set_macro_expansion_error("function-like macro has too many arguments"); return 0;
    }
    if (length > ECC_SOURCE_LIMIT) {
        set_macro_expansion_error("function-like macro argument is too large"); return 0;
    }
    copy = (char *)malloc(length + 1);
    if (!copy) { set_macro_expansion_error("out of memory reading macro arguments"); return 0; }
    memcpy(copy, start, length); copy[length] = 0;
    arguments[(*count)++] = copy;
    return 1;
}
static int macro_invocation_arguments(const char **cursor, char **arguments,
                                      int *argument_count) {
    const char *p = *cursor, *argument_start;
    int nesting = 0, count = 0; char quote = 0;
    while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\f') p++;
    while (p[0] == '/' && p[1] == '*') {
        p += 2;
        while (*p && !(p[0] == '*' && p[1] == '/')) p++;
        if (!*p) return 0;
        p += 2;
        while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\f') p++;
    }
    if (*p != '(') return 0;
    p++; argument_start = p;
    while (*p) {
        if (quote) {
            if (*p == '\\' && p[1]) p += 2;
            else { if (*p == quote) quote = 0; p++; }
            continue;
        }
        if (p[0] == '/' && p[1] == '*') {
            p += 2;
            while (*p && !(p[0] == '*' && p[1] == '/')) p++;
            if (!*p) break;
            p += 2; continue;
        }
        if (p[0] == '/' && p[1] == '/') {
            set_macro_expansion_error("function-like macro call is missing a closing ')' before end of line");
            return -1;
        }
        if (*p == '"' || *p == '\'') { quote = *p++; continue; }
        if (*p == '(') { nesting++; p++; continue; }
        if (*p == ')') {
            if (nesting) { nesting--; p++; continue; }
            if (count || p != argument_start) {
                if (!macro_store_argument(arguments, &count, argument_start,
                                          (size_t)(p - argument_start))) return -1;
            }
            *cursor = p + 1; *argument_count = count; return 1;
        }
        if (*p == ',' && !nesting) {
            if (!macro_store_argument(arguments, &count, argument_start,
                                      (size_t)(p - argument_start))) return -1;
            argument_start = ++p; continue;
        }
        p++;
    }
    set_macro_expansion_error("unterminated function-like macro call (continued calls require backslash-newline)");
    return -1;
}
static void free_macro_arguments(char **arguments, int count) {
    int i;
    for (i = 0; i < count; ++i) { free(arguments[i]); arguments[i] = NULL; }
}
enum { MACRO_TOKEN_NORMAL, MACRO_TOKEN_IDENTIFIER, MACRO_TOKEN_PLACEMARKER };
static void macro_tokens_destroy(MacroTokenVector *tokens) {
    size_t i;
    for (i = 0; i < tokens->count; ++i) free(tokens->items[i].text);
    free(tokens->items); memset(tokens, 0, sizeof(*tokens));
}
static int macro_tokens_push(MacroTokenVector *tokens, const char *text,
                             size_t length, int leading_space, int kind) {
    MacroToken *grown; size_t capacity;
    if (tokens->count >= MAX_MACRO_TOKENS) {
        set_macro_expansion_error("macro replacement exceeds token limit"); return 0;
    }
    if (tokens->count == tokens->capacity) {
        capacity = tokens->capacity ? tokens->capacity * 2 : 32;
        if (capacity > MAX_MACRO_TOKENS) capacity = MAX_MACRO_TOKENS;
        grown = (MacroToken *)realloc(tokens->items, capacity * sizeof(MacroToken));
        if (!grown) { set_macro_expansion_error("out of memory tokenizing macro replacement"); return 0; }
        tokens->items = grown; tokens->capacity = capacity;
    }
    memset(&tokens->items[tokens->count], 0, sizeof(tokens->items[tokens->count]));
    if (kind != MACRO_TOKEN_PLACEMARKER) {
        tokens->items[tokens->count].text = (char *)malloc(length + 1);
        if (!tokens->items[tokens->count].text) {
            set_macro_expansion_error("out of memory tokenizing macro replacement"); return 0;
        }
        memcpy(tokens->items[tokens->count].text, text, length);
        tokens->items[tokens->count].text[length] = 0;
    }
    tokens->items[tokens->count].length = length;
    tokens->items[tokens->count].leading_space = leading_space;
    tokens->items[tokens->count].kind = kind;
    tokens->items[tokens->count].placemarker = kind == MACRO_TOKEN_PLACEMARKER;
    tokens->count++;
    return 1;
}
static int macro_tokens_lex(const char *text, MacroTokenVector *tokens) {
    const char *p = text;
    while (*p) {
        const char *start; size_t length; int leading_space = 0, kind;
        for (;;) {
            while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n' || *p == '\f' || *p == '\v') {
                leading_space = 1; p++;
            }
            if (p[0] == '/' && p[1] == '/') { while (*p) p++; break; }
            if (p[0] == '/' && p[1] == '*') {
                leading_space = 1; p += 2;
                while (*p && !(p[0] == '*' && p[1] == '/')) p++;
                if (!*p) { set_macro_expansion_error("unterminated comment in macro argument"); return 0; }
                p += 2; continue;
            }
            break;
        }
        if (!*p) break;
        start = p;
        if (ident_start((unsigned char)*p)) {
            kind = MACRO_TOKEN_IDENTIFIER; p++;
            while (ident_part((unsigned char)*p)) p++;
        } else if ((*p >= '0' && *p <= '9') || (*p == '.' && p[1] >= '0' && p[1] <= '9')) {
            kind = MACRO_TOKEN_NORMAL; p++;
            for (;;) {
                char previous = p[-1];
                if (ident_part((unsigned char)*p) || *p == '.') p++;
                else if ((*p == '+' || *p == '-') &&
                         (previous == 'e' || previous == 'E' || previous == 'p' || previous == 'P')) p++;
                else break;
            }
        } else if (*p == '"' || *p == '\'') {
            char quote = *p++; int closed = 0; kind = MACRO_TOKEN_NORMAL;
            while (*p) {
                if (*p == '\\' && p[1]) p += 2;
                else if (*p++ == quote) { closed = 1; break; }
            }
            if (!closed) { set_macro_expansion_error("unterminated literal in macro replacement"); return 0; }
        } else {
            static const char *operators[] = {
                "%:%:", ">>=", "<<=", "...", "##", "->", "++", "--", "<<", ">>",
                "<=", ">=", "==", "!=", "&&", "||", "*=", "/=", "%=", "+=", "-=",
                "&=", "^=", "|=", "<:", ":>", "<%", "%>", "%:", NULL
            };
            int i; length = 1; kind = MACRO_TOKEN_NORMAL;
            for (i = 0; operators[i]; ++i) {
                size_t op_length = strlen(operators[i]);
                if (!strncmp(p, operators[i], op_length)) { length = op_length; break; }
            }
            p += length;
        }
        length = (size_t)(p - start);
        if (!macro_tokens_push(tokens, start, length, leading_space, kind)) return 0;
    }
    return 1;
}
static int macro_tokens_append(MacroTokenVector *destination,
                               const MacroTokenVector *source,
                               int first_leading_space) {
    size_t i;
    for (i = 0; i < source->count; ++i) {
        const MacroToken *token = &source->items[i];
        int leading = i ? token->leading_space : first_leading_space;
        int kind = token->placemarker ? MACRO_TOKEN_PLACEMARKER :
            (token->kind == MACRO_TOKEN_IDENTIFIER ? MACRO_TOKEN_IDENTIFIER : MACRO_TOKEN_NORMAL);
        if (!macro_tokens_push(destination, token->text ? token->text : "",
                               token->length, leading, kind)) return 0;
    }
    return 1;
}
static int macro_tokens_single_token(const char *text) {
    MacroTokenVector tokens; int valid;
    memset(&tokens, 0, sizeof(tokens));
    valid = macro_tokens_lex(text, &tokens) && tokens.count == 1 &&
        !tokens.items[0].leading_space && tokens.items[0].length == strlen(text);
    macro_tokens_destroy(&tokens);
    return valid;
}
static int macro_tokens_paste_last(MacroTokenVector *destination,
                                   const MacroToken *right) {
    MacroToken *left; char *combined;
    if (!destination->count) {
        set_macro_expansion_error("## has no left preprocessing token"); return 0;
    }
    left = &destination->items[destination->count - 1];
    if (left->placemarker && right->placemarker) return 1;
    if (left->placemarker) {
        free(left->text); left->text = NULL;
        if (right->length) {
            left->text = (char *)malloc(right->length + 1);
            if (!left->text) { set_macro_expansion_error("out of memory applying ##"); return 0; }
            memcpy(left->text, right->text, right->length + 1);
        }
        left->length = right->length; left->placemarker = right->placemarker;
        left->kind = right->kind;
        return 1;
    }
    if (right->placemarker) return 1;
    combined = (char *)malloc(left->length + right->length + 1);
    if (!combined) { set_macro_expansion_error("out of memory applying ##"); return 0; }
    memcpy(combined, left->text, left->length);
    memcpy(combined + left->length, right->text, right->length);
    combined[left->length + right->length] = 0;
    if (!macro_tokens_single_token(combined)) {
        free(combined); set_macro_expansion_error("## did not produce one valid preprocessing token"); return 0;
    }
    free(left->text); left->text = combined; left->length += right->length;
    left->placemarker = 0; left->kind = MACRO_TOKEN_NORMAL;
    return 1;
}
static int macro_argument_string(const char *argument, MacroToken *result) {
    MacroTokenVector tokens; SourceBuffer literal; size_t i, j;
    memset(&tokens, 0, sizeof(tokens)); memset(&literal, 0, sizeof(literal));
    if (!macro_tokens_lex(argument, &tokens) || !buffer_append_char(&literal, '"')) goto fail;
    for (i = 0; i < tokens.count; ++i) {
        MacroToken *token = &tokens.items[i];
        if (i && token->leading_space && !buffer_append_char(&literal, ' ')) goto fail;
        for (j = 0; j < token->length; ++j) {
            char c = token->text[j];
            if ((c == '\\' || c == '"') && !buffer_append_char(&literal, '\\')) goto fail;
            if (!buffer_append_char(&literal, c)) goto fail;
        }
    }
    if (!buffer_append_char(&literal, '"')) goto fail;
    result->text = literal.data; result->length = literal.length;
    result->leading_space = 0; result->placemarker = 0;
    macro_tokens_destroy(&tokens);
    return 1;
fail:
    macro_tokens_destroy(&tokens); free(literal.data);
    set_macro_expansion_error("could not stringify macro argument"); return 0;
}
static int substitute_macro_parameters(const Macro *macro, char **raw_arguments,
                                       char **expanded_arguments,
                                       const char *raw_variadic_arguments,
                                       const char *expanded_variadic_arguments,
                                       SourceBuffer *replacement) {
    MacroTokenVector body, output; size_t i;
    int paste_pending = 0;
    memset(&body, 0, sizeof(body)); memset(&output, 0, sizeof(output));
    if (!macro_tokens_lex(macro->value, &body)) goto fail;
    for (i = 0; i < body.count; ++i) {
        MacroToken *token = &body.items[i];
        int parameter = token->kind == MACRO_TOKEN_IDENTIFIER ?
            macro_parameter_index(macro, token->text) : -1;
        int variadic_parameter = macro->variadic && token->kind == MACRO_TOKEN_IDENTIFIER &&
            !strcmp(token->text, "__VA_ARGS__");
        MacroTokenVector sequence; const char *argument_text = NULL;
        int adjacent_paste;
        memset(&sequence, 0, sizeof(sequence));
        if (!token->placemarker && token->kind == MACRO_TOKEN_NORMAL &&
            !strcmp(token->text, "#")) {
            MacroToken stringified; MacroToken *parameter_token;
            int string_parameter, string_variadic;
            if (i + 1 >= body.count) {
                set_macro_expansion_error("# must precede a macro parameter"); goto fail;
            }
            parameter_token = &body.items[i + 1];
            string_parameter = parameter_token->kind == MACRO_TOKEN_IDENTIFIER ?
                macro_parameter_index(macro, parameter_token->text) : -1;
            string_variadic = macro->variadic && parameter_token->kind == MACRO_TOKEN_IDENTIFIER &&
                !strcmp(parameter_token->text, "__VA_ARGS__");
            if (string_parameter < 0 && !string_variadic) {
                set_macro_expansion_error("# must precede a macro parameter"); goto fail;
            }
            argument_text = string_parameter >= 0 ? raw_arguments[string_parameter] : raw_variadic_arguments;
            memset(&stringified, 0, sizeof(stringified));
            if (!macro_argument_string(argument_text ? argument_text : "", &stringified)) goto fail;
            if (!macro_tokens_push(&output, stringified.text, stringified.length,
                                  token->leading_space, MACRO_TOKEN_NORMAL)) {
                free(stringified.text); goto fail;
            }
            free(stringified.text); i++; continue;
        }
        if (!token->placemarker && token->kind == MACRO_TOKEN_NORMAL &&
            !strcmp(token->text, "##")) {
            if (paste_pending || !output.count) {
                set_macro_expansion_error("## must have a token on each side"); goto fail;
            }
            paste_pending = 1; continue;
        }
        adjacent_paste = paste_pending || (i + 1 < body.count &&
            !body.items[i + 1].placemarker && body.items[i + 1].kind == MACRO_TOKEN_NORMAL &&
            !strcmp(body.items[i + 1].text, "##"));
        if (parameter >= 0) argument_text = adjacent_paste ? raw_arguments[parameter] : expanded_arguments[parameter];
        else if (variadic_parameter) argument_text = adjacent_paste ? raw_variadic_arguments : expanded_variadic_arguments;
        if (argument_text) {
            if (!macro_tokens_lex(argument_text, &sequence)) { macro_tokens_destroy(&sequence); goto fail; }
        } else if (!macro_tokens_push(&sequence, token->text, token->length,
                                     token->leading_space, token->kind)) {
            macro_tokens_destroy(&sequence); goto fail;
        }
        if (paste_pending) {
            MacroToken empty; MacroToken *right;
            if (!sequence.count) {
                memset(&empty, 0, sizeof(empty)); empty.placemarker = 1;
                if (!macro_tokens_paste_last(&output, &empty)) { macro_tokens_destroy(&sequence); goto fail; }
            } else {
                right = &sequence.items[0];
                if (!macro_tokens_paste_last(&output, right)) { macro_tokens_destroy(&sequence); goto fail; }
                if (sequence.count > 1) {
                    MacroTokenVector tail; memset(&tail, 0, sizeof(tail));
                    tail.items = sequence.items + 1; tail.count = tail.capacity = sequence.count - 1;
                    if (!macro_tokens_append(&output, &tail, 0)) { macro_tokens_destroy(&sequence); goto fail; }
                    tail.items = NULL; tail.count = tail.capacity = 0;
                }
            }
            paste_pending = 0;
        } else if (!sequence.count && adjacent_paste) {
            if (!macro_tokens_push(&output, "", 0, token->leading_space, MACRO_TOKEN_PLACEMARKER)) {
                macro_tokens_destroy(&sequence); goto fail;
            }
        } else if (sequence.count && !macro_tokens_append(&output, &sequence, token->leading_space)) {
            macro_tokens_destroy(&sequence); goto fail;
        }
        macro_tokens_destroy(&sequence);
    }
    if (paste_pending) { set_macro_expansion_error("## is missing its right token"); goto fail; }
    for (i = 0; i < output.count; ++i) {
        MacroToken *token = &output.items[i];
        if (token->placemarker) continue;
        if (replacement->length && token->leading_space && !buffer_append_char(replacement, ' ')) goto fail;
        if (!source_buffer_append(replacement, token->text, token->length)) goto fail;
    }
    macro_tokens_destroy(&body); macro_tokens_destroy(&output);
    return 1;
fail:
    macro_tokens_destroy(&body); macro_tokens_destroy(&output);
    if (!macro_expansion_error[0]) set_macro_expansion_error("macro replacement exceeds size or memory limit");
    return 0;
}
static int expand_function_macro(int index, const char **cursor,
                                 SourceBuffer *output, int depth,
                                 int preserve_defined) {
    char *raw_arguments[MAX_ARGS] = {0};
    char *expanded_arguments[MAX_ARGS] = {0};
    char *variadic_arguments = NULL;
    int argument_count = 0, expanded_count = 0, supplied_count, parsed, i;
    const char *after_call = *cursor;
    Macro *macro = &macros[index];
    SourceBuffer replacement, joined, raw_joined;
    memset(&replacement, 0, sizeof(replacement)); memset(&joined, 0, sizeof(joined));
    memset(&raw_joined, 0, sizeof(raw_joined));
    parsed = macro_invocation_arguments(&after_call, raw_arguments, &argument_count);
    if (!parsed) return 0;
    if (parsed < 0) goto fail;
    if (argument_count == 1 && macro->parameter_count == 0 && !macro->variadic) {
        const char *q = raw_arguments[0];
        while (*q == ' ' || *q == '\t' || *q == '\r' || *q == '\f') q++;
        if (!*q) { free(raw_arguments[0]); raw_arguments[0] = NULL; argument_count = 0; }
    }
    if (!argument_count && macro->parameter_count) {
        raw_arguments[0] = (char *)malloc(1);
        if (!raw_arguments[0]) { set_macro_expansion_error("out of memory reading macro arguments"); goto fail; }
        raw_arguments[0][0] = 0; argument_count = 1;
    }
    if ((!macro->variadic && argument_count != macro->parameter_count) ||
        (macro->variadic && argument_count < macro->parameter_count)) {
        set_macro_expansion_error("function-like macro argument count does not match its definition"); goto fail;
    }
    for (i = 0; i < argument_count; ++i) {
        SourceBuffer expanded;
        memset(&expanded, 0, sizeof(expanded));
        if (!expand_macro_text(raw_arguments[i], &expanded, depth + 1, preserve_defined)) {
            free(expanded.data); goto fail;
        }
        expanded_arguments[i] = expanded.data;
        if (!expanded_arguments[i]) {
            expanded_arguments[i] = (char *)malloc(1);
            if (!expanded_arguments[i]) { set_macro_expansion_error("out of memory expanding macro arguments"); goto fail; }
            expanded_arguments[i][0] = 0;
        }
        expanded_count++;
    }
    supplied_count = argument_count;
    if (macro->variadic) {
        for (i = macro->parameter_count; i < supplied_count; ++i) {
            if (i > macro->parameter_count &&
                (!buffer_append_char(&joined, ',') || !buffer_append_char(&raw_joined, ','))) goto fail;
            if (!source_buffer_append(&joined, expanded_arguments[i], strlen(expanded_arguments[i]))) goto fail;
            if (!source_buffer_append(&raw_joined, raw_arguments[i], strlen(raw_arguments[i]))) goto fail;
        }
        variadic_arguments = joined.data;
    }
    if (!substitute_macro_parameters(macro, raw_arguments, expanded_arguments,
                                     raw_joined.data ? raw_joined.data : "",
                                     variadic_arguments ? variadic_arguments : "",
                                     &replacement)) goto fail;
    macro->expanding = 1;
    if (replacement.length &&
        (!buffer_append_char(output, ' ') ||
         !expand_macro_text(replacement.data, output, depth + 1, preserve_defined) ||
         !buffer_append_char(output, ' '))) {
        macro->expanding = 0; goto fail;
    }
    macro->expanding = 0;
    *cursor = after_call;
    free_macro_arguments(raw_arguments, argument_count);
    free_macro_arguments(expanded_arguments, expanded_count);
    free(joined.data); free(raw_joined.data); free(replacement.data);
    return 1;
fail:
    macro->expanding = 0;
    free_macro_arguments(raw_arguments, MAX_ARGS);
    free_macro_arguments(expanded_arguments, expanded_count);
    free(joined.data); free(raw_joined.data); free(replacement.data);
    return -1;
}
static int expand_macro_text(const char *text, SourceBuffer *output,
                             int depth, int preserve_defined) {
    const char *p = text;
    if (depth > MAX_MACRO_EXPANSION_DEPTH) {
        set_macro_expansion_error("macro expansion depth limit exceeded"); return 0;
    }
    while (*p) {
        if (preprocessor_in_block_comment) {
            if (!buffer_append_char(output, *p)) return 0;
            if (p[0] == '*' && p[1] == '/') {
                if (!buffer_append_char(output, p[1])) return 0;
                p += 2; preprocessor_in_block_comment = 0;
            } else p++;
            continue;
        }
        if (p[0] == '/' && p[1] == '*') {
            if (!source_buffer_append(output, p, 2)) return 0;
            p += 2; preprocessor_in_block_comment = 1; continue;
        }
        if (p[0] == '/' && p[1] == '/')
            return source_buffer_append(output, p, strlen(p));
        if (*p == '"' || *p == '\'') {
            char quote = *p++;
            if (!buffer_append_char(output, quote)) return 0;
            while (*p) {
                char c = *p++;
                if (!buffer_append_char(output, c)) return 0;
                if (c == '\\' && *p) {
                    if (!buffer_append_char(output, *p++)) return 0;
                } else if (c == quote) break;
            }
            continue;
        }
        if (ident_start((unsigned char)*p)) {
            char name[MAX_MACRO_NAME]; size_t n = 0; int too_long = 0;
            int index;
            const char *start = p;
            while (ident_part((unsigned char)*p)) {
                if (n + 1 < sizeof(name)) name[n++] = *p;
                else too_long = 1;
                p++;
            }
            name[n] = 0;
            if (too_long) {
                if (!source_buffer_append(output, start, (size_t)(p - start))) return 0;
                continue;
            }
            if (preserve_defined && !strcmp(name, "defined")) {
                if (!source_buffer_append(output, start, (size_t)(p - start)) ||
                    !append_spaces(&p, output)) return 0;
                if (*p == '(') {
                    if (!buffer_append_char(output, *p++ ) || !append_spaces(&p, output)) return 0;
                    while (ident_part((unsigned char)*p))
                        if (!buffer_append_char(output, *p++)) return 0;
                    if (!append_spaces(&p, output)) return 0;
                    if (*p == ')' && !buffer_append_char(output, *p++)) return 0;
                } else {
                    while (ident_part((unsigned char)*p))
                        if (!buffer_append_char(output, *p++)) return 0;
                }
                continue;
            }
            index = macro_index(name);
            if (index >= 0 && macros[index].function_like && !macros[index].expanding) {
                const char *call_cursor = p;
                int expanded = expand_function_macro(index, &call_cursor, output,
                                                     depth, preserve_defined);
                if (expanded < 0) return 0;
                if (expanded > 0) { p = call_cursor; continue; }
                if (!source_buffer_append(output, start, (size_t)(p - start))) return 0;
            } else if (index >= 0 && !macros[index].function_like && !macros[index].expanding) {
                if (macros[index].value[0]) {
                    macros[index].expanding = 1;
                    if (!buffer_append_char(output, ' ') ||
                        !expand_macro_text(macros[index].value, output, depth + 1,
                                           preserve_defined) ||
                        !buffer_append_char(output, ' ')) {
                        macros[index].expanding = 0; return 0;
                    }
                    macros[index].expanding = 0;
                }
            } else if (!source_buffer_append(output, start, (size_t)(p - start))) return 0;
            continue;
        }
        if (!buffer_append_char(output, *p++)) return 0;
    }
    return 1;
}
static int directive_clean_text(const char *text, char *clean, size_t capacity) {
    size_t used = 0; char quote = 0;
    while (*text) {
        if (quote) {
            char c = *text++;
            if (used + 1 >= capacity) return 0;
            clean[used++] = c;
            if (c == '\\' && *text) {
                if (used + 1 >= capacity) return 0;
                clean[used++] = *text++;
            } else if (c == quote) quote = 0;
            continue;
        }
        if (*text == '"' || *text == '\'') {
            quote = *text;
            if (used + 1 >= capacity) return 0;
            clean[used++] = *text++;
        } else if (text[0] == '/' && text[1] == '/') break;
        else if (text[0] == '/' && text[1] == '*') {
            text += 2;
            while (*text && !(text[0] == '*' && text[1] == '/')) text++;
            if (*text) text += 2;
            if (used + 1 >= capacity) return 0;
            clean[used++] = ' ';
        } else {
            if (used + 1 >= capacity) return 0;
            clean[used++] = *text++;
        }
    }
    clean[used] = 0;
    return 1;
}
static int find_directive(const char *line, const char **hash) {
    const char *p = line;
    int in_block = preprocessor_in_block_comment;
    for (;;) {
        if (in_block) {
            while (*p && !(p[0] == '*' && p[1] == '/')) p++;
            if (!*p) return 0;
            p += 2; in_block = 0; continue;
        }
        while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\f') p++;
        if (p[0] == '/' && p[1] == '*') { p += 2; in_block = 1; continue; }
        if (p[0] == '/' && p[1] == '/') return 0;
        if (*p == '#') { *hash = p; return 1; }
        return 0;
    }
}
static void update_comment_state(const char *line) {
    const char *p = line; char quote = 0;
    while (*p) {
        if (preprocessor_in_block_comment) {
            if (p[0] == '*' && p[1] == '/') { p += 2; preprocessor_in_block_comment = 0; }
            else p++;
            continue;
        }
        if (quote) {
            if (*p == '\\' && p[1]) p += 2;
            else { if (*p == quote) quote = 0; p++; }
            continue;
        }
        if (*p == '"' || *p == '\'') { quote = *p++; continue; }
        if (p[0] == '/' && p[1] == '*') { p += 2; preprocessor_in_block_comment = 1; continue; }
        if (p[0] == '/' && p[1] == '/') return;
        p++;
    }
}

typedef struct {
    const char *cursor;
    char text[MAX_MACRO_NAME];
    int kind;
    int number;
    int bad;
} PPExpression;
enum { PP_END, PP_NUMBER, PP_IDENTIFIER, PP_OPERATOR };
static void pp_expression_next(PPExpression *parser) {
    const char *p = parser->cursor; size_t n = 0;
    while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n') p++;
    parser->text[0] = 0; parser->number = 0;
    if (!*p) { parser->kind = PP_END; parser->cursor = p; return; }
    if (ident_start((unsigned char)*p)) {
        int too_long = 0;
        parser->kind = PP_IDENTIFIER;
        while (ident_part((unsigned char)*p)) {
            if (n + 1 < sizeof(parser->text)) parser->text[n++] = *p;
            else too_long = 1;
            p++;
        }
        parser->text[n] = 0; parser->cursor = p;
        if (too_long) parser->bad = 1;
        return;
    }
    if (*p >= '0' && *p <= '9') {
        unsigned int value = 0; int base = 10, digits = 0, digit;
        parser->kind = PP_NUMBER;
        if (p[0] == '0' && (p[1] == 'x' || p[1] == 'X')) { base = 16; p += 2; }
        else if (p[0] == '0' && p[1] >= '0' && p[1] <= '7') { base = 8; p++; digits = 1; }
        while ((digit = integer_digit((unsigned char)*p)) >= 0 && digit < base) {
            value = value * (unsigned int)base + (unsigned int)digit;
            p++; digits++;
        }
        if (!digits && base == 16) parser->bad = 1;
        if (!digits && base == 10) { value = 0; digits = 1; }
        while (*p == 'u' || *p == 'U' || *p == 'l' || *p == 'L') p++;
        if (ident_part((unsigned char)*p)) parser->bad = 1;
        parser->number = (int)value; parser->cursor = p; return;
    }
    if (*p == '\'') {
        int value = 0; p++;
        if (!*p || *p == '\'' || *p == '\n') parser->bad = 1;
        else if (*p == '\\') {
            p++;
            switch (*p) {
                case 'n': value = '\n'; break; case 'r': value = '\r'; break;
                case 't': value = '\t'; break; case '0': value = 0; break;
                case '\\': value = '\\'; break; case '\'': value = '\''; break;
                default: value = (unsigned char)*p; break;
            }
            if (*p) p++;
        } else value = (unsigned char)*p++;
        if (*p != '\'') parser->bad = 1; else p++;
        parser->kind = PP_NUMBER; parser->number = value; parser->cursor = p; return;
    }
    parser->kind = PP_OPERATOR;
    if ((!strncmp(p, "&&", 2)) || (!strncmp(p, "||", 2)) ||
        (!strncmp(p, "==", 2)) || (!strncmp(p, "!=", 2)) ||
        (!strncmp(p, "<=", 2)) || (!strncmp(p, ">=", 2)) ||
        (!strncmp(p, "<<", 2)) || (!strncmp(p, ">>", 2))) {
        parser->text[0] = p[0]; parser->text[1] = p[1]; parser->text[2] = 0;
        parser->cursor = p + 2; return;
    }
    parser->text[0] = *p; parser->text[1] = 0; parser->cursor = p + 1;
}
static int pp_operator_precedence(const char *op) {
    if (!strcmp(op, "||")) return 1;
    if (!strcmp(op, "&&")) return 2;
    if (!strcmp(op, "|")) return 3;
    if (!strcmp(op, "^")) return 4;
    if (!strcmp(op, "&")) return 5;
    if (!strcmp(op, "==") || !strcmp(op, "!=")) return 6;
    if (!strcmp(op, "<") || !strcmp(op, "<=") || !strcmp(op, ">") || !strcmp(op, ">=")) return 7;
    if (!strcmp(op, "<<") || !strcmp(op, ">>")) return 8;
    if (!strcmp(op, "+") || !strcmp(op, "-")) return 9;
    if (!strcmp(op, "*") || !strcmp(op, "/") || !strcmp(op, "%")) return 10;
    return 0;
}
static int pp_expression_parse(PPExpression *parser, int minimum_precedence, int evaluate);
static int pp_expression_unary(PPExpression *parser, int evaluate) {
    char op[4]; int value;
    if (parser->kind == PP_OPERATOR &&
        (!strcmp(parser->text, "!") || !strcmp(parser->text, "~") ||
         !strcmp(parser->text, "+") || !strcmp(parser->text, "-"))) {
        copy_text(op, sizeof(op), parser->text); pp_expression_next(parser);
        value = pp_expression_unary(parser, evaluate);
        if (!evaluate) return 0;
        if (!strcmp(op, "!")) return !value;
        if (!strcmp(op, "~")) return ~value;
        if (!strcmp(op, "-")) return -value;
        return value;
    }
    if (parser->kind == PP_NUMBER) {
        value = parser->number; pp_expression_next(parser); return evaluate ? value : 0;
    }
    if (parser->kind == PP_IDENTIFIER) {
        char name[MAX_MACRO_NAME];
        copy_text(name, sizeof(name), parser->text); pp_expression_next(parser);
        if (!strcmp(name, "defined")) {
            int paren = 0, result;
            if (parser->kind == PP_OPERATOR && !strcmp(parser->text, "(")) {
                paren = 1; pp_expression_next(parser);
            }
            if (parser->kind != PP_IDENTIFIER) { parser->bad = 1; return 0; }
            result = macro_is_defined(parser->text); pp_expression_next(parser);
            if (paren) {
                if (parser->kind != PP_OPERATOR || strcmp(parser->text, ")")) parser->bad = 1;
                else pp_expression_next(parser);
            }
            return evaluate ? result : 0;
        }
        /* Any remaining identifier is undefined and therefore zero in #if. */
        return 0;
    }
    if (parser->kind == PP_OPERATOR && !strcmp(parser->text, "(")) {
        pp_expression_next(parser);
        value = pp_expression_parse(parser, 1, evaluate);
        if (parser->kind != PP_OPERATOR || strcmp(parser->text, ")")) parser->bad = 1;
        else pp_expression_next(parser);
        return value;
    }
    parser->bad = 1;
    return 0;
}
static int pp_apply_binary(const char *op, int left, int right,
                           PPExpression *parser, int evaluate) {
    if (!evaluate) return 0;
    if (!strcmp(op, "||")) return left || right;
    if (!strcmp(op, "&&")) return left && right;
    if (!strcmp(op, "|")) return left | right;
    if (!strcmp(op, "^")) return left ^ right;
    if (!strcmp(op, "&")) return left & right;
    if (!strcmp(op, "==")) return left == right;
    if (!strcmp(op, "!=")) return left != right;
    if (!strcmp(op, "<")) return left < right;
    if (!strcmp(op, "<=")) return left <= right;
    if (!strcmp(op, ">")) return left > right;
    if (!strcmp(op, ">=")) return left >= right;
    if (!strcmp(op, "+")) return (int)((unsigned int)left + (unsigned int)right);
    if (!strcmp(op, "-")) return (int)((unsigned int)left - (unsigned int)right);
    if (!strcmp(op, "*")) return (int)((unsigned int)left * (unsigned int)right);
    if (!strcmp(op, "/") || !strcmp(op, "%")) {
        if (!right) { parser->bad = 1; return 0; }
        if (left == (-2147483647 - 1) && right == -1) return 0;
        return !strcmp(op, "/") ? left / right : left % right;
    }
    if (!strcmp(op, "<<") || !strcmp(op, ">>")) {
        if (right < 0 || right >= 32) { parser->bad = 1; return 0; }
        if (!strcmp(op, "<<")) return (int)((unsigned int)left << (unsigned int)right);
        return left >> (unsigned int)right;
    }
    parser->bad = 1;
    return 0;
}
static int pp_expression_parse(PPExpression *parser, int minimum_precedence, int evaluate) {
    int left = pp_expression_unary(parser, evaluate);
    while (parser->kind == PP_OPERATOR) {
        char op[4]; int precedence; int right; int evaluate_right;
        precedence = pp_operator_precedence(parser->text);
        if (!precedence || precedence < minimum_precedence) break;
        copy_text(op, sizeof(op), parser->text); pp_expression_next(parser);
        evaluate_right = evaluate;
        if (!strcmp(op, "&&") && !left) evaluate_right = 0;
        if (!strcmp(op, "||") && left) evaluate_right = 0;
        right = pp_expression_parse(parser, precedence + 1, evaluate_right);
        left = pp_apply_binary(op, left, right, parser, evaluate);
    }
    if (minimum_precedence == 1 && parser->kind == PP_OPERATOR && !strcmp(parser->text, "?")) {
        int yes_value, no_value;
        pp_expression_next(parser);
        yes_value = pp_expression_parse(parser, 1, evaluate && left != 0);
        if (parser->kind != PP_OPERATOR || strcmp(parser->text, ":")) parser->bad = 1;
        else pp_expression_next(parser);
        no_value = pp_expression_parse(parser, 1, evaluate && left == 0);
        if (evaluate) left = left ? yes_value : no_value;
    }
    return left;
}
static int evaluate_condition(const char *expression, int *value,
                              const char *path, int line) {
    char clean[ECC_DIRECTIVE_LIMIT]; SourceBuffer expanded;
    PPExpression parser; int result;
    memset(&expanded, 0, sizeof(expanded));
    if (!directive_clean_text(expression, clean, sizeof(clean))) {
        preprocess_error_at(path, line, "conditional expression is too long"); return 0;
    }
    macro_expansion_error[0] = 0;
    if (!expand_macro_text(clean, &expanded, 0, 1)) {
        free(expanded.data);
        preprocess_error_at(path, line, macro_expansion_error[0] ? macro_expansion_error : "macro expansion failed in #if");
        macro_expansion_error[0] = 0; return 0;
    }
    memset(&parser, 0, sizeof(parser)); parser.cursor = expanded.data ? expanded.data : "";
    pp_expression_next(&parser);
    result = pp_expression_parse(&parser, 1, 1);
    if (parser.kind != PP_END) parser.bad = 1;
    free(expanded.data);
    if (parser.bad) { preprocess_error_at(path, line, "invalid #if expression"); return 0; }
    *value = result != 0; return 1;
}
static int parse_directive_identifier(const char **cursor, char *name,
                                      size_t capacity) {
    const char *p = skip_space(*cursor); size_t n = 0, total = 0;
    if (!ident_start((unsigned char)*p)) return 0;
    while (ident_part((unsigned char)*p)) {
        if (n + 1 < capacity) name[n++] = *p;
        p++; total++;
    }
    if (total + 1 > capacity) return 0;
    name[n] = 0; *cursor = p; return 1;
}
static int parse_macro_parameters(const char **cursor, Macro *definition) {
    const char *p = *cursor;
    if (*p != '(') return 0;
    p++; p = skip_space(p);
    if (*p == ')') { *cursor = p + 1; return 1; }
    for (;;) {
        char name[MAX_MACRO_NAME];
        if (p[0] == '.' && p[1] == '.' && p[2] == '.') {
            definition->variadic = 1; p += 3; p = skip_space(p);
            if (*p != ')') return 0;
            *cursor = p + 1; return 1;
        }
        if (!parse_directive_identifier(&p, name, sizeof(name)) ||
            definition->parameter_count >= MAX_MACRO_PARAMS) return 0;
        if (macro_parameter_index(definition, name) >= 0) return 0;
        copy_text(definition->parameters[definition->parameter_count++],
                  sizeof(definition->parameters[0]), name);
        p = skip_space(p);
        if (*p == ')') { *cursor = p + 1; return 1; }
        if (*p != ',') return 0;
        p++; p = skip_space(p);
    }
}
static int process_directive(const char *line, const char *path,
                             SourceBuffer *output, int depth, int line_number) {
    const char *p = skip_space(line), *arg;
    char directive[32]; size_t d = 0;
    int active = current_branch_active();
    while (ident_part((unsigned char)*p) && d + 1 < sizeof(directive)) directive[d++] = *p++;
    if (!d) { preprocess_error_at(path, line_number, "malformed preprocessor directive"); return -1; }
    directive[d] = 0; arg = skip_space(p);
    if (!strcmp(directive, "if") || !strcmp(directive, "ifdef") || !strcmp(directive, "ifndef")) {
        int condition = 0;
        if (conditional_depth >= MAX_CONDITIONAL_DEPTH) {
            preprocess_error_at(path, line_number, "conditional nesting limit exceeded"); return -1;
        }
        if (active) {
            if (!strcmp(directive, "if")) {
                if (!evaluate_condition(arg, &condition, path, line_number)) return -1;
            } else {
                char name[MAX_MACRO_NAME];
                if (!parse_directive_identifier(&arg, name, sizeof(name))) {
                    preprocess_error_at(path, line_number, "expected macro name after #ifdef/#ifndef"); return -1;
                }
                condition = macro_is_defined(name);
                if (!strcmp(directive, "ifndef")) condition = !condition;
            }
        }
        conditional_stack[conditional_depth].parent_active = active;
        conditional_stack[conditional_depth].branch_taken = active && condition;
        conditional_stack[conditional_depth].active = active && condition;
        conditional_stack[conditional_depth].else_seen = 0;
        conditional_depth++; return 1;
    }
    if (!strcmp(directive, "elif")) {
        int condition = 0; ConditionalFrame *frame;
        if (!conditional_depth) { preprocess_error_at(path, line_number, "#elif without matching #if"); return -1; }
        frame = &conditional_stack[conditional_depth - 1];
        if (frame->else_seen) { preprocess_error_at(path, line_number, "#elif after #else"); return -1; }
        if (frame->parent_active && !frame->branch_taken &&
            !evaluate_condition(arg, &condition, path, line_number)) return -1;
        frame->active = frame->parent_active && !frame->branch_taken && condition;
        if (frame->active) frame->branch_taken = 1;
        return 1;
    }
    if (!strcmp(directive, "else")) {
        ConditionalFrame *frame;
        if (!conditional_depth) { preprocess_error_at(path, line_number, "#else without matching #if"); return -1; }
        frame = &conditional_stack[conditional_depth - 1];
        if (frame->else_seen) { preprocess_error_at(path, line_number, "duplicate #else"); return -1; }
        frame->else_seen = 1; frame->active = frame->parent_active && !frame->branch_taken;
        frame->branch_taken = 1; return 1;
    }
    if (!strcmp(directive, "endif")) {
        if (!conditional_depth) { preprocess_error_at(path, line_number, "#endif without matching #if"); return -1; }
        conditional_depth--; return 1;
    }
    if (!active) return 1;
    if (!strcmp(directive, "include")) {
        char name[ECC_PATH_CAP], resolved[ECC_PATH_CAP]; size_t n = 0;
        int quoted; char delimiter;
        if (*arg != '"' && *arg != '<') { preprocess_error_at(path, line_number, "malformed #include"); return -1; }
        quoted = *arg == '"'; delimiter = quoted ? '"' : '>'; arg++;
        while (*arg && *arg != delimiter && n + 1 < sizeof(name)) name[n++] = *arg++;
        name[n] = 0;
        if (*arg != delimiter || !n) { preprocess_error_at(path, line_number, "malformed or oversized #include"); return -1; }
        if (!find_include_path(path, name, quoted, resolved, sizeof(resolved))) {
            snprintf(preprocess_error, sizeof(preprocess_error), "%s:%d: cannot find include '%s' (use -I DIR)", path, line_number, name); return -1;
        }
        if (!preprocess_file(resolved, output, depth + 1)) return -1;
        return source_buffer_append(output, "\n", 1) ? 1 : -1;
    }
    if (!strcmp(directive, "define")) {
        Macro definition; char clean[ECC_DIRECTIVE_LIMIT];
        memset(&definition, 0, sizeof(definition));
        if (!parse_directive_identifier(&arg, definition.name, sizeof(definition.name))) {
            preprocess_error_at(path, line_number, "malformed #define"); return -1;
        }
        definition.function_like = *arg == '('; /* C requires no whitespace before this parenthesis. */
        if (definition.function_like && !parse_macro_parameters(&arg, &definition)) {
            preprocess_error_at(path, line_number, "malformed or unsupported function-like macro parameter list"); return -1;
        }
        if (!directive_clean_text(skip_space(arg), clean, sizeof(clean))) {
            preprocess_error_at(path, line_number, "#define replacement is too long"); return -1;
        }
        if (strlen(clean) >= MAX_MACRO_VALUE) {
            preprocess_error_at(path, line_number, "#define replacement exceeds macro limit"); return -1;
        }
        copy_text(definition.value, sizeof(definition.value), clean);
        if (!define_macro(&definition, path, line_number)) return -1;
        return 1;
    }
    if (!strcmp(directive, "undef")) {
        char name[MAX_MACRO_NAME];
        if (!parse_directive_identifier(&arg, name, sizeof(name))) {
            preprocess_error_at(path, line_number, "malformed #undef"); return -1;
        }
        undefine_macro(name); return 1;
    }
    if (!strcmp(directive, "error")) {
        char message[160];
        copy_text(message, sizeof(message), skip_space(arg));
        if (!message[0]) copy_text(message, sizeof(message), "#error directive");
        snprintf(preprocess_error, sizeof(preprocess_error), "%s:%d: %s", path, line_number, message); return -1;
    }
    /* #pragma and compiler-specific annotations are intentionally ignored. */
    return 1;
}
static int preprocess_logical_line(const char *line, int has_newline,
                                   const char *path, SourceBuffer *output,
                                   int depth, int line_number) {
    int result = 0;
    const char *hash = NULL;
    if (find_directive(line, &hash)) {
        result = process_directive(hash + 1, path, output, depth, line_number);
        update_comment_state(line);
        if (result < 0) return 0;
    } else if (current_branch_active()) {
        macro_expansion_error[0] = 0;
        if (!expand_macro_text(line, output, 0, 0)) {
            preprocess_error_at(path, line_number,
                macro_expansion_error[0] ? macro_expansion_error :
                "macro expansion or source size limit exceeded");
            macro_expansion_error[0] = 0;
            return 0;
        }
    } else {
        update_comment_state(line);
    }
    if (has_newline && !buffer_append_char(output, '\n')) {
        preprocess_error_at(path, line_number, "preprocessed source exceeds size limit");
        return 0;
    }
    return 1;
}

static int preprocess_file(const char *path, SourceBuffer *output, int depth) {
    FILE *file;
    long file_size;
    char *contents;
    size_t read_size, offset = 0;
    SourceBuffer logical_line = {0};
    int logical_line_number = 1, logical_pending = 0;
    int line_number = 1, conditional_base = conditional_depth;
    if (depth > MAX_INCLUDE_DEPTH) {
        snprintf(preprocess_error, sizeof(preprocess_error), "%s: include nesting exceeds %d", path, MAX_INCLUDE_DEPTH); return 0;
    }
    if (!was_included(path)) {
        if (included_file_count >= MAX_INCLUDE_FILES) {
            snprintf(preprocess_error, sizeof(preprocess_error), "too many included files (limit %d)", MAX_INCLUDE_FILES); return 0;
        }
        copy_text(included_files[included_file_count++], ECC_PATH_CAP, path);
    }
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
        size_t line_start = offset, content_length;
        int has_newline, spliced;
        while (offset < read_size && contents[offset] != '\n') offset++;
        has_newline = offset < read_size;
        if (has_newline) offset++;
        content_length = (has_newline ? offset - line_start - 1 : offset - line_start);
        if (content_length && contents[line_start + content_length - 1] == '\r') content_length--;
        spliced = has_newline && content_length &&
                  contents[line_start + content_length - 1] == '\\';
        if (spliced) content_length--;
        if (!logical_pending) logical_line_number = line_number;
        logical_pending = 1;
        if (!source_buffer_append(&logical_line, contents + line_start, content_length)) {
            preprocess_error_at(path, logical_line_number, "continued source line exceeds size limit");
            free(logical_line.data); free(contents); return 0;
        }
        if (!spliced) {
            if (!preprocess_logical_line(logical_line.data ? logical_line.data : "",
                                         has_newline, path, output, depth,
                                         logical_line_number)) {
                free(logical_line.data); free(contents); return 0;
            }
            logical_line.length = 0;
            if (logical_line.data) logical_line.data[0] = 0;
            logical_pending = 0;
        }
        line_number++;
    }
    /* A splice at EOF leaves a final logical line without a terminating newline. */
    if (logical_pending && !preprocess_logical_line(
            logical_line.data ? logical_line.data : "", 0, path, output,
            depth, logical_line_number)) {
        free(logical_line.data); free(contents); return 0;
    }
    free(logical_line.data);
    free(contents);
    if (conditional_depth != conditional_base) {
        preprocess_error_at(path, line_number, "unterminated conditional directive"); return 0;
    }
    return 1;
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
        if (find_constant(tok.text) >= 0) { set_error("global variable conflicts with an enum constant"); break; }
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
    release_macros();
    included_file_count = 0;
    conditional_depth = 0;
    preprocessor_in_block_comment = 0;
    preprocess_error[0] = 0;
    macro_expansion_error[0] = 0;
    memset(&expanded, 0, sizeof(expanded));
    if (!preprocess_file(path, &expanded, 0)) {
        fprintf(stderr, "ecc: %s\n", preprocess_error[0] ? preprocess_error : "source preprocessing failed");
        free(expanded.data); release_macros(); return 0;
    }
    release_macros();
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
          "Supports includes, object/function macros, conditionals, enums, typedef names, and function prototypes.\n", stderr);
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
