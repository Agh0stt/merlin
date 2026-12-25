#include "xfpack.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>

#define BASE_ADDRESS 0x40000000u
#define XF_HEADER_SIZE 36u
#define XF_IMPORT_SIZE 68u
#define MAX_SYMBOLS 4096
#define MAX_FIXUPS 4096
#define MAX_IMPORTS 64
#define MAX_SEGMENT (1024u * 1024u)
#define DEFAULT_STACK (64u * 1024u)

typedef struct { unsigned char *data; size_t length, capacity; } Segment;
typedef struct { char name[128]; int section; size_t offset; } Symbol;
typedef struct { int section; size_t offset; char name[128]; int relative; size_t next_ip; } Fixup;
typedef struct { char name[128]; size_t slot_offset; } Import;

static Segment segs[4];
enum { SEC_TEXT = 0, SEC_RODATA = 1, SEC_DATA = 2, SEC_BSS = 3 };
static Symbol *symbols; static int symbol_count;
static Fixup *fixups; static int fixup_count;
static Import *imports; static int import_count;
static int active_section, bad;
static char local_error[256];

static void fail(const char *message) {
    if (!bad) { bad = 1; strncpy(local_error, message, sizeof(local_error) - 1); local_error[sizeof(local_error) - 1] = 0; }
}
static int reserve(Segment *s, size_t amount) {
    size_t need = s->length + amount, cap;
    if (need > MAX_SEGMENT) { fail("generated program exceeds Merlin's 1 MiB limit"); return 0; }
    if (need <= s->capacity) return 1;
    cap = s->capacity ? s->capacity : 256;
    while (cap < need) cap *= 2;
    if (cap > MAX_SEGMENT) cap = MAX_SEGMENT;
    s->data = (unsigned char *)realloc(s->data, cap);
    if (!s->data) { fail("out of memory assembling Merlin executable"); s->capacity = 0; return 0; }
    s->capacity = cap; return 1;
}
static size_t position(void) { return segs[active_section].length; }
static void byte(unsigned int b) {
    Segment *s = &segs[active_section];
    if (!reserve(s, 1)) return;
    s->data[s->length++] = (unsigned char)b;
}
static void word32(unsigned int value) {
    byte(value & 255u); byte((value >> 8) & 255u); byte((value >> 16) & 255u); byte((value >> 24) & 255u);
}
static void zeroes(size_t n) {
    Segment *s = &segs[active_section];
    if (!reserve(s, n)) return;
    memset(s->data + s->length, 0, n); s->length += n;
}
static int add_symbol(const char *name, int section, size_t offset) {
    int i;
    for (i = 0; i < symbol_count; ++i) if (!strcmp(symbols[i].name, name)) {
        if (symbols[i].section != -1) { fail("duplicate assembly label"); return 0; }
        symbols[i].section = section; symbols[i].offset = offset; return 1;
    }
    if (symbol_count >= MAX_SYMBOLS) { fail("too many assembly labels"); return 0; }
    strncpy(symbols[symbol_count].name, name, sizeof(symbols[symbol_count].name) - 1);
    symbols[symbol_count].name[sizeof(symbols[symbol_count].name) - 1] = 0;
    symbols[symbol_count].section = section; symbols[symbol_count].offset = offset; symbol_count++;
    return 1;
}
static int symbol_index(const char *name) {
    int i; for (i = 0; i < symbol_count; ++i) if (!strcmp(symbols[i].name, name)) return i; return -1;
}
static void add_fixup(const char *name, int relative, size_t next_ip) {
    if (fixup_count >= MAX_FIXUPS) { fail("too many assembly relocations"); return; }
    fixups[fixup_count].section = active_section; fixups[fixup_count].offset = position();
    strncpy(fixups[fixup_count].name, name, sizeof(fixups[fixup_count].name) - 1);
    fixups[fixup_count].name[sizeof(fixups[fixup_count].name) - 1] = 0;
    fixups[fixup_count].relative = relative; fixups[fixup_count].next_ip = next_ip; fixup_count++;
    word32(0);
}
static char *trim(char *s) {
    char *end; while (*s && isspace((unsigned char)*s)) s++;
    end = s + strlen(s); while (end > s && isspace((unsigned char)end[-1])) *--end = 0;
    return s;
}
static int parse_int(const char *s, long *value) {
    char *end; *value = strtol(s, &end, 0);
    while (*end && isspace((unsigned char)*end)) end++;
    return end != s && *end == 0;
}
static int is_symbol_text(const char *s) {
    if (!(*s == '_' || *s == '.' || isalpha((unsigned char)*s))) return 0;
    for (; *s; ++s) if (!(*s == '_' || *s == '.' || isalnum((unsigned char)*s))) return 0;
    return 1;
}
static int parse_disp_ebp(const char *s, long *disp) {
    char tail[32]; int consumed = 0;
    if (sscanf(s, "%ld(%%ebp)%n", disp, &consumed) != 1) return 0;
    (void)tail;
    return s[consumed] == 0;
}
static int parse_immediate(const char *s, long *value, const char **symbol) {
    if (*s != '$') return 0;
    s++;
    if (parse_int(s, value)) { *symbol = NULL; return 1; }
    if (is_symbol_text(s)) { *symbol = s; *value = 0; return 1; }
    return 0;
}
static int emit_asm_instruction(char *line) {
    char a[256], b[256]; long value, disp; const char *sym;
    int n;
    if (sscanf(line, "movl %255[^,], %255s", a, b) == 2) {
        if (!strcmp(a, "%ebp") && !strcmp(b, "%esp")) { byte(0x89); byte(0xec); return 1; }
        if (!strcmp(a, "%esp") && !strcmp(b, "%ebp")) { byte(0x89); byte(0xe5); return 1; }
        if (!strcmp(a, "%eax") && !strcmp(b, "%ebx")) { byte(0x89); byte(0xc3); return 1; }
        if (!strcmp(a, "%eax") && !strcmp(b, "%ecx")) { byte(0x89); byte(0xc1); return 1; }
        if (!strcmp(a, "%edx") && !strcmp(b, "%eax")) { byte(0x89); byte(0xd0); return 1; }
        if (!strcmp(a, "%eax") && parse_disp_ebp(b, &disp)) { byte(0x89); byte(0x85); word32((unsigned int)disp); return 1; }
        if (parse_disp_ebp(a, &disp) && !strcmp(b, "%eax")) { byte(0x8b); byte(0x85); word32((unsigned int)disp); return 1; }
        if (!strcmp(a, "(%eax)") && !strcmp(b, "%eax")) { byte(0x8b); byte(0x00); return 1; }
        if (parse_immediate(a, &value, &sym) && !strcmp(b, "%eax")) {
            byte(0xb8); if (sym) add_fixup(sym, 0, 0); else word32((unsigned int)value); return 1;
        }
        if (parse_immediate(a, &value, &sym) && !strcmp(b, "%ebx")) {
            byte(0xbb); if (sym) add_fixup(sym, 0, 0); else word32((unsigned int)value); return 1;
        }
        if (!strcmp(a, "%eax") && is_symbol_text(b)) { byte(0xa3); add_fixup(b, 0, 0); return 1; }
        if (is_symbol_text(a) && !strcmp(b, "%eax")) { byte(0xa1); add_fixup(a, 0, 0); return 1; }
    }
    if (sscanf(line, "leal %255[^,], %255s", a, b) == 2 && parse_disp_ebp(a, &disp) && !strcmp(b, "%eax")) {
        byte(0x8d); byte(0x85); word32((unsigned int)disp); return 1;
    }
    if (sscanf(line, "subl $%ld, %%esp%n", &value, &n) == 1 && line[n] == 0) {
        byte(0x81); byte(0xec); word32((unsigned int)value); return 1;
    }
    if (sscanf(line, "addl $%ld, %%esp%n", &value, &n) == 1 && line[n] == 0) {
        byte(0x81); byte(0xc4); word32((unsigned int)value); return 1;
    }
    if (sscanf(line, "addl $%ld, %255s", &value, a) == 2) {
        if (parse_disp_ebp(a, &disp)) { byte(0x81); byte(0x85); word32((unsigned int)disp); word32((unsigned int)value); return 1; }
        if (is_symbol_text(a)) { byte(0x81); byte(0x05); add_fixup(a, 0, 0); word32((unsigned int)value); return 1; }
    }
    if (!strcmp(line, "pushl %ebp")) { byte(0x55); return 1; }
    if (!strcmp(line, "popl %ebp")) { byte(0x5d); return 1; }
    if (!strcmp(line, "pushl %eax")) { byte(0x50); return 1; }
    if (!strcmp(line, "popl %eax")) { byte(0x58); return 1; }
    if (!strcmp(line, "addl %ecx, %eax")) { byte(0x01); byte(0xc8); return 1; }
    if (!strcmp(line, "subl %ecx, %eax")) { byte(0x29); byte(0xc8); return 1; }
    if (!strcmp(line, "imull %ecx, %eax")) { byte(0x0f); byte(0xaf); byte(0xc1); return 1; }
    if (!strcmp(line, "cltd")) { byte(0x99); return 1; }
    if (!strcmp(line, "idivl %ecx")) { byte(0xf7); byte(0xf9); return 1; }
    if (!strcmp(line, "negl %eax")) { byte(0xf7); byte(0xd8); return 1; }
    if (!strcmp(line, "notl %eax")) { byte(0xf7); byte(0xd0); return 1; }
    if (!strcmp(line, "xorl %eax, %eax")) { byte(0x31); byte(0xc0); return 1; }
    if (!strcmp(line, "cmpl %ecx, %eax")) { byte(0x39); byte(0xc8); return 1; }
    if (!strcmp(line, "testl %eax, %eax")) { byte(0x85); byte(0xc0); return 1; }
    if (!strcmp(line, "movzbl %al, %eax")) { byte(0x0f); byte(0xb6); byte(0xc0); return 1; }
    if (!strcmp(line, "sete %al")) { byte(0x0f); byte(0x94); byte(0xc0); return 1; }
    if (!strcmp(line, "setne %al")) { byte(0x0f); byte(0x95); byte(0xc0); return 1; }
    if (!strcmp(line, "setl %al")) { byte(0x0f); byte(0x9c); byte(0xc0); return 1; }
    if (!strcmp(line, "setg %al")) { byte(0x0f); byte(0x9f); byte(0xc0); return 1; }
    if (!strcmp(line, "setle %al")) { byte(0x0f); byte(0x9e); byte(0xc0); return 1; }
    if (!strcmp(line, "setge %al")) { byte(0x0f); byte(0x9d); byte(0xc0); return 1; }
    if (!strncmp(line, "call ", 5) && is_symbol_text(line + 5)) { byte(0xe8); add_fixup(line + 5, 1, position() + 4); return 1; }
    if (!strncmp(line, "jmp ", 4) && is_symbol_text(line + 4)) { byte(0xe9); add_fixup(line + 4, 1, position() + 4); return 1; }
    if (!strncmp(line, "je ", 3) && is_symbol_text(line + 3)) { byte(0x0f); byte(0x84); add_fixup(line + 3, 1, position() + 4); return 1; }
    if (!strncmp(line, "jne ", 4) && is_symbol_text(line + 4)) { byte(0x0f); byte(0x85); add_fixup(line + 4, 1, position() + 4); return 1; }
    if (!strncmp(line, "jmp *", 5) && is_symbol_text(line + 5)) { byte(0xff); byte(0x25); add_fixup(line + 5, 0, 0); return 1; }
    if (!strcmp(line, "ret")) { byte(0xc3); return 1; }
    if (!strcmp(line, "hlt")) { byte(0xf4); return 1; }
    if (!strcmp(line, "int $0x80")) { byte(0xcd); byte(0x80); return 1; }
    return 0;
}
static void parse_line(char *line) {
    char *s = trim(line), *colon, *space;
    if (!*s || *s == '#') return;
    colon = strchr(s, ':');
    if (colon && colon[1] == 0) { *colon = 0; add_symbol(s, active_section, position()); return; }
    if (*s == '.') {
        if (!strncmp(s, ".text", 5)) { active_section = SEC_TEXT; return; }
        if (!strncmp(s, ".data", 5)) { active_section = SEC_DATA; return; }
        if (!strncmp(s, ".bss", 4)) { active_section = SEC_BSS; return; }
        if (!strncmp(s, ".section .rodata", 16)) { active_section = SEC_RODATA; return; }
        if (!strncmp(s, ".section .note.GNU-stack", 23) || !strncmp(s, ".globl ", 7) || !strncmp(s, ".file ", 6) || !strcmp(s, ".code32")) return;
        if (!strcmp(s, ".align 4")) { while (position() & 3u) { if (active_section == SEC_BSS) segs[SEC_BSS].length++; else byte(0); } return; }
        if (!strncmp(s, ".zero ", 6)) { long n; if (!parse_int(s + 6, &n) || n < 0) { fail("invalid .zero directive"); return; }
            if (active_section == SEC_BSS) segs[SEC_BSS].length += (size_t)n; else zeroes((size_t)n); return; }
        if (!strncmp(s, ".long ", 6)) { long n; const char *sym; if (!parse_immediate(s + 5, &n, &sym)) {
                if (!parse_int(s + 6, &n)) { fail("unsupported .long expression"); return; }
            }
            if (sym) add_fixup(sym, 0, 0); else word32((unsigned int)n); return; }
        if (!strncmp(s, ".byte ", 6)) {
            char *p = s + 6;
            while (*p) { char *end = p; long v; while (*end && *end != ',') end++; if (*end) *end++ = 0;
                if (!parse_int(trim(p), &v) || v < 0 || v > 255) { fail("invalid .byte value"); return; }
                byte((unsigned int)v); p = end;
            } return;
        }
        fail("unsupported assembler directive in Merlin output"); return;
    }
    space = strchr(s, ' '); if (space) { char *comment = strchr(space, '#'); if (comment) *comment = 0; s = trim(s); }
    if (!emit_asm_instruction(s)) { char msg[220]; snprintf(msg, sizeof(msg), "unsupported generated instruction: %.160s", s); fail(msg); }
}
static unsigned int section_base(int section, size_t text_size, size_t rodata_size, size_t data_size) {
    if (section == SEC_TEXT) return 0;
    if (section == SEC_RODATA) return (unsigned int)text_size;
    if (section == SEC_DATA) return (unsigned int)(text_size + rodata_size);
    return (unsigned int)(text_size + rodata_size + data_size);
}
static int add_import(const char *name) {
    int i; for (i = 0; i < import_count; ++i) if (!strcmp(imports[i].name, name)) return i;
    if (import_count >= MAX_IMPORTS || strlen(name) > 31) { fail("too many or overlong dynamic imports for Merlin"); return -1; }
    strncpy(imports[import_count].name, name, sizeof(imports[import_count].name) - 1);
    imports[import_count].name[sizeof(imports[import_count].name) - 1] = 0;
    active_section = SEC_DATA; imports[import_count].slot_offset = position(); zeroes(4);
    return import_count++;
}
static int write_u32(FILE *f, unsigned int x) {
    unsigned char b[4]; b[0] = (unsigned char)x; b[1] = (unsigned char)(x >> 8); b[2] = (unsigned char)(x >> 16); b[3] = (unsigned char)(x >> 24);
    return fwrite(b, 1, 4, f) == 4;
}

int ecc_write_merlin_xf(const char *assembly, const char *path, char *error, size_t error_capacity) {
    const char *p = assembly; size_t image_size, rodata_base, data_base, header_size; int i, failed_write = 0;
    FILE *out; unsigned char header[XF_HEADER_SIZE];
    memset(segs, 0, sizeof(segs)); symbol_count = fixup_count = import_count = bad = 0; active_section = SEC_TEXT;
    local_error[0] = 0;
    symbols = (Symbol *)calloc(MAX_SYMBOLS, sizeof(Symbol));
    fixups = (Fixup *)calloc(MAX_FIXUPS, sizeof(Fixup));
    imports = (Import *)calloc(MAX_IMPORTS, sizeof(Import));
    if (!symbols || !fixups || !imports) { fail("out of memory allocating Merlin assembler tables"); goto done; }
    /* Minimal Merlin CRT: main's integer return value becomes the shell retcode. */
    add_symbol(".LECC_ENTRY", SEC_TEXT, 0); byte(0xe8); add_fixup("main", 1, 5);
    byte(0x89); byte(0xc3); byte(0xb8); word32(2); byte(0xcd); byte(0x80); byte(0xf4);
    while (*p && !bad) {
        char line[1024]; size_t n = 0;
        while (*p && *p != '\n') { if (n + 1 < sizeof(line)) line[n++] = *p; p++; }
        if (*p == '\n') p++;
        line[n] = 0;
        parse_line(line);
    }
    if (!bad && symbol_index("main") < 0) fail("C program must define int main(...)");
    /* Turn unresolved external calls into import thunks, but keep object/data relocations strict. */
    for (i = 0; i < fixup_count && !bad; ++i) {
        if (fixups[i].relative && symbol_index(fixups[i].name) < 0) {
            char thunk[128]; int imp;
            imp = add_import(fixups[i].name); if (imp < 0) break;
            snprintf(thunk, sizeof(thunk), ".LECC_IMPORT_%d", imp);
            if (symbol_index(thunk) < 0) {
                active_section = SEC_TEXT; add_symbol(thunk, SEC_TEXT, position()); byte(0xff); byte(0x25);
                { char slot[128]; snprintf(slot, sizeof(slot), ".LECC_SLOT_%d", imp); add_symbol(slot, SEC_DATA, imports[imp].slot_offset); add_fixup(slot, 0, 0); }
            }
            snprintf(fixups[i].name, sizeof(fixups[i].name), "%s", thunk);
        }
    }
    if (bad) goto done;
    if (segs[SEC_BSS].length > MAX_SEGMENT) { fail("BSS exceeds Merlin's 1 MiB limit"); goto done; }
    rodata_base = segs[SEC_TEXT].length; data_base = rodata_base + segs[SEC_RODATA].length;
    image_size = data_base + segs[SEC_DATA].length;
    if (!image_size || image_size + segs[SEC_BSS].length > MAX_SEGMENT) { fail("program image is empty or exceeds Merlin's 1 MiB image limit"); goto done; }
    for (i = 0; i < fixup_count && !bad; ++i) {
        Fixup *r = &fixups[i]; int si = symbol_index(r->name); unsigned int target, value;
        if (si < 0) { char msg[220]; snprintf(msg, sizeof(msg), "unresolved symbol in generated Merlin program: %.150s", r->name); fail(msg); break; }
        target = section_base(symbols[si].section, segs[SEC_TEXT].length, segs[SEC_RODATA].length, segs[SEC_DATA].length) + (unsigned int)symbols[si].offset;
        if (r->section == SEC_TEXT) { /* address to patch within text segment */ }
        value = r->relative ? target - (unsigned int)r->next_ip : BASE_ADDRESS + target;
        if (r->offset + 4 > segs[r->section].length) { fail("internal relocation lies outside its section"); break; }
        segs[r->section].data[r->offset] = (unsigned char)value;
        segs[r->section].data[r->offset + 1] = (unsigned char)(value >> 8);
        segs[r->section].data[r->offset + 2] = (unsigned char)(value >> 16);
        segs[r->section].data[r->offset + 3] = (unsigned char)(value >> 24);
    }
    if (bad) goto done;
    out = fopen(path, "wb"); if (!out) { fail("cannot create Merlin executable output"); goto done; }
    header_size = import_count ? XF_HEADER_SIZE : 28u;
    memset(header, 0, sizeof(header)); memcpy(header, "MRLN", 4);
    if (fwrite(header, 1, header_size, out) != header_size) failed_write = 1;
    if (!failed_write && fwrite(segs[SEC_TEXT].data, 1, segs[SEC_TEXT].length, out) != segs[SEC_TEXT].length) failed_write = 1;
    if (!failed_write && fwrite(segs[SEC_RODATA].data, 1, segs[SEC_RODATA].length, out) != segs[SEC_RODATA].length) failed_write = 1;
    if (!failed_write && fwrite(segs[SEC_DATA].data, 1, segs[SEC_DATA].length, out) != segs[SEC_DATA].length) failed_write = 1;
    if (!failed_write && fseek(out, 4, SEEK_SET) == 0) {
        unsigned int version = import_count ? 2u : 1u;
        if (!write_u32(out, version) || !write_u32(out, (unsigned int)header_size) || !write_u32(out, (unsigned int)image_size) ||
            !write_u32(out, 0) || !write_u32(out, (unsigned int)segs[SEC_BSS].length) || !write_u32(out, DEFAULT_STACK)) failed_write = 1;
        if (!failed_write && import_count &&
            (!write_u32(out, (unsigned int)header_size + (unsigned int)image_size) || !write_u32(out, (unsigned int)import_count))) failed_write = 1;
    } else failed_write = 1;
    if (!failed_write && fseek(out, 0, SEEK_END) == 0) {
        for (i = 0; i < import_count; ++i) {
            char library[32] = "libc.dl", symbol[32] = {0}; size_t n = strlen(imports[i].name);
            memcpy(symbol, imports[i].name, n);
            if (fwrite(library, 1, sizeof(library), out) != sizeof(library) || fwrite(symbol, 1, sizeof(symbol), out) != sizeof(symbol) || !write_u32(out, (unsigned int)data_base + (unsigned int)imports[i].slot_offset)) { failed_write = 1; break; }
        }
    } else failed_write = 1;
    if (fclose(out) != 0) failed_write = 1;
    if (failed_write) fail("failed writing Merlin executable");
done:
    if (bad && error && error_capacity) { strncpy(error, local_error, error_capacity - 1); error[error_capacity - 1] = 0; }
    free(segs[SEC_TEXT].data); free(segs[SEC_RODATA].data); free(segs[SEC_DATA].data); free(segs[SEC_BSS].data);
    free(symbols); free(fixups); free(imports); symbols = NULL; fixups = NULL; imports = NULL;
    return !bad;
}
