#include "merlin.h"
#include "stdio.h"
#include "sha256.h"

#define PAK_INDEX_PATH "/home/pget.db"
#define PAK_CONFIG_PATH "/etc/pget.conf"
#define PAK_INSTALLED_PATH "/etc/installed.cfg"
#define PAK_TEMP_PATH "/home/pget.xins"
#define PAK_INDEX_LIMIT 65535u
#define PAK_RECORD_LIMIT 65535u
#define PAK_PACKAGE_LIMIT 128u
#define PAK_PATHS_CAP 2048u

typedef struct pak_package {
    char name[32];
    char version[32];
    char file[32];
    char sha256[65];
    char paths[PAK_PATHS_CAP];
} pak_package;

static int text_equal_n(const char *a, const char *b, unsigned int n)
{
    unsigned int i;
    for (i = 0; i < n; i++) { if (a[i] != b[i]) { return 0; } }
    return 1;
}

static int text_equal_ci_n(const char *a, const char *b, unsigned int n)
{
    unsigned int i;
    for (i = 0; i < n; i++) {
        int ca = (unsigned char)a[i];
        int cb = (unsigned char)b[i];
        if (ca >= 'A' && ca <= 'Z') { ca += 'a' - 'A'; }
        if (cb >= 'A' && cb <= 'Z') { cb += 'a' - 'A'; }
        if (ca != cb) { return 0; }
    }
    return 1;
}

static int text_contains_ci(const char *text, const char *query)
{
    unsigned int text_length = strlen(text);
    unsigned int query_length = strlen(query);
    unsigned int i;
    if (query_length == 0) { return 1; }
    if (query_length > text_length) { return 0; }
    for (i = 0; i <= text_length - query_length; i++) {
        if (text_equal_ci_n(text + i, query, query_length)) { return 1; }
    }
    return 0;
}

static unsigned int text_length_n(const char *text, unsigned int limit)
{
    unsigned int n = 0;
    while (n < limit && text[n] != '\0') { n++; }
    return n;
}

static char g_line_buffer[4097];

static int field_copy(char *destination, unsigned int capacity,
    const char *source, unsigned int length)
{
    unsigned int i;
    if (capacity == 0 || length == 0 || length >= capacity) { return 0; }
    for (i = 0; i < length; i++) { destination[i] = source[i]; }
    destination[length] = '\0';
    return 1;
}

static int package_name_valid(const char *name)
{
    unsigned int i;
    unsigned int length = text_length_n(name, 32);
    if (length == 0 || length >= 32) { return 0; }
    for (i = 0; i < length; i++) {
        char c = name[i];
        if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') ||
            c == '-' || c == '_' || c == '.' || c == '+')) { return 0; }
    }
    return 1;
}

static int version_valid(const char *version)
{
    unsigned int i;
    unsigned int length = text_length_n(version, 32);
    unsigned int component = 0;
    int previous_dot = 1;
    if (length == 0 || length >= 32) { return 0; }
    for (i = 0; i < length; i++) {
        if (version[i] == '.') {
            if (previous_dot) { return 0; }
            previous_dot = 1;
            component = 0;
        } else if (version[i] >= '0' && version[i] <= '9') {
            unsigned int digit = (unsigned int)(version[i] - '0');
            if (component > (0x7FFFFFFFu - digit) / 10u) { return 0; }
            component = component * 10u + digit;
            previous_dot = 0;
        } else { return 0; }
    }
    return !previous_dot;
}

static int filename_valid(const char *name)
{
    unsigned int i;
    unsigned int length = text_length_n(name, 32);
    if (length < 6 || length >= 32 ||
        !text_equal_n(name + length - 5, ".xins", 5)) { return 0; }
    for (i = 0; i < length; i++) {
        char c = name[i];
        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
            (c >= '0' && c <= '9') || c == '-' || c == '_' || c == '.')) {
            return 0;
        }
    }
    return 1;
}

static int path_valid(const char *path)
{
    unsigned int length = text_length_n(path, 32);
    unsigned int i;
    if (length < 2 || length >= 32 || path[0] != '/' ||
        path[length - 1] == '/') { return 0; }
    for (i = 0; i < length; i++) {
        if ((unsigned char)path[i] <= 32 || path[i] == '|' || path[i] == ',') { return 0; }
        if (path[i] == '.' && i + 1 < length && path[i + 1] == '.') {
            int left = (i == 0 || path[i - 1] == '/');
            int right = (i + 2 == length || path[i + 2] == '/');
            if (left && right) { return 0; }
        }
    }
    if (strcmp(path, "/") == 0 || strcmp(path, PAK_INSTALLED_PATH) == 0 ||
        strcmp(path, PAK_CONFIG_PATH) == 0 || strcmp(path, PAK_INDEX_PATH) == 0 ||
        strcmp(path, PAK_TEMP_PATH) == 0 || strcmp(path, "/bin/pget.xf") == 0) {
        return 0;
    }
    return 1;
}

static int paths_valid(const char *paths)
{
    unsigned int length = text_length_n(paths, PAK_PATHS_CAP);
    unsigned int start = 0;
    unsigned int i;
    if (length == 0 || length >= PAK_PATHS_CAP) { return 0; }
    for (i = 0; i <= length; i++) {
        if (i == length || paths[i] == ',') {
            char path[32];
            if (i == start || !field_copy(path, sizeof(path), paths + start, i - start) ||
                !path_valid(path)) { return 0; }
            start = i + 1;
        }
    }
    return 1;
}

static int hash_valid(const char *hash)
{
    unsigned int i;
    if (text_length_n(hash, 65) != 64) { return 0; }
    for (i = 0; i < 64; i++) {
        char c = hash[i];
        if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') ||
            (c >= 'A' && c <= 'F'))) { return 0; }
    }
    return 1;
}

static int parse_package_line(const char *line, unsigned int length,
    pak_package *package)
{
    unsigned int starts[5];
    unsigned int sizes[5];
    unsigned int field = 0;
    unsigned int start = 0;
    unsigned int i;
    if (length == 0 || length > 4096) { return 0; }
    for (i = 0; i <= length; i++) {
        if (i == length || line[i] == '|') {
            if (field >= 5 || i == start) { return 0; }
            starts[field] = start;
            sizes[field] = i - start;
            field++;
            start = i + 1;
        }
    }
    if (field != 5 || !field_copy(package->name, sizeof(package->name),
        line + starts[0], sizes[0]) ||
        !field_copy(package->version, sizeof(package->version),
        line + starts[1], sizes[1]) ||
        !field_copy(package->file, sizeof(package->file),
        line + starts[2], sizes[2]) ||
        !field_copy(package->sha256, sizeof(package->sha256),
        line + starts[3], sizes[3]) ||
        !field_copy(package->paths, sizeof(package->paths),
        line + starts[4], sizes[4])) { return 0; }
    return package_name_valid(package->name) && version_valid(package->version) &&
        filename_valid(package->file) && hash_valid(package->sha256) &&
        paths_valid(package->paths);
}

static char *line_next(char **cursor)
{
    const char *line;
    unsigned int length = 0;
    if (cursor == 0 || *cursor == 0 || **cursor == '\0') { return 0; }
    line = *cursor;
    while (line[length] != '\0' && line[length] != '\n') { length++; }
    *cursor = (char *)(line + length + (line[length] == '\n' ? 1u : 0u));
    if (length > 0 && line[length - 1] == '\r') { length--; }
    if (length > 4096u) {
        g_line_buffer[0] = 1;
        g_line_buffer[1] = '\0';
        return g_line_buffer;
    }
    memcpy(g_line_buffer, line, length);
    g_line_buffer[length] = '\0';
    return g_line_buffer;
}

static int file_read_alloc(const char *path, unsigned int capacity,
    char **data_out, unsigned int *length_out)
{
    char *data = (char *)malloc(capacity + 1u);
    int length;
    if (data == 0) { return 0; }
    length = merlin_fs_read(path, data, capacity);
    if (length < 0 || (unsigned int)length > capacity) {
        free(data);
        return 0;
    }
    data[length] = '\0';
    *data_out = data;
    *length_out = (unsigned int)length;
    return 1;
}

static int file_write_all(const char *path, const void *data,
    unsigned int length)
{
    int fd = merlin_fd_open(path, MERLIN_FD_WRITE | MERLIN_FD_CREATE | MERLIN_FD_TRUNC);
    const unsigned char *bytes = (const unsigned char *)data;
    unsigned int offset = 0;
    int ok = 1;
    if (fd < 0) { return 0; }
    while (offset < length) {
        unsigned int count = length - offset;
        int written;
        if (count > 4096u) { count = 4096u; }
        written = merlin_fd_write(fd, bytes + offset, count);
        if (written <= 0 || (unsigned int)written > count) { ok = 0; break; }
        offset += (unsigned int)written;
    }
    if (merlin_fd_close(fd) < 0) { ok = 0; }
    return ok;
}

static int append_text(char *out, unsigned int capacity,
    unsigned int *length, const char *text, unsigned int count)
{
    unsigned int i;
    if (*length > capacity || count > capacity - *length) { return 0; }
    for (i = 0; i < count; i++) { out[*length + i] = text[i]; }
    *length += count;
    return 1;
}

static int pget_url_is_https(const char *url)
{
    return text_equal_ci_n(url, "https://", 8);
}

static int pget_http_get(const char *url, void *body,
    unsigned int capacity, int *status)
{
    if (pget_url_is_https(url)) {
        return merlin_https_get(url, body, capacity, status);
    }
    return merlin_http_get(url, body, capacity, status);
}

static void pget_report_download_error(const char *operation,
    const char *url, int status, int result)
{
    int tls_error = pget_url_is_https(url) ? merlin_tls_last_error_code() : 0;
    if (tls_error != 0) {
        printf("pget: %s (HTTP %d; %s; Mbed TLS %d: %s)\n",
            operation, status, merlin_http_error_string(result), tls_error,
            merlin_tls_last_error_message());
    } else {
        printf("pget: %s (HTTP %d, error %d)\n", operation, status, result);
    }
}

static int config_repo(char *repo, unsigned int capacity)
{
    char *config;
    unsigned int size;
    char *cursor;
    char *line;
    if (!file_read_alloc(PAK_CONFIG_PATH, 1024, &config, &size)) { return 0; }
    cursor = config;
    while ((line = line_next(&cursor)) != 0) {
        unsigned int n = text_length_n(line, 1024);
        if (n > 5 && text_equal_n(line, "repo=", 5)) {
            unsigned int value_length = n - 5;
            int ok = value_length < capacity && value_length > 0;
            if (ok) {
                memcpy(repo, line + 5, value_length);
                repo[value_length] = '\0';
            }
            free(config);
            return ok;
        }
    }
    free(config);
    return 0;
}

static int save_repo(const char *repo)
{
    char config[512];
    unsigned int length = 0;
    unsigned int repo_length = strlen(repo);
    if (repo_length < 7 || repo_length > 450 ||
        (!text_equal_ci_n(repo, "http://", 7) &&
         !text_equal_ci_n(repo, "https://", 8))) { return 0; }
    if (!append_text(config, sizeof(config), &length, "repo=", 5) ||
        !append_text(config, sizeof(config), &length, repo, repo_length) ||
        !append_text(config, sizeof(config), &length, "\n", 1)) { return 0; }
    return file_write_all(PAK_CONFIG_PATH, config, length);
}

static int build_url(char *url, unsigned int capacity, const char *repo,
    const char *file)
{
    unsigned int length = strlen(repo);
    unsigned int file_length = strlen(file);
    unsigned int i;
    if (length + file_length + 2 >= capacity) { return 0; }
    memcpy(url, repo, length);
    if (length > 0 && repo[length - 1] != '/') { url[length++] = '/'; }
    for (i = 0; i < file_length; i++) { url[length++] = file[i]; }
    url[length] = '\0';
    return 1;
}

static int index_valid(char *index)
{
    char *cursor = index;
    char *line = line_next(&cursor);
    unsigned int package_count = 0;
    char *previous[PAK_PACKAGE_LIMIT];
    unsigned int previous_count = 0;
    if (line == 0 || strcmp(line, "MERLIN-PAK/1") != 0) { return 0; }
    while ((line = line_next(&cursor)) != 0) {
        pak_package package;
        unsigned int i;
        unsigned int line_length = strlen(line);
        if (line_length == 0 || line[0] == '#') { continue; }
        if (!parse_package_line(line, line_length, &package) ||
            ++package_count > PAK_PACKAGE_LIMIT) { return 0; }
        for (i = 0; i < previous_count; i++) {
            if (strcmp(previous[i], package.name) == 0) { return 0; }
        }
        previous[previous_count] = (char *)malloc(strlen(package.name) + 1u);
        if (previous[previous_count] == 0) {
            while (previous_count > 0) { free(previous[--previous_count]); }
            return 0;
        }
        strcpy(previous[previous_count++], package.name);
    }
    while (previous_count > 0) { free(previous[--previous_count]); }
    return 1;
}

static int command_update(void)
{
    char repo[480];
    char url[700];
    char *index = (char *)malloc(PAK_INDEX_LIMIT + 1u);
    int status = 0;
    int bytes;
    if (index == 0) { puts("pget: out of memory"); return 1; }
    if (!config_repo(repo, sizeof(repo))) {
    puts("pget: repository is not configured; use pget repo https://host/path");
        free(index);
        return 1;
    }
    if (!build_url(url, sizeof(url), repo, "index.pak")) {
        puts("pget: repository URL is too long");
        free(index);
        return 1;
    }
    printf("Fetching %s\n", url);
    bytes = pget_http_get(url, index, PAK_INDEX_LIMIT, &status);
    if (bytes < 0 || status != 200) {
        pget_report_download_error("index download failed", url, status, bytes);
        free(index);
        return 1;
    }
    index[bytes] = '\0';
    if (!index_valid(index)) {
        puts("pget: repository index is invalid or unsupported");
        free(index);
        return 1;
    }
    if (!file_write_all(PAK_INDEX_PATH, index, (unsigned int)bytes)) {
        puts("pget: could not save the package index to /home/pget.db");
        free(index);
        return 1;
    }
    printf("Package index updated (%d bytes).\n", bytes);
    free(index);
    return 0;
}

static int find_package(char *index, const char *name, pak_package *found)
{
    char *cursor = index;
    char *line = line_next(&cursor);
    while ((line = line_next(&cursor)) != 0) {
        pak_package package;
        unsigned int length = strlen(line);
        if (length == 0 || line[0] == '#') { continue; }
        if (parse_package_line(line, length, &package) &&
            strcmp(package.name, name) == 0) {
            *found = package;
            return 1;
        }
    }
    return 0;
}

static int installed_header_valid(const char *text)
{
    return (text_length_n(text, 19) == 19 &&
        text_equal_n(text, "MERLIN-INSTALLED/1\n", 19)) ||
        strcmp(text, "MERLIN-INSTALLED/1") == 0;
}

static int installed_valid(char *installed)
{
    char *cursor = installed;
    char *line = line_next(&cursor);
    char *names[PAK_PACKAGE_LIMIT];
    unsigned int count = 0;
    if (line == 0 || strcmp(line, "MERLIN-INSTALLED/1") != 0) { return 0; }
    while ((line = line_next(&cursor)) != 0) {
        pak_package package;
        unsigned int i;
        unsigned int length = strlen(line);
        if (length == 0 || line[0] == '#') { continue; }
        if (!parse_package_line(line, length, &package) || count >= PAK_PACKAGE_LIMIT) {
            while (count > 0) { free(names[--count]); }
            return 0;
        }
        for (i = 0; i < count; i++) {
            if (strcmp(names[i], package.name) == 0) {
                while (count > 0) { free(names[--count]); }
                return 0;
            }
        }
        names[count] = (char *)malloc(strlen(package.name) + 1u);
        if (names[count] == 0) {
            while (count > 0) { free(names[--count]); }
            return 0;
        }
        strcpy(names[count++], package.name);
    }
    while (count > 0) { free(names[--count]); }
    return 1;
}

static int version_compare(const char *left, const char *right)
{
    unsigned int a = 0;
    unsigned int b = 0;
    for (;;) {
        unsigned int av = 0;
        unsigned int bv = 0;
        while (left[a] >= '0' && left[a] <= '9') { av = av * 10u + (unsigned int)(left[a++] - '0'); }
        while (right[b] >= '0' && right[b] <= '9') { bv = bv * 10u + (unsigned int)(right[b++] - '0'); }
        if (av < bv) { return -1; }
        if (av > bv) { return 1; }
        if (left[a] == '.') { a++; }
        if (right[b] == '.') { b++; }
        if (left[a] == '\0' && right[b] == '\0') { return 0; }
        if (left[a] == '\0') {
            while (right[b] == '0' || right[b] == '.') { b++; }
            return right[b] == '\0' ? 0 : -1;
        }
        if (right[b] == '\0') {
            while (left[a] == '0' || left[a] == '.') { a++; }
            return left[a] == '\0' ? 0 : 1;
        }
    }
}

static int path_in_list(const char *paths, const char *wanted)
{
    unsigned int start = 0;
    unsigned int length = strlen(paths);
    unsigned int i;
    for (i = 0; i <= length; i++) {
        if (i == length || paths[i] == ',') {
            if (i - start == strlen(wanted) &&
                text_equal_n(paths + start, wanted, i - start)) { return 1; }
            start = i + 1;
        }
    }
    return 0;
}

static int installed_find(char *installed, const char *name,
    pak_package *found)
{
    char *cursor = installed;
    char *line = line_next(&cursor);
    while ((line = line_next(&cursor)) != 0) {
        pak_package package;
        unsigned int length = strlen(line);
        if (length == 0 || line[0] == '#') { continue; }
        if (parse_package_line(line, length, &package) &&
            strcmp(package.name, name) == 0) {
            *found = package;
            return 1;
        }
    }
    return 0;
}

static int append_unique_paths(char *result, unsigned int capacity,
    unsigned int *length, const char *source)
{
    unsigned int start = 0;
    unsigned int source_length = strlen(source);
    unsigned int i;
    for (i = 0; i <= source_length; i++) {
        if (i == source_length || source[i] == ',') {
            char path[32];
            unsigned int size = i - start;
            if (!field_copy(path, sizeof(path), source + start, size)) { return 0; }
            if (!path_in_list(result, path)) {
                if (capacity == 0 ||
                    (*length != 0 && !append_text(result, capacity - 1u, length, ",", 1)) ||
                    !append_text(result, capacity - 1u, length, path, size)) { return 0; }
                result[*length] = '\0';
            }
            start = i + 1;
        }
    }
    return 1;
}

static int update_installed_record(const pak_package *package)
{
    char *installed = 0;
    unsigned int installed_size = 0;
    char *output;
    unsigned int output_length = 0;
    unsigned int paths_length = 0;
    char paths[PAK_PATHS_CAP];
    char *cursor;
    char *line;
    pak_package old;
    int have_old = 0;
    unsigned int capacity = PAK_RECORD_LIMIT;
    output = (char *)malloc(capacity + 1u);
    if (output == 0) { return 0; }
    if (file_read_alloc(PAK_INSTALLED_PATH, capacity, &installed, &installed_size)) {
        if (!installed_valid(installed)) {
            puts("pget: /etc/installed.cfg has an unknown format");
            free(installed); free(output); return 0;
        }
        have_old = installed_find(installed, package->name, &old);
    } else {
        if (merlin_fs_type(PAK_INSTALLED_PATH) != -1) {
            puts("pget: could not read /etc/installed.cfg");
            free(output); return 0;
        }
        installed = (char *)malloc(1);
        if (installed == 0) { free(output); return 0; }
        installed[0] = '\0';
    }
    paths[0] = '\0';
    if (have_old && !append_unique_paths(paths, sizeof(paths), &paths_length, old.paths)) {
        free(installed); free(output); return 0;
    }
    if (!append_unique_paths(paths, sizeof(paths), &paths_length, package->paths)) {
        free(installed); free(output); return 0;
    }
    if (!append_text(output, capacity, &output_length, "MERLIN-INSTALLED/1\n", 19)) {
        free(installed); free(output); return 0;
    }
    cursor = installed;
    line = line_next(&cursor);
    while ((line = line_next(&cursor)) != 0) {
        pak_package current;
        unsigned int length = strlen(line);
        if (length == 0 || line[0] == '#') { continue; }
        if (parse_package_line(line, length, &current) &&
            strcmp(current.name, package->name) == 0) { continue; }
        if (!append_text(output, capacity, &output_length, line, length) ||
            !append_text(output, capacity, &output_length, "\n", 1)) {
            free(installed); free(output); return 0;
        }
    }
    if (!append_text(output, capacity, &output_length, package->name, strlen(package->name)) ||
        !append_text(output, capacity, &output_length, "|", 1) ||
        !append_text(output, capacity, &output_length, package->version, strlen(package->version)) ||
        !append_text(output, capacity, &output_length, "|", 1) ||
        !append_text(output, capacity, &output_length, package->file, strlen(package->file)) ||
        !append_text(output, capacity, &output_length, "|", 1) ||
        !append_text(output, capacity, &output_length, package->sha256, 64) ||
        !append_text(output, capacity, &output_length, "|", 1) ||
        !append_text(output, capacity, &output_length, paths, paths_length) ||
        !append_text(output, capacity, &output_length, "\n", 1)) {
        free(installed); free(output); return 0;
    }
    output[output_length] = '\0';
    if (!file_write_all(PAK_INSTALLED_PATH, output, output_length)) {
        free(installed); free(output); return 0;
    }
    free(installed);
    free(output);
    return 1;
}

static int install_package(const pak_package *package)
{
    char repo[480];
    char url[700];
    unsigned char *image = (unsigned char *)malloc(1048576u);
    char actual_hash[65];
    int status = 0;
    int bytes;
    int pid;
    int exit_status = -1;
    if (image == 0) { puts("pget: out of memory"); return 1; }
    if (!config_repo(repo, sizeof(repo)) || !build_url(url, sizeof(url), repo, package->file)) {
        puts("pget: repository config is missing or URL is too long");
        free(image); return 1;
    }
    printf("Downloading %s %s\n", package->name, package->version);
    bytes = pget_http_get(url, image, 1048576u, &status);
    if (bytes <= 0 || status != 200) {
        pget_report_download_error("package download failed", url, status, bytes);
        free(image); return 1;
    }
    merlin_sha256_hex(image, (unsigned int)bytes, actual_hash);
    if (!text_equal_ci_n(actual_hash, package->sha256, 64)) {
        puts("pget: SHA-256 mismatch; refusing to execute this installer");
        free(image); return 1;
    }
    if (!file_write_all(PAK_TEMP_PATH, image, (unsigned int)bytes)) {
        puts("pget: could not save verified installer to /home/pget.xins");
        free(image); return 1;
    }
    free(image);
    puts("SHA-256 verified; starting installer.");
    pid = merlin_spawn_waitable(PAK_TEMP_PATH, 0);
    if (pid <= 0 || merlin_waitpid(pid, &exit_status) <= 0) {
        merlin_fs_remove(PAK_TEMP_PATH, 0);
        puts("pget: could not start or wait for the .xins installer");
        return 1;
    }
    merlin_fs_remove(PAK_TEMP_PATH, 0);
    if (exit_status != 0) {
        printf("pget: installer exited with status %d; package not recorded\n", exit_status);
        return 1;
    }
    if (!update_installed_record(package)) {
        puts("pget: installer succeeded, but could not update /etc/installed.cfg");
        return 1;
    }
    printf("Installed %s %s.\n", package->name, package->version);
    return 0;
}

static int command_search(const char *query)
{
    char *index;
    unsigned int size;
    char *cursor;
    char *line;
    unsigned int matches = 0;
    if (!file_read_alloc(PAK_INDEX_PATH, PAK_INDEX_LIMIT, &index, &size)) {
        puts("pget: no valid local index; run pget update first");
        return 1;
    }
    if (!index_valid(index)) {
        puts("pget: no valid local index; run pget update first");
        free(index); return 1;
    }
    cursor = index;
    line = line_next(&cursor);
    while ((line = line_next(&cursor)) != 0) {
        pak_package package;
        unsigned int length = strlen(line);
        if (length == 0 || line[0] == '#') { continue; }
        if (parse_package_line(line, length, &package) &&
            (text_contains_ci(package.name, query) || strcmp(query, "*") == 0)) {
            printf("%-24s %s\n", package.name, package.version);
            matches++;
        }
    }
    if (matches == 0) { puts("No matching packages."); }
    free(index);
    return 0;
}

static int command_install(const char *name, int update_first)
{
    char *index;
    unsigned int size;
    pak_package package;
    if (!package_name_valid(name)) { puts("pget: invalid package name"); return 2; }
    if (update_first && command_update() != 0) { return 1; }
    if (!file_read_alloc(PAK_INDEX_PATH, PAK_INDEX_LIMIT, &index, &size)) {
        puts("pget: no valid local index; run pget update first");
        return 1;
    }
    if (!index_valid(index)) {
        puts("pget: no valid local index; run pget update first");
        free(index); return 1;
    }
    if (!find_package(index, name, &package)) {
        printf("pget: package '%s' is not in the index\n", name);
        free(index); return 1;
    }
    free(index);
    return install_package(&package);
}

static int package_is_shared(char *installed, const char *except_name,
    const char *path)
{
    char *cursor = installed;
    char *line = line_next(&cursor);
    while ((line = line_next(&cursor)) != 0) {
        pak_package package;
        unsigned int length = strlen(line);
        if (length == 0 || line[0] == '#') { continue; }
        if (parse_package_line(line, length, &package) &&
            strcmp(package.name, except_name) != 0 && path_in_list(package.paths, path)) {
            return 1;
        }
    }
    return 0;
}

static int command_uninstall(const char *name)
{
    char *installed;
    unsigned int size;
    pak_package package;
    char *cursor;
    char *line;
    char *output;
    unsigned int out_length = 0;
    unsigned int out_capacity = PAK_RECORD_LIMIT;
    unsigned int start = 0;
    unsigned int paths_length;
    unsigned int i;
    if (!package_name_valid(name)) { puts("pget: invalid package name"); return 2; }
    if (!file_read_alloc(PAK_INSTALLED_PATH, PAK_RECORD_LIMIT,
        &installed, &size) || !installed_valid(installed)) {
        puts("pget: installed-package database is missing or invalid");
        return 1;
    }
    if (!installed_find(installed, name, &package)) {
        printf("pget: package '%s' is not installed\n", name);
        free(installed); return 1;
    }
    output = (char *)malloc(out_capacity + 1u);
    if (output == 0) { free(installed); return 1; }
    paths_length = strlen(package.paths);
    for (i = 0; i <= paths_length; i++) {
        if (i == paths_length || package.paths[i] == ',') {
            char path[32];
            if (!field_copy(path, sizeof(path), package.paths + start, i - start)) {
                free(installed); free(output); return 1;
            }
            if (!package_is_shared(installed, name, path)) {
                int type = merlin_fs_type(path);
                if (type == 1 && merlin_fs_remove(path, 0) != 1) {
                    printf("pget: could not remove owned file %s; database unchanged\n", path);
                    free(installed); free(output); return 1;
                }
                if (type != -1 && type != 1) {
                    printf("pget: owned path %s is not a regular file\n", path);
                    free(installed); free(output); return 1;
                }
            }
            start = i + 1;
        }
    }
    cursor = installed;
    line = line_next(&cursor);
    if (!append_text(output, out_capacity, &out_length, "MERLIN-INSTALLED/1\n", 19)) {
        free(installed); free(output); return 1;
    }
    while ((line = line_next(&cursor)) != 0) {
        pak_package current;
        unsigned int length = strlen(line);
        if (length == 0 || line[0] == '#') { continue; }
        if (parse_package_line(line, length, &current) && strcmp(current.name, name) == 0) { continue; }
        if (!append_text(output, out_capacity, &out_length, line, length) ||
            !append_text(output, out_capacity, &out_length, "\n", 1)) {
            free(installed); free(output); return 1;
        }
    }
    output[out_length] = '\0';
    if (!file_write_all(PAK_INSTALLED_PATH, output, out_length)) {
        puts("pget: files removed, but could not update installed database");
        free(installed); free(output); return 1;
    }
    printf("Uninstalled %s.\n", name);
    free(installed); free(output);
    return 0;
}

static int command_list(void)
{
    char *installed;
    unsigned int size;
    char *cursor;
    char *line;
    unsigned int count = 0;
    if (!file_read_alloc(PAK_INSTALLED_PATH, PAK_RECORD_LIMIT,
        &installed, &size) || !installed_valid(installed)) {
        puts("pget: installed-package database is missing or invalid");
        return 1;
    }
    cursor = installed;
    line = line_next(&cursor);
    while ((line = line_next(&cursor)) != 0) {
        pak_package package;
        if (parse_package_line(line, strlen(line), &package)) {
            printf("%-24s %s\n", package.name, package.version);
            count++;
        }
    }
    if (count == 0) { puts("No PGet packages installed."); }
    free(installed);
    return 0;
}

static int command_upgrade(void)
{
    char *installed = 0;
    char *index = 0;
    unsigned int installed_size;
    unsigned int index_size;
    char names[PAK_PACKAGE_LIMIT][32];
    char versions[PAK_PACKAGE_LIMIT][32];
    unsigned int count = 0;
    char *cursor;
    char *line;
    unsigned int i;
    int failed = 0;
    if (command_update() != 0) { return 1; }
    if (!file_read_alloc(PAK_INSTALLED_PATH, PAK_RECORD_LIMIT,
        &installed, &installed_size) || !installed_header_valid(installed) ||
        !file_read_alloc(PAK_INDEX_PATH, PAK_INDEX_LIMIT, &index, &index_size) ||
        !installed_valid(installed)) {
        puts("pget: installed database or package index is invalid");
        if (installed != 0) { free(installed); }
        if (index != 0) { free(index); }
        return 1;
    }
    if (!index_valid(index)) {
        puts("pget: installed database or package index is invalid");
        free(installed); free(index); return 1;
    }
    cursor = installed;
    line = line_next(&cursor);
    while ((line = line_next(&cursor)) != 0) {
        pak_package package;
        if (parse_package_line(line, strlen(line), &package) && count < PAK_PACKAGE_LIMIT) {
            strcpy(names[count], package.name);
            strcpy(versions[count], package.version);
            count++;
        }
    }
    free(installed);
    for (i = 0; i < count; i++) {
        pak_package latest;
        if (!find_package(index, names[i], &latest)) {
            printf("pget: %s is no longer in the repository index\n", names[i]);
            failed = 1;
        } else if (version_compare(latest.version, versions[i]) > 0) {
            printf("Upgrading %s: %s -> %s\n", names[i], versions[i], latest.version);
            if (install_package(&latest) != 0) { failed = 1; }
        }
    }
    free(index);
    if (!failed) { puts("All installed packages are up to date."); }
    return failed;
}

int main(int argc, char **argv)
{
    if (argc < 2) {
        puts("PGet package manager");
        puts("Usage: pget update | upgrade | search <name> | install <name>");
        puts("       pget uninstall <name> | list | repo <http[s]-url>");
        return 2;
    }
    if (strcmp(argv[1], "update") == 0) { return command_update(); }
    if (strcmp(argv[1], "upgrade") == 0) { return command_upgrade(); }
    if (strcmp(argv[1], "search") == 0 && argc == 3) { return command_search(argv[2]); }
    if (strcmp(argv[1], "install") == 0 && argc == 3) { return command_install(argv[2], 1); }
    if (strcmp(argv[1], "uninstall") == 0 && argc == 3) { return command_uninstall(argv[2]); }
    if (strcmp(argv[1], "list") == 0 && argc == 2) { return command_list(); }
    if (strcmp(argv[1], "repo") == 0 && argc == 3) {
        if (!save_repo(argv[2])) {
            puts("pget: repo URL must start with http:// or https:// and fit in 450 bytes");
            return 2;
        }
        puts("Repository saved in /etc/pget.conf. Run pget update.");
        puts("HTTPS verifies the server certificate; package hashes still verify downloaded files.");
        return 0;
    }
    if (strcmp(argv[1], "version") == 0 && argc == 2) {
        puts("PGet 0.1.0");
        return 0;
    }
    puts("pget: invalid command or arguments; run pget for usage");
    return 2;
}
