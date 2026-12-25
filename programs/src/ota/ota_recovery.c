#include "merlin.h"
#include "stdio.h"
#include "sha256.h"
#include "xz.h"

#define OTA_PACKAGE_PATH "/system/ota/update.xz"
#define OTA_STAGE_PATH "/system/ota/stage.pack"
#define OTA_BACKUP_PATH "/system/ota/backup.pack"
#define OTA_PENDING_PATH "/etc/ota-pending.conf"
#define OTA_KERNEL_LIMIT (4u * 1024u * 1024u)
#define OTA_FILE_LIMIT 64u
#define OTA_FILE_SIZE_LIMIT (16u * 1024u * 1024u)
#define OTA_DICT_LIMIT (16u * 1024u * 1024u)

typedef struct ota_file {
    char path[32];
    unsigned int size;
    unsigned int data_offset;
    unsigned char digest[32];
} ota_file;

static char g_update_version[48] = "unknown";
static const char *g_screen_footer;
static int g_screen_drawn;

static void write_row(unsigned int row, unsigned int color, const char *text)
{
    unsigned int length = strlen(text);
    unsigned int i;
    unsigned int left;
    if (length > 78u) { length = 78u; }
    left = (80u - length) / 2u;
    (void)merlin_console_set_cursor(row, 0);
    merlin_console_set_color(color);
    for (i = 0; i < left; i++) { putchar(' '); }
    for (i = 0; i < length; i++) { putchar(text[i]); }
    for (i = left + length; i < 80u; i++) { putchar(' '); }
}

static void write_install_line(void)
{
    static const char prefix[] = "Installing v";
    unsigned int prefix_length = sizeof(prefix) - 1u;
    unsigned int version_length = strlen(g_update_version);
    unsigned int left;
    unsigned int i;
    if (prefix_length + version_length > 78u) {
        version_length = 78u - prefix_length;
    }
    left = (80u - prefix_length - version_length) / 2u;
    (void)merlin_console_set_cursor(6u, 0u);
    merlin_console_set_color(0x0Fu);
    for (i = 0; i < left; i++) { putchar(' '); }
    for (i = 0; i < prefix_length; i++) { putchar(prefix[i]); }
    merlin_console_set_color(0x09u);
    for (i = 0; i < version_length; i++) { putchar(g_update_version[i]); }
    merlin_console_set_color(0x0Fu);
    for (i = left + prefix_length + version_length; i < 80u; i++) {
        putchar(' ');
    }
}

static void draw_progress_bar(unsigned int percent, int failed)
{
    unsigned int filled;
    unsigned int i;
    if (percent > 100u) { percent = 100u; }
    filled = percent / 2u;
    (void)merlin_console_set_cursor(11u, 14u);
    merlin_console_set_color(0x08u);
    putchar('[');
    for (i = 0; i < 50u; i++) {
        merlin_console_set_color(failed ? 0x0Cu : (i < filled ? 0x0Bu : 0x08u));
        putchar(i < filled ? '#' : '-');
    }
    merlin_console_set_color(0x08u);
    putchar(']');
}

static void draw_screen(const char *step, unsigned int percent,
    const char *detail, int failed)
{
    char percent_text[8];
    char reverse[4];
    unsigned int value;
    unsigned int digits = 0;
    unsigned int i;
    static const char digits_text[] = "0123456789";
    static const char frame[] = "+----------------------------------------------------------------------------+";
    static const char bar_frame[] = "+----------------------------------------------------+";

    if (percent > 100u) { percent = 100u; }
    if (!g_screen_drawn) {
        merlin_console_set_color(0x0Fu);
        merlin_console_clear();
        write_row(2u, 0x08u, frame);
        write_row(3u, 0x0Eu, "MERLINOS SYSTEM UPDATE");
        write_row(4u, 0x08u, frame);
        write_install_line();
        write_row(10u, 0x08u, bar_frame);
        write_row(12u, 0x08u, bar_frame);
        write_row(21u, 0x0Cu,
            "Do not turn off or reset your computer during this update.");
        write_row(22u, 0x08u, frame);
        g_screen_drawn = 1;
    }
    write_row(8u, failed ? 0x0Cu : 0x0Fu, step);
    draw_progress_bar(percent, failed);
    value = percent;
    do {
        reverse[digits++] = digits_text[value % 10u];
        value /= 10u;
    } while (value != 0u && digits < sizeof(reverse));
    for (i = 0; i < digits; i++) { percent_text[i] = reverse[digits - i - 1u]; }
    percent_text[digits++] = '%';
    percent_text[digits] = '\0';
    write_row(14u, failed ? 0x0Cu : 0x0Fu, percent_text);
    write_row(16u, failed ? 0x0Cu : 0x0Fu, detail);
    if (failed) {
        write_row(21u, 0x0Cu, g_screen_footer != 0 ? g_screen_footer :
            "Press Enter to reboot and retry recovery.");
    }
}

static void wait_on_failure(void)
{
    (void)getchar();
    merlin_reboot();
    for (;;) { merlin_sleep_ms(1000); }
}

static int fd_write_all(int fd, const void *data, unsigned int length)
{
    const unsigned char *bytes = (const unsigned char *)data;
    unsigned int offset = 0;
    while (offset < length) {
        unsigned int amount = length - offset;
        int written;
        if (amount > 4096u) { amount = 4096u; }
        written = merlin_fd_write(fd, bytes + offset, amount);
        if (written <= 0 || (unsigned int)written > amount) { return 0; }
        offset += (unsigned int)written;
    }
    return 1;
}

static int fd_read_all(int fd, void *data, unsigned int length)
{
    unsigned char *bytes = (unsigned char *)data;
    unsigned int offset = 0;
    while (offset < length) {
        unsigned int amount = length - offset;
        int got;
        if (amount > 4096u) { amount = 4096u; }
        got = merlin_fd_read(fd, bytes + offset, amount);
        if (got <= 0 || (unsigned int)got > amount) { return 0; }
        offset += (unsigned int)got;
    }
    return 1;
}

static unsigned int load_u32(const unsigned char *bytes)
{
    return (unsigned int)bytes[0] | ((unsigned int)bytes[1] << 8) |
        ((unsigned int)bytes[2] << 16) | ((unsigned int)bytes[3] << 24);
}

static void store_u32(unsigned char *bytes, unsigned int value)
{
    bytes[0] = (unsigned char)value;
    bytes[1] = (unsigned char)(value >> 8);
    bytes[2] = (unsigned char)(value >> 16);
    bytes[3] = (unsigned char)(value >> 24);
}

static int target_path_valid(const char *path)
{
    unsigned int length = strlen(path);
    unsigned int i;
    unsigned int slash = 0;
    if (length < 6 || length > 31 || path[0] != '/' ||
        path[1] == '/' || path[length - 1] == '/') { return 0; }
    if (!(path[1] == 'b' && path[2] == 'i' && path[3] == 'n' && path[4] == '/') &&
        !(path[1] == 'l' && path[2] == 'd' && path[3] == '/') &&
        !(path[1] == 'l' && path[2] == 'i' && path[3] == 'b' && path[4] == '/') &&
        !(path[1] == 'e' && path[2] == 't' && path[3] == 'c' && path[4] == '/') &&
        !(path[1] == 'i' && path[2] == 'n' && path[3] == 'c' &&
          path[4] == 'l' && path[5] == 'u' && path[6] == 'd' &&
          path[7] == 'e' && path[8] == '/')) { return 0; }
    for (i = 1; i < length; i++) {
        if (path[i] == '/') { slash++; }
        if (path[i] == '.' && path[i + 1] == '.') { return 0; }
        if ((unsigned char)path[i] < 32 || path[i] == '\\') { return 0; }
    }
    return slash == 1;
}

static int digest_matches(const void *data, unsigned int length,
    const unsigned char expected[32])
{
    static const char hex[] = "0123456789abcdef";
    char digest[65];
    unsigned int i;
    merlin_sha256_hex(data, length, digest);
    for (i = 0; i < 32; i++) {
        unsigned int byte = 0;
        char high = digest[i * 2];
        char low = digest[i * 2 + 1];
        unsigned int h;
        unsigned int l;
        if (high >= 'A' && high <= 'F') { high += 'a' - 'A'; }
        if (low >= 'A' && low <= 'F') { low += 'a' - 'A'; }
        for (h = 0; h < 16 && hex[h] != high; h++) { }
        for (l = 0; l < 16 && hex[l] != low; l++) { }
        if (h == 16 || l == 16) { return 0; }
        byte = (h << 4) | l;
        if (byte != expected[i]) { return 0; }
    }
    return 1;
}

static int decompress_package(unsigned int compressed_size)
{
    unsigned char input[4096];
    unsigned char output[8192];
    struct xz_buf stream;
    struct xz_dec *decoder;
    enum xz_ret status;
    int source = merlin_fd_open(OTA_PACKAGE_PATH, MERLIN_FD_READ);
    int destination = merlin_fd_open(OTA_STAGE_PATH,
        MERLIN_FD_WRITE | MERLIN_FD_CREATE | MERLIN_FD_TRUNC);
    unsigned int consumed = 0;
    unsigned int last_percent = 0;
    int success = 0;
    if (source < 0 || destination < 0) {
        if (source >= 0) { merlin_fd_close(source); }
        if (destination >= 0) { merlin_fd_close(destination); }
        return 0;
    }
    xz_crc32_init();
    decoder = xz_dec_init(XZ_DYNALLOC, OTA_DICT_LIMIT);
    if (decoder == 0) {
        merlin_fd_close(source);
        merlin_fd_close(destination);
        return 0;
    }
    stream.in = input;
    stream.in_pos = 0;
    stream.in_size = 0;
    stream.out = output;
    stream.out_pos = 0;
    stream.out_size = sizeof(output);
    for (;;) {
        unsigned int old_in;
        unsigned int old_out;
        if (stream.in_pos == stream.in_size) {
            int got = merlin_fd_read(source, input, sizeof(input));
            if (got < 0) { break; }
            stream.in_pos = 0;
            stream.in_size = (unsigned int)got;
            if (got == 0) { break; }
        }
        old_in = stream.in_pos;
        old_out = stream.out_pos;
        status = xz_dec_run(decoder, &stream);
        consumed += stream.in_pos - old_in;
        if (status == XZ_OK && stream.in_pos == old_in &&
            stream.out_pos == old_out) { break; }
        if (stream.out_pos > old_out) {
            unsigned int amount = stream.out_pos - old_out;
            if (!fd_write_all(destination, output + old_out, amount)) { break; }
        }
        if (stream.out_pos == stream.out_size) { stream.out_pos = 0; }
        if (compressed_size != 0) {
            unsigned int percent = 10u + consumed * 35u / compressed_size;
            if (percent > 45) { percent = 45; }
            if (percent != last_percent) {
                draw_screen("Decompressing the verified update package...",
                    percent, "Checking the .xz stream checksum", 0);
                last_percent = percent;
            }
        }
        if (status == XZ_STREAM_END) { success = 1; break; }
        if (status != XZ_OK) { break; }
    }
    xz_dec_end(decoder);
    merlin_fd_close(source);
    if (merlin_fd_close(destination) != 0) { success = 0; }
    if (!success) { merlin_fs_remove(OTA_STAGE_PATH, 0); }
    return success;
}

static int parse_stage(ota_file *files, unsigned int *file_count,
    unsigned int *kernel_size, unsigned int *stage_size)
{
    unsigned char header[48];
    unsigned char size_bytes[4];
    unsigned char path_length;
    unsigned char digest[32];
    int fd = merlin_fd_open(OTA_STAGE_PATH, MERLIN_FD_READ);
    merlin_fd_info info;
    unsigned int count;
    unsigned int i;
    int valid = 0;
    if (fd < 0 || merlin_fd_stat(fd, &info) < 0 || info.size_bytes < sizeof(header)) {
        if (fd >= 0) { merlin_fd_close(fd); }
        return 0;
    }
    if (!fd_read_all(fd, header, sizeof(header)) ||
        memcmp(header, "MEROTA1\0", 8) != 0) { goto done; }
    *kernel_size = load_u32(header + 8);
    count = load_u32(header + 44);
    if (*kernel_size == 0 || *kernel_size > OTA_KERNEL_LIMIT ||
        count > OTA_FILE_LIMIT) { goto done; }
    if (merlin_fd_seek(fd, (int)*kernel_size, MERLIN_SEEK_CUR) < 0) { goto done; }
    *stage_size = info.size_bytes;
    for (i = 0; i < count; i++) {
        unsigned int path_i;
        int offset;
        if (!fd_read_all(fd, &path_length, 1) || path_length < 6 ||
            path_length > 31 || !fd_read_all(fd, files[i].path, path_length) ||
            !fd_read_all(fd, size_bytes, sizeof(size_bytes)) ||
            !fd_read_all(fd, digest, sizeof(digest))) { goto done; }
        files[i].path[path_length] = '\0';
        if (!target_path_valid(files[i].path)) { goto done; }
        files[i].size = load_u32(size_bytes);
        if (files[i].size == 0 || files[i].size > OTA_FILE_SIZE_LIMIT) { goto done; }
        for (path_i = 0; path_i < sizeof(files[i].digest); path_i++) {
            files[i].digest[path_i] = digest[path_i];
        }
        offset = merlin_fd_seek(fd, 0, MERLIN_SEEK_CUR);
        if (offset < 0) { goto done; }
        files[i].data_offset = (unsigned int)offset;
        if (files[i].data_offset > info.size_bytes ||
            files[i].size > info.size_bytes - files[i].data_offset ||
            merlin_fd_seek(fd, (int)files[i].size, MERLIN_SEEK_CUR) < 0) {
            goto done;
        }
    }
    if (merlin_fd_seek(fd, 0, MERLIN_SEEK_CUR) != (int)info.size_bytes) { goto done; }
    *file_count = count;
    valid = 1;
done:
    merlin_fd_close(fd);
    return valid;
}

static int field_value(const char *document, const char *field,
    char *output, unsigned int capacity)
{
    unsigned int field_length = strlen(field);
    const char *line = document;
    while (*line != '\0') {
        const char *end = line;
        unsigned int length;
        unsigned int i;
        while (*end != '\0' && *end != '\n' && *end != '\r') { end++; }
        length = (unsigned int)(end - line);
        if (length > field_length && memcmp(line, field, field_length) == 0) {
            unsigned int value_length = length - field_length;
            if (value_length == 0 || value_length >= capacity) { return 0; }
            for (i = 0; i < value_length; i++) {
                output[i] = line[field_length + i];
            }
            output[value_length] = '\0';
            return 1;
        }
        while (*end == '\n' || *end == '\r') { end++; }
        line = end;
    }
    return 0;
}

static void load_update_version(void)
{
    char pending[320];
    merlin_fd_info info;
    unsigned int total = 0;
    int fd = merlin_fd_open(OTA_PENDING_PATH, MERLIN_FD_READ);
    if (fd < 0) { return; }
    if (merlin_fd_stat(fd, &info) < 0 || info.size_bytes == 0 ||
        info.size_bytes >= sizeof(pending)) {
        merlin_fd_close(fd);
        return;
    }
    while (total < info.size_bytes) {
        unsigned int amount = info.size_bytes - total;
        int got;
        if (amount > 128u) { amount = 128u; }
        got = merlin_fd_read(fd, pending + total, amount);
        if (got <= 0 || (unsigned int)got > amount) {
            merlin_fd_close(fd);
            return;
        }
        total += (unsigned int)got;
    }
    merlin_fd_close(fd);
    pending[total] = '\0';
    (void)field_value(pending, "version=", g_update_version,
        sizeof(g_update_version));
}

static int verify_staged_package(unsigned int *package_size)
{
    char pending[320];
    char expected[80];
    char actual[65];
    unsigned char *bytes;
    merlin_fd_info info;
    int fd = merlin_fd_open(OTA_PENDING_PATH, MERLIN_FD_READ);
    int total = 0;
    int package_fd;
    if (fd < 0 || merlin_fd_stat(fd, &info) < 0 ||
        info.size_bytes == 0 || info.size_bytes >= sizeof(pending)) {
        if (fd >= 0) { merlin_fd_close(fd); }
        return 0;
    }
    while ((unsigned int)total < info.size_bytes) {
        int got = merlin_fd_read(fd, pending + total,
            info.size_bytes - (unsigned int)total);
        if (got <= 0) { merlin_fd_close(fd); return 0; }
        total += got;
    }
    merlin_fd_close(fd);
    pending[total] = '\0';
    if (!field_value(pending, "sha256=", expected, sizeof(expected)) ||
        strlen(expected) != 64) { return 0; }
    package_fd = merlin_fd_open(OTA_PACKAGE_PATH, MERLIN_FD_READ);
    if (package_fd < 0 || merlin_fd_stat(package_fd, &info) < 0 ||
        info.size_bytes == 0 || info.size_bytes > 1024u * 1024u) {
        if (package_fd >= 0) { merlin_fd_close(package_fd); }
        return 0;
    }
    bytes = (unsigned char *)malloc(info.size_bytes);
    if (bytes == 0) { merlin_fd_close(package_fd); return 0; }
    if (!fd_read_all(package_fd, bytes, info.size_bytes)) {
        free(bytes);
        merlin_fd_close(package_fd);
        return 0;
    }
    merlin_fd_close(package_fd);
    merlin_sha256_hex(bytes, info.size_bytes, actual);
    free(bytes);
    if (strlen(actual) != strlen(expected)) { return 0; }
    {
        unsigned int i;
        for (i = 0; i < 64; i++) {
            char left = actual[i];
            char right = expected[i];
            if (left >= 'A' && left <= 'F') { left += 'a' - 'A'; }
            if (right >= 'A' && right <= 'F') { right += 'a' - 'A'; }
            if (left != right) { return 0; }
        }
    }
    *package_size = info.size_bytes;
    return 1;
}

static int backup_file(int output, const char *path)
{
    unsigned char header[5];
    unsigned char buffer[4096];
    int source;
    int state = merlin_fs_type(path);
    unsigned int size = 0xFFFFFFFFu;
    header[0] = (unsigned char)strlen(path);
    if (state == 1) {
        merlin_fd_info info;
        source = merlin_fd_open(path, MERLIN_FD_READ);
        if (source < 0 || merlin_fd_stat(source, &info) < 0) {
            if (source >= 0) { merlin_fd_close(source); }
            return 0;
        }
        size = info.size_bytes;
        header[1] = (unsigned char)size;
        header[2] = (unsigned char)(size >> 8);
        header[3] = (unsigned char)(size >> 16);
        header[4] = (unsigned char)(size >> 24);
        if (!fd_write_all(output, header, sizeof(header)) ||
            !fd_write_all(output, path, header[0])) {
            merlin_fd_close(source);
            return 0;
        }
        while (size > 0) {
            unsigned int amount = size > sizeof(buffer) ? sizeof(buffer) : size;
            int got = merlin_fd_read(source, buffer, amount);
            if (got <= 0 || (unsigned int)got > amount ||
                !fd_write_all(output, buffer, (unsigned int)got)) {
                merlin_fd_close(source);
                return 0;
            }
            size -= (unsigned int)got;
        }
        return merlin_fd_close(source) == 0;
    }
    if (state == 2) { return 0; }
    header[1] = 0xFF;
    header[2] = 0xFF;
    header[3] = 0xFF;
    header[4] = 0xFF;
    return fd_write_all(output, header, sizeof(header)) &&
        fd_write_all(output, path, header[0]);
}

static int make_backup(const ota_file *files, unsigned int count)
{
    unsigned char header[12];
    unsigned int i;
    unsigned int backup_count = count + 1;
    int fd = merlin_fd_open(OTA_BACKUP_PATH,
        MERLIN_FD_WRITE | MERLIN_FD_CREATE | MERLIN_FD_TRUNC);
    if (fd < 0) { return 0; }
    memcpy(header, "MOTABK1\0", 8);
    store_u32(header + 8, backup_count);
    if (!fd_write_all(fd, header, sizeof(header))) {
        merlin_fd_close(fd);
        return 0;
    }
    for (i = 0; i < count; i++) {
        if (!backup_file(fd, files[i].path)) {
            merlin_fd_close(fd);
            return 0;
        }
    }
    if (!backup_file(fd, OTA_PENDING_PATH)) {
        merlin_fd_close(fd);
        return 0;
    }
    return merlin_fd_close(fd) == 0;
}

static int write_target(const char *path, const void *data,
    unsigned int size)
{
    int fd = merlin_fd_open(path,
        MERLIN_FD_WRITE | MERLIN_FD_CREATE | MERLIN_FD_TRUNC);
    if (fd < 0) { return 0; }
    if (!fd_write_all(fd, data, size)) {
        merlin_fd_close(fd);
        return 0;
    }
    return merlin_fd_close(fd) == 0;
}

static void fail_screen(const char *title, const char *detail,
    const char *footer);

static int rollback_backup(int restore_pending)
{
    unsigned char header[12];
    unsigned char record[5];
    unsigned char buffer[4096];
    char path[32];
    unsigned int count;
    unsigned int i;
    int fd = merlin_fd_open(OTA_BACKUP_PATH, MERLIN_FD_READ);
    int ok = 1;
    if (fd < 0 || !fd_read_all(fd, header, sizeof(header)) ||
        memcmp(header, "MOTABK1\0", 8) != 0) {
        if (fd >= 0) { merlin_fd_close(fd); }
        return 0;
    }
    count = load_u32(header + 8);
    if (count > OTA_FILE_LIMIT + 1u) { merlin_fd_close(fd); return 0; }
    for (i = 0; i < count && ok; i++) {
        unsigned int length;
        unsigned int remaining;
        int target;
        if (!fd_read_all(fd, record, sizeof(record))) { ok = 0; break; }
        length = record[0];
        remaining = load_u32(record + 1);
        if (length < 6 || length > 31 || !fd_read_all(fd, path, length)) {
            ok = 0;
            break;
        }
        path[length] = '\0';
        if (!target_path_valid(path)) { ok = 0; break; }
        if (!restore_pending && strcmp(path, OTA_PENDING_PATH) == 0 &&
            remaining != 0xFFFFFFFFu) {
            while (remaining > 0) {
                unsigned int amount = remaining > sizeof(buffer) ?
                    sizeof(buffer) : remaining;
                int got = merlin_fd_read(fd, buffer, amount);
                if (got <= 0 || (unsigned int)got > amount) {
                    ok = 0;
                    break;
                }
                remaining -= (unsigned int)got;
            }
            continue;
        }
        if (remaining == 0xFFFFFFFFu) {
            if (merlin_fs_type(path) == 1 && merlin_fs_remove(path, 0) != 1) {
                ok = 0;
            }
            continue;
        }
        target = merlin_fd_open(path,
            MERLIN_FD_WRITE | MERLIN_FD_CREATE | MERLIN_FD_TRUNC);
        if (target < 0) { ok = 0; break; }
        while (remaining > 0) {
            unsigned int amount = remaining > sizeof(buffer) ?
                sizeof(buffer) : remaining;
            int got = merlin_fd_read(fd, buffer, amount);
            if (got <= 0 || (unsigned int)got > amount ||
                !fd_write_all(target, buffer, (unsigned int)got)) {
                ok = 0;
                break;
            }
            remaining -= (unsigned int)got;
        }
        if (merlin_fd_close(target) != 0) { ok = 0; }
    }
    merlin_fd_close(fd);
    return ok;
}

static int update_is_complete(void)
{
    char pending[320];
    char value[8];
    merlin_fd_info info;
    unsigned int total = 0;
    int fd = merlin_fd_open(OTA_PENDING_PATH, MERLIN_FD_READ);
    if (fd < 0 || merlin_fd_stat(fd, &info) < 0 ||
        info.size_bytes == 0 || info.size_bytes >= sizeof(pending)) {
        if (fd >= 0) { merlin_fd_close(fd); }
        return 0;
    }
    while (total < info.size_bytes) {
        unsigned int amount = info.size_bytes - total;
        int got;
        if (amount > 128u) { amount = 128u; }
        got = merlin_fd_read(fd, pending + total, amount);
        if (got <= 0 || (unsigned int)got > amount) {
            merlin_fd_close(fd);
            return 0;
        }
        total += (unsigned int)got;
    }
    merlin_fd_close(fd);
    pending[total] = '\0';
    return field_value(pending, "pending=", value, sizeof(value)) &&
        strcmp(value, "false") == 0;
}

static int restore_failed_trial(void)
{
    static const unsigned char pending_done[] = "pending=false\npackage=\n";
    int state = merlin_ota_boot_state();
    unsigned int active_slot;
    unsigned int kernel_size;
    if (state < 0 || (state & 1) == 0 || !update_is_complete() ||
        merlin_fs_type(OTA_BACKUP_PATH) != 1) { return 0; }
    active_slot = ((unsigned int)state >> 1) & 1u;
    kernel_size = (unsigned int)state >> 2;
    draw_screen("Restoring the previous MerlinOS system...", 20,
        "The trial kernel did not reach a ready desktop.", 0);
    if (!rollback_backup(0)) {
        fail_screen("CRITICAL: Automatic rollback incomplete (ERR_ROLLBACK).",
            "Some previous system files could not be restored.",
            "Halted safely. Inspect /system/ota/backup.pack before rebooting.");
        return 1;
    }
    if (!write_target(OTA_PENDING_PATH, pending_done,
        sizeof(pending_done) - 1) || merlin_ota_boot_set_state(0,
        (int)active_slot, kernel_size) < 0) {
        fail_screen("CRITICAL: Automatic rollback incomplete (ERR_ROLLBACK).",
            "Previous files were restored, but boot state could not be saved.",
            "Keep this disk attached and inspect /system/ota/backup.pack.");
        return 1;
    }
    merlin_fs_remove(OTA_BACKUP_PATH, 0);
    merlin_fs_remove(OTA_PACKAGE_PATH, 0);
    merlin_fs_remove(OTA_STAGE_PATH, 0);
    draw_screen("Rollback complete. Rebooting the previous MerlinOS...", 100,
        "The previous kernel and system files are active again.", 0);
    merlin_sleep_ms(1500);
    merlin_reboot();
    for (;;) { merlin_sleep_ms(1000); }
}

static int apply_file(const ota_file *file, unsigned int index,
    unsigned int count, int stage_fd)
{
    unsigned char *data;
    int target;
    if (merlin_fd_seek(stage_fd, (int)file->data_offset, MERLIN_SEEK_SET) < 0) {
        return 0;
    }
    data = (unsigned char *)malloc(file->size);
    if (data == 0) { return 0; }
    if (!fd_read_all(stage_fd, data, file->size) ||
        !digest_matches(data, file->size, file->digest)) {
        free(data);
        return 0;
    }
    target = merlin_fd_open(file->path,
        MERLIN_FD_WRITE | MERLIN_FD_CREATE | MERLIN_FD_TRUNC);
    if (target < 0) { free(data); return 0; }
    if (!fd_write_all(target, data, file->size)) {
        merlin_fd_close(target);
        free(data);
        return 0;
    }
    if (merlin_fd_close(target) != 0) { free(data); return 0; }
    free(data);
    draw_screen("Updating system files...", 50u + (index + 1u) * 40u / count,
        file->path, 0);
    return 1;
}

static void fail_screen(const char *title, const char *detail,
    const char *footer)
{
    g_screen_footer = footer;
    draw_screen(title, 0, detail, 1);
    wait_on_failure();
}

int main(void)
{
    static const unsigned char package_magic[8] = "MEROTA1\0";
    static const unsigned char pending_done[] = "pending=false\npackage=\n";
    ota_file files[OTA_FILE_LIMIT];
    unsigned char package_header[48];
    unsigned char digest[32];
    unsigned char *kernel;
    unsigned int file_count = 0;
    unsigned int kernel_size = 0;
    unsigned int stage_size = 0;
    unsigned int package_size = 0;
    unsigned int active_slot;
    unsigned int new_slot;
    unsigned int old_kernel_size;
    unsigned int offset;
    unsigned int i;
    int state;
    int stage_fd;
    int update_ok = 1;

    memset(files, 0, sizeof(files));
    load_update_version();
    if (restore_failed_trial()) { return 1; }
    draw_screen("Verifying update package integrity...", 10,
        "A verified download is staged on this disk.", 0);
    stage_fd = merlin_fd_open(OTA_PACKAGE_PATH, MERLIN_FD_READ);
    if (stage_fd < 0) {
        if (stage_fd >= 0) { merlin_fd_close(stage_fd); }
        fail_screen("Update Failed: Package is missing or corrupted (ERR_CORRUPT_PKG).",
            "No system files were modified.", "Check /system/ota/update.xz and reboot to retry.");
        return 1;
    }
    {
        merlin_fd_info info;
        if (merlin_fd_stat(stage_fd, &info) < 0 || info.size_bytes == 0) {
            merlin_fd_close(stage_fd);
            fail_screen("Update Failed: Package is missing or corrupted (ERR_CORRUPT_PKG).",
                "No system files were modified.", "Check /system/ota/update.xz and reboot to retry.");
            return 1;
        }
        stage_size = info.size_bytes;
    }
    merlin_fd_close(stage_fd);
    if (!verify_staged_package(&package_size) || package_size != stage_size) {
        fail_screen("Update Failed: Package is missing or corrupted (ERR_CORRUPT_PKG).",
            "The staged SHA-256 does not match /etc/ota-pending.conf.",
            "No system files were modified. Reboot to retry recovery.");
        return 1;
    }
    draw_screen("Decompressing the verified update package...", 25,
        "Checking the .xz stream checksum", 0);
    if (!decompress_package(stage_size)) {
        fail_screen("Update Failed: Package is missing or corrupted (ERR_CORRUPT_PKG).",
            "No system files were modified.", "The recovery flag is still set for another attempt.");
        return 1;
    }
    if (!parse_stage(files, &file_count, &kernel_size, &stage_size)) {
        fail_screen("Update Failed: Package manifest is invalid (ERR_BAD_PACKAGE).",
            "No system files were modified.", "The recovery flag is still set for another attempt.");
        return 1;
    }
    state = merlin_ota_boot_state();
    if (state < 0) {
        fail_screen("Update Failed: OTA boot volume is unavailable (ERR_BOOT_VOLUME).",
            "No system files were modified.", "Reconnect the OTA disk and reboot.");
        return 1;
    }
    old_kernel_size = (unsigned int)state >> 2;
    active_slot = ((unsigned int)state >> 1) & 1u;
    new_slot = active_slot ^ 1u;

    kernel = (unsigned char *)malloc(kernel_size);
    if (kernel == 0) {
        fail_screen("Update Failed: Not enough memory for kernel staging (ERR_NO_MEMORY).",
            "No system files were modified.", "The previous kernel slot is still active.");
        return 1;
    }
    stage_fd = merlin_fd_open(OTA_STAGE_PATH, MERLIN_FD_READ);
    if (stage_fd < 0 ||
        !fd_read_all(stage_fd, package_header, sizeof(package_header)) ||
        memcmp(package_header, package_magic, sizeof(package_magic)) != 0 ||
        !fd_read_all(stage_fd, kernel, kernel_size)) {
        if (stage_fd >= 0) { merlin_fd_close(stage_fd); }
        free(kernel);
        fail_screen("Update Failed: Package is missing or corrupted (ERR_CORRUPT_PKG).",
            "No system files were modified.", "The previous kernel slot is still active.");
        return 1;
    }
    memcpy(digest, package_header + 12, sizeof(digest));
    if (!digest_matches(kernel, kernel_size, digest)) {
        merlin_fd_close(stage_fd);
        free(kernel);
        fail_screen("Update Failed: Kernel checksum mismatch (ERR_KERNEL_HASH).",
            "No system files were modified.", "The previous kernel slot is still active.");
        return 1;
    }
    offset = kernel_size > 16384u ? 16384u : kernel_size;
    if (merlin_ota_boot_write((int)new_slot, 0, kernel, offset) !=
        (int)offset) {
        merlin_fd_close(stage_fd);
        free(kernel);
        fail_screen("Update Failed: Error writing the inactive kernel slot (ERR_WRITE_FAIL).",
            "The current kernel slot remains selected.", "Reboot to retry from recovery.");
        return 1;
    }
    while (offset < kernel_size) {
        unsigned int amount = kernel_size - offset;
        if (amount > 16384u) { amount = 16384u; }
        if (merlin_ota_boot_write((int)new_slot, offset,
            kernel + offset, amount) != (int)amount) {
            merlin_fd_close(stage_fd);
            free(kernel);
            fail_screen("Update Failed: Error writing the inactive kernel slot (ERR_WRITE_FAIL).",
                "The current kernel slot remains selected.", "Reboot to retry from recovery.");
            return 1;
        }
        offset += amount;
    }
    free(kernel);
    if (!make_backup(files, file_count)) {
        merlin_fd_close(stage_fd);
        fail_screen("Update Failed: Not enough free disk space for backup (ERR_NO_SPACE).",
            "Your system files remain unchanged.", "Free disk space, then reboot to retry.");
        return 1;
    }
    draw_screen("Backing up current system files...", 48,
        "A rollback copy is stored in /system/ota/backup.pack", 0);
    for (i = 0; i < file_count; i++) {
        if (!apply_file(&files[i], i, file_count, stage_fd)) {
            update_ok = 0;
            break;
        }
    }
    merlin_fd_close(stage_fd);
    if (update_ok && !write_target(OTA_PENDING_PATH,
        pending_done, sizeof(pending_done) - 1)) { update_ok = 0; }
    if (update_ok && merlin_ota_boot_trial_begin((int)active_slot,
        (int)new_slot, old_kernel_size, kernel_size, 2u) < 0) { update_ok = 0; }
    if (!update_ok) {
        int restored = rollback_backup(1);
        merlin_ota_boot_set_state(1, (int)active_slot, old_kernel_size);
        if (restored) {
            fail_screen("Update Failed: A system write failed (ERR_WRITE_FAIL).",
                "Restoring previous system files from backup... Rollback complete.",
                "Rebooting will return to the previous MerlinOS kernel.");
        } else {
            fail_screen("CRITICAL: Automatic rollback incomplete (ERR_ROLLBACK).",
                "Some previous system files could not be restored.",
                "Halted safely. Inspect /system/ota/backup.pack before rebooting.");
        }
        return 1;
    }
    draw_screen("Finalizing configuration & cleaning up...", 95,
        "The new kernel slot is selected; old slot is preserved.", 0);
    merlin_fs_remove(OTA_STAGE_PATH, 0);
    draw_screen("Update complete! Rebooting into the new MerlinOS version...",
        100, "The previous kernel remains available as slot fallback.", 0);
    merlin_sleep_ms(1500);
    merlin_reboot();
    for (;;) { merlin_sleep_ms(1000); }
}
