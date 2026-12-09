#ifndef MERLIN_H
#define MERLIN_H

int merlin_write(const char *bytes, unsigned int length);
int getchar(void);
int putchar(int ch);
int puts(const char *text);
int printf(const char *format, ...);

void *memcpy(void *destination, const void *source, unsigned int count);
void *memmove(void *destination, const void *source, unsigned int count);
void *memset(void *destination, int value, unsigned int count);
int memcmp(const void *left, const void *right, unsigned int count);

unsigned int strlen(const char *text);
int strcmp(const char *left, const char *right);
char *strcpy(char *destination, const char *source);
char *strncpy(char *destination, const char *source, unsigned int count);

void *malloc(unsigned int size);
void *calloc(unsigned int count, unsigned int size);
void *realloc(void *pointer, unsigned int size);
void free(void *pointer);

void *merlin_dlopen(const char *filename);
void *merlin_dlsym(void *handle, const char *symbol);
int merlin_dlclose(void *handle);

/*
 * MerlinOS framebuffer SDK. Colors use 0xRRGGBB. Drawing is clipped to the
 * active display; call merlin_gui_present() after a group of drawing calls.
 * GUI calls return 0 on success and a negative value if unavailable/invalid.
 */
typedef struct merlin_display_info {
    unsigned int width;
    unsigned int height;
    unsigned int pitch;
    unsigned int bits_per_pixel;
    unsigned int flags;
} merlin_display_info;

/* Fixed 56-byte, 32-bit syscall packet used by the SDK wrappers. */
typedef struct merlin_gui_request {
    unsigned int size;
    unsigned int operation;
    int x;
    int y;
    int width;
    int height;
    unsigned int color;
    const char *text;
    unsigned int text_length;
    unsigned int screen_width;
    unsigned int screen_height;
    unsigned int pitch;
    unsigned int bits_per_pixel;
    unsigned int flags;
} merlin_gui_request;

typedef struct merlin_window_event {
    unsigned int type;
    int x;
    int y;
    unsigned int buttons;
    int key;
    unsigned int modifiers;
    unsigned int scancode;
    unsigned int dropped_events;
} merlin_window_event;

/*
 * NewButton is a reusable classic Merlin taskbar-style button. Set flags to
 * MERLIN_BUTTON_MERLIN_LOGO to draw Merlin's small logo; pressed is managed
 * by merlin_gui_button_event() and drives the sunken bevel while held.
 */
typedef struct NewButton {
    int x;
    int y;
    int width;
    int height;
    const char *label;
    unsigned int flags;
    int pressed;
} NewButton;

enum {
    MERLIN_BUTTON_MERLIN_LOGO = 1
};

typedef struct merlin_file_entry {
    char name[32];
    unsigned int size;
    unsigned int flags;
} merlin_file_entry;

typedef struct merlin_process_snapshot {
    unsigned int array_length;
    unsigned int array_type;
    int pid;
    int parent_pid;
    int state;
    int exit_code;
    int wake_tick;
    int name_cells[32];
} merlin_process_snapshot;

typedef struct merlin_network_info {
    unsigned int array_length;
    unsigned int array_type;
    int adapter_ready;
    int configured;
    int mac[6];
    int ipv4[4];
    int netmask[4];
    int gateway[4];
} merlin_network_info;

typedef struct merlin_ping_result {
    unsigned int array_length;
    unsigned int array_type;
    unsigned int bytes;
    unsigned int sequence;
    unsigned int ttl;
    unsigned int time_ms;
} merlin_ping_result;

typedef struct merlin_clock_time {
    unsigned int array_length;
    unsigned int array_type;
    int days_since_epoch;
    int seconds_today;
} merlin_clock_time;

enum {
    MERLIN_GUI_TEXT_PRIMARY = 0x000000,
    MERLIN_GUI_TEXT_SECONDARY = 0x303030,
    MERLIN_GUI_TEXT_MUTED = 0x505050
};

enum {
    MERLIN_EVENT_KEY_DOWN = 1,
    MERLIN_EVENT_KEY_UP = 2,
    MERLIN_EVENT_MOUSE_MOVE = 3,
    MERLIN_EVENT_MOUSE_DOWN = 4,
    MERLIN_EVENT_MOUSE_UP = 5,
    MERLIN_EVENT_FOCUS = 6,
    MERLIN_EVENT_BLUR = 7,
    MERLIN_EVENT_RESIZE = 8,
    MERLIN_MOD_SHIFT = 1,
    MERLIN_MOD_CTRL = 2,
    MERLIN_MOD_ALT = 4
};

int merlin_gui_get_info(merlin_display_info *info);
int merlin_gui_fill_rect(int x, int y, int width, int height,
    unsigned int color);
int merlin_gui_draw_line(int x1, int y1, int x2, int y2,
    unsigned int color);
int merlin_gui_draw_text(int x, int y, unsigned int color,
    const char *text);
int merlin_gui_new_button(NewButton *button);
/* Returns 1 when a press begun inside is released inside, otherwise 0. */
int merlin_gui_button_event(NewButton *button,
    const merlin_window_event *event);
int merlin_gui_present(void);
int merlin_gui_reset_desktop(void);

/*
 * Managed application windows. A process may own one window at a time.
 * Drawing calls above use window-local client coordinates after open().
 * The kernel routes input events and composites the retained app surface.
 * Closing via the title bar or merlin_window_close() terminates the process.
 */
int merlin_window_open(const char *title, int width, int height);
int merlin_window_poll_event(merlin_window_event *event);
int merlin_window_wait_event(merlin_window_event *event);
int merlin_window_close(void);
void merlin_yield(void);
int merlin_sleep_ms(unsigned int milliseconds);
int merlin_gui_draw_pixels(int x, int y, int width, int height,
    const unsigned int *rgb_pixels);

/*
 * Persistent MerlinFS access. list returns an entry count; read returns bytes
 * read; write, mkdir, remove, copy, and move return 1 on success. Read buffers
 * are capped at 1 MiB and writes at 4 KiB. fs_list accepts up to 64 entries.
 * fs_type returns 1 for a file, 2 for a directory, and -1 when unresolved.
 */
int merlin_fs_list(const char *path, merlin_file_entry *entries,
    unsigned int capacity);
int merlin_fs_read(const char *path, void *buffer, unsigned int capacity);
int merlin_fs_write(const char *path, const void *buffer,
    unsigned int length);
int merlin_fs_mkdir(const char *path);
int merlin_fs_remove(const char *path, int directory);
int merlin_fs_copy(const char *source, const char *destination);
int merlin_fs_move(const char *source, const char *destination);
int merlin_fs_type(const char *path);

/* Process info returns 1 for a live slot, 0 for an empty slot, negative on error. */
int merlin_process_info(int slot, merlin_process_snapshot *snapshot);
int merlin_process_kill(int pid);
int merlin_uptime_seconds(void);
int merlin_network_info_get(merlin_network_info *info);
int merlin_network_dhcp(void);
int merlin_network_ping(const char *ipv4, merlin_ping_result *result);
/* RTC time split into a day count and seconds within that day. */
int merlin_clock_get(merlin_clock_time *time);
/* Spawn returns the child's PID; optional argument becomes argv[1]. */
int merlin_spawn(const char *program, const char *argument);
/* Desktop settings are saved to persistent MerlinFS configuration. */
int merlin_desktop_add_icon(const char *path);
int merlin_desktop_set_wallpaper(const char *png_path);
int merlin_desktop_set_theme(int theme);

enum {
    MERLIN_FILE_DIRECTORY = 1,
    MERLIN_PROCESS_READY = 1,
    MERLIN_PROCESS_RUNNING = 2,
    MERLIN_PROCESS_BLOCKED_READ = 3,
    MERLIN_PROCESS_BLOCKED_WAIT = 4,
    MERLIN_PROCESS_SLEEPING = 5,
    MERLIN_PROCESS_ZOMBIE = 6
};

#endif
