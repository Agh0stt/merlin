#include "trash_api.h"

#define TRASH_ROOT "/home/.trash"
#define TRASH_FILES "/home/.trash/files"
#define TRASH_INFO "/home/.trash/info"
#define TRASH_META_BYTES 40

static void append_text(char *destination, const char *text)
{
    unsigned int offset = strlen(destination);
    unsigned int i = 0;
    while (text[i] != '\0') { destination[offset++] = text[i++]; }
    destination[offset] = '\0';
}

static int ensure_directory(const char *path)
{
    int type = merlin_fs_type(path);
    if (type == 2) { return 1; }
    if (type != -1) { return 0; }
    return merlin_fs_mkdir(path) == 1;
}

static int ensure_trash_directories(void)
{
    return ensure_directory(TRASH_ROOT) &&
        ensure_directory(TRASH_FILES) && ensure_directory(TRASH_INFO);
}

static void make_id(unsigned int value, char *id)
{
    int index;
    id[0] = 'T';
    for (index = 8; index >= 1; index--) {
        id[index] = (char)('0' + value % 10u);
        value /= 10u;
    }
    id[9] = '\0';
}

static int valid_id(const char *id)
{
    int i;
    if (id == 0 || strlen(id) != 9 || id[0] != 'T') { return 0; }
    for (i = 1; i < 9; i++) {
        if (id[i] < '0' || id[i] > '9') { return 0; }
    }
    return 1;
}

static void make_item_path(const char *directory, const char *id, char *path)
{
    strcpy(path, directory);
    append_text(path, "/");
    append_text(path, id);
}

static void store_u32(char *buffer, unsigned int offset, unsigned int value)
{
    buffer[offset] = (char)(value & 255u);
    buffer[offset + 1] = (char)((value >> 8) & 255u);
    buffer[offset + 2] = (char)((value >> 16) & 255u);
    buffer[offset + 3] = (char)((value >> 24) & 255u);
}

static unsigned int load_u32(const char *buffer, unsigned int offset)
{
    return (unsigned char)buffer[offset] |
        ((unsigned int)(unsigned char)buffer[offset + 1] << 8) |
        ((unsigned int)(unsigned char)buffer[offset + 2] << 16) |
        ((unsigned int)(unsigned char)buffer[offset + 3] << 24);
}

static int read_metadata(const char *id, char *metadata)
{
    char path[32];
    int size;
    if (!valid_id(id)) { return 0; }
    make_item_path(TRASH_INFO, id, path);
    size = merlin_fs_read(path, metadata, TRASH_META_BYTES);
    if (size != TRASH_META_BYTES) { return 0; }
    metadata[31] = '\0';
    return metadata[0] == '/';
}

static int entry_expired(const char *metadata, const merlin_clock_time *now)
{
    unsigned int old_day = load_u32(metadata, 32);
    unsigned int old_second = load_u32(metadata, 36);
    unsigned int current_day = (unsigned int)now->days_since_epoch;
    unsigned int current_second = (unsigned int)now->seconds_today;
    unsigned int days;
    if (current_day < old_day) { return 0; }
    days = current_day - old_day;
    return days > 7 || (days == 7 && current_second >= old_second);
}

int merlin_trash_reap(void)
{
    merlin_file_entry files[MERLIN_TRASH_CAPACITY];
    merlin_clock_time now;
    int count;
    int removed = 0;
    int i;
    if (!ensure_trash_directories()) { return -1; }
    if (merlin_clock_get(&now) != 0) { return -1; }
    count = merlin_fs_list(TRASH_FILES, files, MERLIN_TRASH_CAPACITY);
    if (count < 0) { return -1; }
    for (i = 0; i < count; i++) {
        char metadata[TRASH_META_BYTES];
        char data_path[32];
        char info_path[32];
        const char *id = files[i].name;
        if (!valid_id(id) || (files[i].flags & MERLIN_FILE_DIRECTORY) != 0) {
            continue;
        }
        if (!read_metadata(id, metadata)) { continue; }
        if (!entry_expired(metadata, &now)) { continue; }
        make_item_path(TRASH_FILES, id, data_path);
        make_item_path(TRASH_INFO, id, info_path);
        if (merlin_fs_remove(data_path, 0) == 1) {
            merlin_fs_remove(info_path, 0);
            removed++;
        }
    }
    return removed;
}

int merlin_trash_move(const char *source)
{
    merlin_file_entry current[MERLIN_TRASH_CAPACITY];
    merlin_clock_time now;
    char id[10];
    char data_path[32];
    char info_path[32];
    char metadata[TRASH_META_BYTES];
    unsigned int seed;
    unsigned int attempt;
    int selected = 0;
    int current_count;
    if (source == 0 || source[0] != '/' || strlen(source) > 31 ||
        merlin_fs_type(source) != 1 || !ensure_trash_directories() ||
        merlin_clock_get(&now) != 0) { return -1; }
    if (strlen(source) >= 13 && memcmp(source, "/home/.trash/", 13) == 0) {
        return -1;
    }
    current_count = merlin_fs_list(TRASH_FILES, current, MERLIN_TRASH_CAPACITY);
    if (current_count < 0 || current_count >= MERLIN_TRASH_CAPACITY) {
        return -1;
    }
    seed = ((unsigned int)now.days_since_epoch * 17u +
        (unsigned int)now.seconds_today) % 99999999u;
    if (seed == 0) { seed = 1; }
    for (attempt = 0; attempt < 96; attempt++) {
        unsigned int candidate = seed + attempt;
        if (candidate > 99999999u) { candidate -= 99999999u; }
        make_id(candidate, id);
        make_item_path(TRASH_FILES, id, data_path);
        make_item_path(TRASH_INFO, id, info_path);
        if (merlin_fs_type(data_path) == -1 && merlin_fs_type(info_path) == -1) {
            selected = 1;
            break;
        }
    }
    if (!selected) { return -1; }

    memset(metadata, 0, sizeof(metadata));
    strcpy(metadata, source);
    store_u32(metadata, 32, (unsigned int)now.days_since_epoch);
    store_u32(metadata, 36, (unsigned int)now.seconds_today);
    if (merlin_fs_write(info_path, metadata, sizeof(metadata)) != 1) {
        return -1;
    }
    if (merlin_fs_move(source, data_path) != 1) {
        merlin_fs_remove(info_path, 0);
        return -1;
    }
    return 1;
}

int merlin_trash_list(merlin_trash_entry *entries, unsigned int capacity)
{
    merlin_file_entry files[MERLIN_TRASH_CAPACITY];
    int count;
    int output_count = 0;
    int i;
    if (capacity > MERLIN_TRASH_CAPACITY) { capacity = MERLIN_TRASH_CAPACITY; }
    if (capacity > 0 && entries == 0) { return -1; }
    merlin_trash_reap();
    count = merlin_fs_list(TRASH_FILES, files, MERLIN_TRASH_CAPACITY);
    if (count < 0) { return -1; }
    for (i = 0; i < count && (unsigned int)output_count < capacity; i++) {
        char metadata[TRASH_META_BYTES];
        if (!valid_id(files[i].name) ||
            (files[i].flags & MERLIN_FILE_DIRECTORY) != 0 ||
            !read_metadata(files[i].name, metadata)) { continue; }
        strcpy(entries[output_count].id, files[i].name);
        strcpy(entries[output_count].original_path, metadata);
        entries[output_count].days_since_epoch = load_u32(metadata, 32);
        entries[output_count].seconds_today = load_u32(metadata, 36);
        output_count++;
    }
    return output_count;
}

int merlin_trash_restore(const char *id)
{
    char metadata[TRASH_META_BYTES];
    char data_path[32];
    char info_path[32];
    if (!valid_id(id) || !read_metadata(id, metadata)) { return -1; }
    if (merlin_fs_type(metadata) != -1) { return -2; }
    make_item_path(TRASH_FILES, id, data_path);
    if (merlin_fs_move(data_path, metadata) != 1) { return -1; }
    make_item_path(TRASH_INFO, id, info_path);
    merlin_fs_remove(info_path, 0);
    return 1;
}

int merlin_trash_delete(const char *id)
{
    char data_path[32];
    char info_path[32];
    int result;
    if (!valid_id(id)) { return -1; }
    make_item_path(TRASH_FILES, id, data_path);
    make_item_path(TRASH_INFO, id, info_path);
    result = merlin_fs_remove(data_path, 0);
    if (result == 1) { merlin_fs_remove(info_path, 0); }
    return result;
}

int merlin_trash_empty(void)
{
    merlin_file_entry files[MERLIN_TRASH_CAPACITY];
    int count = merlin_fs_list(TRASH_FILES, files, MERLIN_TRASH_CAPACITY);
    int removed = 0;
    int i;
    if (count < 0) { return -1; }
    for (i = 0; i < count; i++) {
        if (valid_id(files[i].name) &&
            merlin_trash_delete(files[i].name) == 1) { removed++; }
    }
    return removed;
}
