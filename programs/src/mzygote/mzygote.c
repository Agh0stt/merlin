#include "merlin.h"
#include <stdio.h>
#include <string.h>

#define MZ_CONFIG_PATH "/etc/startup_programs.conf"
#define MZ_LOG_DIR "/tmp/logs"
#define MZ_CONFIG_CAPACITY 4096u
#define MZ_LINE_CAPACITY 160u
#define MZ_LIST_CAPACITY 64u

static int ensure_directory(const char *path)
{
    int type = merlin_fs_type(path);
    if (type == 2) { return 1; }
    if (type != -1) { return 0; }
    if (merlin_fs_mkdir(path) != 1) { return 0; }
    return merlin_fs_type(path) == 2;
}

static int join_child_path(char *out, unsigned int capacity,
    const char *directory, const char *child)
{
    unsigned int dir_length = (unsigned int)strlen(directory);
    unsigned int child_length = (unsigned int)strlen(child);
    unsigned int need = dir_length + 1u + child_length + 1u;
    unsigned int i;
    if (out == 0 || directory == 0 || child == 0 || need > capacity ||
        need > 32u || child_length == 0 || strchr(child, '/') != 0 ||
        strchr(child, '\\') != 0 || strcmp(child, ".") == 0 ||
        strcmp(child, "..") == 0) { return 0; }
    for (i = 0; i < dir_length; ++i) { out[i] = directory[i]; }
    out[dir_length] = '/';
    for (i = 0; i < child_length; ++i) { out[dir_length + 1u + i] = child[i]; }
    out[dir_length + 1u + child_length] = '\0';
    return 1;
}

/* MerlinFS limits a directory listing to 64 entries per request. Re-list
   after each full batch so cleanup remains correct even when more files were
   left by a previous boot. Nested directories are emptied before removal. */
static int clear_directory(const char *directory, unsigned int depth)
{
    merlin_file_entry entries[MZ_LIST_CAPACITY];
    unsigned int pass;
    if (depth > 4u) { return 0; }
    for (pass = 0; pass < 256u; ++pass) {
        int count = merlin_fs_list(directory, entries, MZ_LIST_CAPACITY);
        int removed = 0;
        int i;
        if (count < 0) { return 0; }
        if (count == 0) { return 1; }
        for (i = 0; i < count; ++i) {
            char path[32];
            int is_directory = (entries[i].flags & 1u) != 0;
            if (!join_child_path(path, sizeof(path), directory, entries[i].name)) {
                return 0;
            }
            if (is_directory) {
                if (!clear_directory(path, depth + 1u)) { return 0; }
            }
            if (merlin_fs_remove(path, is_directory) == 1) { ++removed; }
        }
        if (removed == 0) { return 0; }
    }
    return 0;
}

static char *skip_space(char *text)
{
    while (*text == ' ' || *text == '\t') { ++text; }
    return text;
}

static char *take_token(char **cursor)
{
    char *start = skip_space(*cursor);
    char *end = start;
    while (*end != '\0' && *end != ' ' && *end != '\t') { ++end; }
    if (*end != '\0') {
        *end = '\0';
        *cursor = end + 1;
    } else {
        *cursor = end;
    }
    return start;
}

static int make_default_log_path(const char *program, char *out, unsigned int cap)
{
    const char *base = strrchr(program, '/');
    unsigned int name_length;
    unsigned int i;
    if (base != 0) { ++base; } else { base = program; }
    name_length = (unsigned int)strlen(base);
    if (name_length >= 3u && strcmp(base + name_length - 3u, ".xf") == 0) {
        name_length -= 3u;
    }
    /* /tmp/logs/ + name + .log must fit MerlinFS's 31-byte path limit. */
    if (name_length == 0 || name_length > 17u || cap < 32u) { return 0; }
    memcpy(out, "/tmp/logs/", 10u);
    for (i = 0; i < name_length; ++i) { out[10u + i] = base[i]; }
    memcpy(out + 10u + name_length, ".log", 5u);
    return 1;
}

static int start_service_line(char *line, unsigned int line_number)
{
    char *cursor = skip_space(line);
    char *program;
    char *background;
    char *log_token;
    char log_path[32];
    int pid;
    if (*cursor == '\0' || *cursor == '#') { return 1; }
    program = take_token(&cursor);
    background = take_token(&cursor);
    log_token = take_token(&cursor);
    cursor = skip_space(cursor);
    if (program[0] == '\0' || background[0] == '\0' || *cursor != '\0' ||
        strcmp(background, "RUN_IN_BG_AS_PROC=1") != 0) {
        printf("MZygote: config line %u is invalid; expected a background service entry\n",
            line_number);
        return 0;
    }
    if (log_token[0] == '\0') {
        if (!make_default_log_path(program, log_path, sizeof(log_path))) {
            printf("MZygote: config line %u has a service name too long for a default log\n",
                line_number);
            return 0;
        }
    } else {
        unsigned int length;
        if (strncmp(log_token, "LOG=", 4u) != 0) {
            printf("MZygote: config line %u has an invalid log option\n", line_number);
            return 0;
        }
        length = (unsigned int)strlen(log_token + 4);
        if (length == 0 || length > 31u) {
            printf("MZygote: config line %u has an invalid log path length\n", line_number);
            return 0;
        }
        memcpy(log_path, log_token + 4, length + 1u);
    }
    if (strcmp(log_path, "/dev/null") != 0 && strncmp(log_path, MZ_LOG_DIR "/", 10u) != 0) {
        printf("MZygote: config line %u log path must be under /tmp/logs or /dev/null\n",
            line_number);
        return 0;
    }
    pid = merlin_spawn_service(program, log_path);
    if (pid < 0) {
        printf("MZygote: failed to start %s (error %d)\n", program, pid);
        return 0;
    }
    printf("MZygote: started %s as PID %d, log=%s\n", program, pid, log_path);
    return 1;
}

static int load_startup_services(void)
{
    char config[MZ_CONFIG_CAPACITY + 1u];
    char line[MZ_LINE_CAPACITY];
    int bytes = merlin_fs_read(MZ_CONFIG_PATH, config, MZ_CONFIG_CAPACITY);
    unsigned int line_length = 0;
    unsigned int line_number = 1;
    unsigned int i;
    int line_too_long = 0;
    int started = 0;
    int errors = 0;
    if (bytes < 0) {
        printf("MZygote: cannot read %s\n", MZ_CONFIG_PATH);
        return -1;
    }
    if ((unsigned int)bytes == MZ_CONFIG_CAPACITY) {
        printf("MZygote: %s is too large (limit %u bytes)\n",
            MZ_CONFIG_PATH, MZ_CONFIG_CAPACITY - 1u);
        return -1;
    }
    config[bytes] = '\0';
    for (i = 0; i <= (unsigned int)bytes; ++i) {
        char c = (i == (unsigned int)bytes) ? '\n' : config[i];
        if (c == '\n') {
            line[line_length] = '\0';
            if (line_too_long) {
                printf("MZygote: config line %u exceeds %u characters\n",
                    line_number, MZ_LINE_CAPACITY - 1u);
                ++errors;
            } else {
                unsigned int n = line_length;
                if (n != 0 && line[n - 1u] == '\r') { line[n - 1u] = '\0'; }
                if (start_service_line(line, line_number)) {
                    char *first = skip_space(line);
                    if (*first != '\0' && *first != '#') { ++started; }
                } else {
                    ++errors;
                }
            }
            line_length = 0;
            line_too_long = 0;
            ++line_number;
        } else if (line_length + 1u < MZ_LINE_CAPACITY) {
            line[line_length++] = c;
        } else {
            line_too_long = 1;
        }
    }
    printf("MZygote: startup complete: %d service(s) started, %d invalid entr(y/ies)\n",
        started, errors);
    return errors == 0 ? started : -errors;
}

int main(void)
{
    int started;
    printf("MZygote (MerlinZygote) starting\n");
    if (!ensure_directory("/tmp") || !ensure_directory(MZ_LOG_DIR)) {
        printf("MZygote: cannot create /tmp/logs; startup services were not launched\n");
        for (;;) { merlin_sleep_ms(1000); }
    }
    if (!clear_directory(MZ_LOG_DIR, 0u)) {
        printf("MZygote: could not clear old ephemeral logs; startup services were not launched\n");
        for (;;) { merlin_sleep_ms(1000); }
    }
    started = load_startup_services();
    if (started < 0) {
        printf("MZygote: startup configuration had errors; valid earlier services remain running\n");
    }
    /* MZygote stays resident as MerlinOS's background service host. */
    for (;;) { merlin_sleep_ms(1000); }
}
