#include "merlin.h"
#include "sha256.h"
#include "stdio.h"

#define OTA_MANIFEST_LIMIT 4096u
#define OTA_PACKAGE_LIMIT 1048576u
#define OTA_PACKAGE_PATH "/system/ota/update.xz"
#define OTA_PENDING_PATH "/etc/ota-pending.conf"
#define OTA_REPOSITORY_PATH "/etc/pget.conf"

static int text_equal_n(const char *left, const char *right,
    unsigned int length)
{
    unsigned int i;
    for (i = 0; i < length; i++) {
        if (left[i] != right[i]) { return 0; }
    }
    return 1;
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
        if (length > field_length && text_equal_n(line, field, field_length)) {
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

static int read_text_file(const char *path, char *buffer,
    unsigned int capacity)
{
    int fd = merlin_fd_open(path, MERLIN_FD_READ);
    int total = 0;
    if (fd < 0 || capacity < 2) { return -1; }
    while ((unsigned int)total < capacity - 1) {
        unsigned int amount = capacity - 1 - (unsigned int)total;
        int got;
        if (amount > 256u) { amount = 256u; }
        got = merlin_fd_read(fd, buffer + total, amount);
        if (got < 0) { merlin_fd_close(fd); return -1; }
        if (got == 0) { break; }
        total += got;
    }
    merlin_fd_close(fd);
    buffer[total] = '\0';
    return total;
}

static int repository_url(char *output, unsigned int capacity)
{
    char config[256];
    unsigned int length;
    int got = read_text_file(OTA_REPOSITORY_PATH, config, sizeof(config));
    if (got <= 0 || !field_value(config, "repo=", output, capacity)) {
        return 0;
    }
    length = strlen(output);
    while (length > 0 && (output[length - 1] == '/' ||
        output[length - 1] == ' ' || output[length - 1] == '\t')) {
        output[--length] = '\0';
    }
    if (length < 8 || length > 253 ||
        (!text_equal_n(output, "https://", 8) &&
         !text_equal_n(output, "http://", 7))) { return 0; }
    return 1;
}

static int package_name_valid(const char *name)
{
    unsigned int length = strlen(name);
    unsigned int i;
    if (length < 8 || length > 80) { return 0; }
    for (i = 0; i < length; i++) {
        char c = name[i];
        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
            (c >= '0' && c <= '9') || c == '_' || c == '-' || c == '.')) {
            return 0;
        }
    }
    return length >= 3 && name[length - 3] == '.' &&
        name[length - 2] == 'x' && name[length - 1] == 'z';
}

static int parse_size(const char *text, unsigned int *value)
{
    unsigned int result = 0;
    unsigned int i;
    if (text[0] == '\0') { return 0; }
    for (i = 0; text[i] != '\0'; i++) {
        unsigned int digit;
        if (text[i] < '0' || text[i] > '9') { return 0; }
        digit = (unsigned int)(text[i] - '0');
        if (result > (OTA_PACKAGE_LIMIT - digit) / 10u) { return 0; }
        result = result * 10u + digit;
    }
    if (result == 0 || result > OTA_PACKAGE_LIMIT) { return 0; }
    *value = result;
    return 1;
}

static int digest_text_valid(const char *digest)
{
    unsigned int i;
    if (strlen(digest) != 64) { return 0; }
    for (i = 0; i < 64; i++) {
        char c = digest[i];
        if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') ||
            (c >= 'A' && c <= 'F'))) { return 0; }
    }
    return 1;
}

static int save_package(const unsigned char *bytes, unsigned int length)
{
    int fd = merlin_fd_open(OTA_PACKAGE_PATH,
        MERLIN_FD_WRITE | MERLIN_FD_CREATE | MERLIN_FD_TRUNC);
    unsigned int offset = 0;
    if (fd < 0) { return 0; }
    while (offset < length) {
        unsigned int amount = length - offset;
        int written;
        if (amount > 4096u) { amount = 4096u; }
        written = merlin_fd_write(fd, bytes + offset, amount);
        if (written <= 0 || (unsigned int)written > amount) {
            merlin_fd_close(fd);
            return 0;
        }
        offset += (unsigned int)written;
    }
    return merlin_fd_close(fd) == 0;
}

static int save_pending(const char *version, const char *package,
    const char *sha256)
{
    char config[288];
    unsigned int used = 0;
    int fd;
    unsigned int i;
    const char *prefix = "pending=true\nversion=";
    const char *middle = "\npackage=";
    const char *hash_field = "\nsha256=";
    for (i = 0; prefix[i] != '\0'; i++) { config[used++] = prefix[i]; }
    for (i = 0; version[i] != '\0' && used < sizeof(config) - 1; i++) {
        config[used++] = version[i];
    }
    for (i = 0; middle[i] != '\0' && used < sizeof(config) - 1; i++) {
        config[used++] = middle[i];
    }
    for (i = 0; package[i] != '\0' && used < sizeof(config) - 1; i++) {
        config[used++] = package[i];
    }
    for (i = 0; hash_field[i] != '\0' && used < sizeof(config) - 1; i++) {
        config[used++] = hash_field[i];
    }
    for (i = 0; sha256[i] != '\0' && used < sizeof(config) - 1; i++) {
        config[used++] = sha256[i];
    }
    if (used + 1 >= sizeof(config)) { return 0; }
    config[used++] = '\n';
    fd = merlin_fd_open(OTA_PENDING_PATH,
        MERLIN_FD_WRITE | MERLIN_FD_CREATE | MERLIN_FD_TRUNC);
    if (fd < 0) { return 0; }
    if (merlin_fd_write(fd, config, used) != (int)used) {
        merlin_fd_close(fd);
        return 0;
    }
    return merlin_fd_close(fd) == 0;
}

int main(void)
{
    char repo[256];
    char manifest_url[384];
    char manifest[OTA_MANIFEST_LIMIT];
    char package_name[96];
    char version[48];
    char expected_hash[80];
    char size_text[24];
    char package_url[384];
    char actual_hash[65];
    unsigned char *package;
    unsigned int package_size;
    unsigned int repo_length;
    int manifest_status = 0;
    int package_status = 0;
    int manifest_size;
    int package_received;
    int state;
    int active_slot;
    unsigned int current_kernel_size;
    int result;

    puts("MerlinOS System Update");
    puts("Reading the configured PGet repository...");
    if (!repository_url(repo, sizeof(repo))) {
        puts("Update failed: /etc/pget.conf has no valid repo= URL.");
        return 1;
    }
    repo_length = strlen(repo);
    memcpy(manifest_url, repo, repo_length);
    memcpy(manifest_url + repo_length, "/ota/update/manifest.ota", 25);
    manifest_url[repo_length + 24] = '\0';
    if (text_equal_n(repo, "https://", 8)) {
        manifest_size = merlin_https_get(manifest_url, manifest,
            sizeof(manifest) - 1, &manifest_status);
    } else {
        manifest_size = merlin_http_get(manifest_url, manifest,
            sizeof(manifest) - 1, &manifest_status);
    }
    if (manifest_size <= 0 || manifest_status != 200 ||
        (unsigned int)manifest_size >= sizeof(manifest)) {
        printf("Update failed: manifest download returned HTTP %d (%d).\n",
            manifest_status, manifest_size);
        return 1;
    }
    manifest[manifest_size] = '\0';
    if (!field_value(manifest, "version=", version, sizeof(version)) ||
        !field_value(manifest, "package=", package_name,
            sizeof(package_name)) ||
        !field_value(manifest, "size=", size_text, sizeof(size_text)) ||
        !field_value(manifest, "sha256=", expected_hash,
            sizeof(expected_hash)) || !package_name_valid(package_name) ||
        !parse_size(size_text, &package_size) ||
        !digest_text_valid(expected_hash)) {
        puts("Update failed: manifest is invalid (ERR_BAD_MANIFEST).");
        return 1;
    }
    if (repo_length + strlen(package_name) + 15 >= sizeof(package_url)) {
        puts("Update failed: repository URL is too long.");
        return 1;
    }
    memcpy(package_url, repo, repo_length);
    memcpy(package_url + repo_length, "/ota/update/", 12);
    memcpy(package_url + repo_length + 12, package_name,
        strlen(package_name) + 1);
    printf("Downloading MerlinOS %s (%u bytes)...\n", version, package_size);
    package = (unsigned char *)malloc(package_size);
    if (package == 0) {
        puts("Update failed: not enough memory for package verification.");
        return 1;
    }
    if (text_equal_n(repo, "https://", 8)) {
        package_received = merlin_https_get(package_url, package,
            package_size, &package_status);
    } else {
        package_received = merlin_http_get(package_url, package,
            package_size, &package_status);
    }
    if (package_received != (int)package_size || package_status != 200) {
        printf("Update failed: package download returned HTTP %d (%d).\n",
            package_status, package_received);
        free(package);
        return 1;
    }
    merlin_sha256_hex(package, package_size, actual_hash);
    if (strcmp(actual_hash, expected_hash) != 0) {
        unsigned int i;
        int equal_ignore_case = 1;
        for (i = 0; i < 64; i++) {
            char a = actual_hash[i];
            char b = expected_hash[i];
            if (a >= 'A' && a <= 'F') { a += 'a' - 'A'; }
            if (b >= 'A' && b <= 'F') { b += 'a' - 'A'; }
            if (a != b) { equal_ignore_case = 0; break; }
        }
        if (!equal_ignore_case) {
            puts("Update failed: SHA-256 mismatch (ERR_HASH).");
            free(package);
            return 1;
        }
    }
    puts("SHA-256 verified. Saving the package under /system/ota...");
    if (!save_package(package, package_size)) {
        puts("Update failed: could not save /system/ota/update.xz.");
        free(package);
        return 1;
    }
    free(package);
    state = merlin_ota_boot_state();
    if (state < 0) {
        puts("This image has no OTA boot partition. Build and boot merlinos-ota.iso with merlinos-ota.img.");
        return 1;
    }
    active_slot = (state >> 1) & 1;
    current_kernel_size = (unsigned int)state >> 2;
    if (!save_pending(version, package_name, actual_hash) ||
        merlin_ota_boot_set_state(1, active_slot, current_kernel_size) < 0) {
        puts("Update failed: could not set the next-boot recovery flag.");
        return 1;
    }
    puts("Update is staged. The next boot will enter recovery and apply it.");
    puts("Reboot and apply now? [y/N] ");
    result = getchar();
    if (result == 'y' || result == 'Y') {
        puts("Rebooting into MerlinOS Recovery...");
        merlin_reboot();
        return 1;
    }
    puts("Update will install at the next reboot.");
    return 0;
}
