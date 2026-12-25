#ifndef MERLIN_H
#define MERLIN_H

int merlin_write(const char *bytes, unsigned int length);
/* VGA text-console controls for recovery and early-boot applications.
   Attributes use the classic VGA high-nibble background / low-nibble text. */
int merlin_console_set_color(unsigned int attribute);
int merlin_console_set_cursor(unsigned int row, unsigned int column);
void merlin_console_clear(void);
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

/* Optional, additive retained-control styling.  A zero flags field keeps the
 * original Merlin widget appearance and behavior. Pixel images are RGB32
 * arrays generated into the application by xml2code (no runtime asset I/O). */
typedef struct MerlinUIStyle {
    unsigned int flags;
    unsigned int bgcolor;
    unsigned int text_color;
    unsigned int text_highlight_color;
    unsigned int cellbg_color;
    unsigned int cell_text_highlight_color;
    unsigned int border_color;
    unsigned int selection_bgcolor;
    int text_align;
    int vertical_align;
    int font_weight;
    int padding;
    int border_width;
    int image_width;
    int image_height;
    const unsigned int *bgimage;
} MerlinUIStyle;

enum {
    MERLIN_STYLE_BGCOLOR = 1u,
    MERLIN_STYLE_TEXT_COLOR = 2u,
    MERLIN_STYLE_TEXT_HIGHLIGHT_COLOR = 4u,
    MERLIN_STYLE_CELLBG_COLOR = 8u,
    MERLIN_STYLE_CELL_TEXT_HIGHLIGHT_COLOR = 16u,
    MERLIN_STYLE_BORDER_COLOR = 32u,
    MERLIN_STYLE_SELECTION_BGCOLOR = 64u,
    MERLIN_STYLE_TEXT_ALIGN = 128u,
    MERLIN_STYLE_VERTICAL_ALIGN = 256u,
    MERLIN_STYLE_FONT_BOLD = 512u,
    MERLIN_STYLE_PADDING = 1024u,
    MERLIN_STYLE_BORDER_WIDTH = 2048u,
    MERLIN_STYLE_BGIMAGE = 4096u
};

enum {
    MERLIN_TEXT_ALIGN_LEFT = 0,
    MERLIN_TEXT_ALIGN_CENTER = 1,
    MERLIN_TEXT_ALIGN_RIGHT = 2,
    MERLIN_VERTICAL_ALIGN_TOP = 0,
    MERLIN_VERTICAL_ALIGN_MIDDLE = 1,
    MERLIN_VERTICAL_ALIGN_BOTTOM = 2,
    MERLIN_FONT_WEIGHT_NORMAL = 0,
    MERLIN_FONT_WEIGHT_BOLD = 1
};

/*
 * NewButton keeps its original seven fields and click behavior. Call
 * merlin_gui_button_init() to enable the additive type/state API: push,
 * toggle, checkbox, radio, hover, held, disabled, and checked.
 */
typedef struct NewButton {
    int x;
    int y;
    int width;
    int height;
    const char *label;
    unsigned int flags;
    int pressed;
    /* Extended state is enabled by merlin_gui_button_init(); legacy buttons
       that only fill the original fields keep their original behavior. */
    int type;
    int state;
    int checked;
    int armed;
    int hovered;
    int group;
    MerlinUIStyle style;
} NewButton;

enum {
    MERLIN_BUTTON_MERLIN_LOGO = 1,
    MERLIN_BUTTON_DISABLED = 2,
    MERLIN_BUTTON_NONCLICKABLE = 4,
    MERLIN_BUTTON_STYLED = 8
};
#define MERLIN_BUTTON_EXTENDED 0x80000000u

enum {
    MERLIN_BUTTON_TYPE_PUSH = 0,
    MERLIN_BUTTON_TYPE_TOGGLE = 1,
    MERLIN_BUTTON_TYPE_CHECKBOX = 2,
    MERLIN_BUTTON_TYPE_RADIO = 3,
    MERLIN_BUTTON_STATE_IDLE = 0,
    MERLIN_BUTTON_STATE_HOVER = 1,
    MERLIN_BUTTON_STATE_HELD = 2,
    MERLIN_BUTTON_STATE_DISABLED = 3,
    MERLIN_BUTTON_STATE_CHECKED = 4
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
int merlin_gui_button_init(NewButton *button, int x, int y,
    int width, int height, const char *label, unsigned int flags);
int merlin_gui_button_set_style(NewButton *button,
    const MerlinUIStyle *style);
int merlin_gui_button_set_type(NewButton *button, int type, int group);
int merlin_gui_button_set_enabled(NewButton *button, int enabled);
int merlin_gui_button_set_clickable(NewButton *button, int clickable);
int merlin_gui_button_set_held(NewButton *button, int held);
int merlin_gui_button_set_checked(NewButton *button, int checked);
int merlin_gui_button_is_checked(const NewButton *button);
int merlin_gui_button_set_state(NewButton *button, int state);
int merlin_gui_button_get_state(const NewButton *button);
int merlin_gui_button_group_select(NewButton *buttons, unsigned int count,
    unsigned int selected);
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
 * Reusable modal dialogs and context popups, drawn inside the caller's
 * managed window. Create either with New... or Make...; the names are
 * aliases. DialogRun returns the selected app-defined result, or -1 for
 * Escape/API failure. PopupRun returns the selected item value, or -1 when
 * dismissed. Redraw the app surface after either Run call returns.
 */
typedef struct MerlinDialog MerlinDialog;
typedef struct MerlinPopup MerlinPopup;

enum {
    MERLIN_DIALOG_MAX_BUTTONS = 4,
    MERLIN_POPUP_MAX_ITEMS = 32,
    MERLIN_UI_DISMISSED = -1
};

MerlinDialog *NewDialog(const char *title, const char *content,
    int width, int height);
MerlinDialog *MakeDialog(const char *title, const char *content,
    int width, int height);
int DialogSetTitle(MerlinDialog *dialog, const char *title);
int DialogSetContent(MerlinDialog *dialog, const char *content);
int DialogSetPosition(MerlinDialog *dialog, int x, int y);
int DialogSetSize(MerlinDialog *dialog, int width, int height);
int DialogAddButton(MerlinDialog *dialog, const char *label, int result);
int DialogSetButtonLabel(MerlinDialog *dialog, unsigned int index,
    const char *label);
int DialogSetButtonEnabled(MerlinDialog *dialog, unsigned int index,
    int enabled);
int DialogSetDefaultButton(MerlinDialog *dialog, int index);
int DialogSetCancelButton(MerlinDialog *dialog, int index);
int DialogDraw(MerlinDialog *dialog);
int DialogRun(MerlinDialog *dialog);
void DialogDestroy(MerlinDialog *dialog);

MerlinPopup *NewPopup(int x, int y, int width);
MerlinPopup *MakePopup(int x, int y, int width);
int PopupSetPosition(MerlinPopup *popup, int x, int y);
int PopupSetWidth(MerlinPopup *popup, int width);
int PopupAddItem(MerlinPopup *popup, const char *label, int value);
int PopupAddSeparator(MerlinPopup *popup);
int PopupSetItemEnabled(MerlinPopup *popup, unsigned int index,
    int enabled);
int PopupDraw(MerlinPopup *popup);
int PopupRun(MerlinPopup *popup);
void PopupDestroy(MerlinPopup *popup);

/* Reusable form controls. Coordinates are local to the managed app window. */
typedef struct MerlinTextField MerlinTextField;
typedef struct MerlinListBox MerlinListBox;
typedef struct MerlinComboBox MerlinComboBox;
typedef struct MerlinUIContext MerlinUIContext;

enum {
    MERLIN_UI_EVENT_IGNORED = 0,
    MERLIN_UI_EVENT_HANDLED = 1,
    MERLIN_UI_EVENT_CHANGED = 2,
    MERLIN_UI_EVENT_ACTIVATED = 3,
    MERLIN_UI_EVENT_FOCUS_CHANGED = 4,
    MERLIN_UI_MAX_CONTROLS = 32,
    MERLIN_UI_MAX_ITEMS = 64,
    MERLIN_UI_TEXT_MAX_CAPACITY = 1024
};

MerlinTextField *NewTextField(int x, int y, int width, int height,
    const char *initial_value, unsigned int capacity);
int TextFieldSetValue(MerlinTextField *field, const char *value);
const char *TextFieldGetValue(const MerlinTextField *field);
int TextFieldSetReadOnly(MerlinTextField *field, int read_only);
int TextFieldSetEnabled(MerlinTextField *field, int enabled);
int TextFieldSetBounds(MerlinTextField *field, int x, int y,
    int width, int height);
int TextFieldSetStyle(MerlinTextField *field, const MerlinUIStyle *style);
int TextFieldDraw(MerlinTextField *field);
void TextFieldDestroy(MerlinTextField *field);

MerlinListBox *NewListBox(int x, int y, int width, int height);
int ListBoxAddItem(MerlinListBox *list, const char *label, int value);
int ListBoxSetItemEnabled(MerlinListBox *list, unsigned int index,
    int enabled);
int ListBoxSetSelected(MerlinListBox *list, int index);
int ListBoxGetSelectedIndex(const MerlinListBox *list);
int ListBoxGetSelectedValue(const MerlinListBox *list, int *value);
int ListBoxSetEnabled(MerlinListBox *list, int enabled);
int ListBoxSetBounds(MerlinListBox *list, int x, int y,
    int width, int height);
int ListBoxSetStyle(MerlinListBox *list, const MerlinUIStyle *style);
int ListBoxScroll(MerlinListBox *list, int rows);
int ListBoxDraw(MerlinListBox *list);
void ListBoxDestroy(MerlinListBox *list);

MerlinComboBox *NewComboBox(int x, int y, int width);
int ComboBoxAddItem(MerlinComboBox *combo, const char *label, int value);
int ComboBoxSetItemEnabled(MerlinComboBox *combo, unsigned int index,
    int enabled);
int ComboBoxSetSelected(MerlinComboBox *combo, int index);
int ComboBoxGetSelectedIndex(const MerlinComboBox *combo);
int ComboBoxGetSelectedValue(const MerlinComboBox *combo, int *value);
int ComboBoxSetEnabled(MerlinComboBox *combo, int enabled);
int ComboBoxSetBounds(MerlinComboBox *combo, int x, int y, int width);
int ComboBoxSetStyle(MerlinComboBox *combo, const MerlinUIStyle *style);
int ComboBoxDraw(MerlinComboBox *combo);
void ComboBoxDestroy(MerlinComboBox *combo);

/* UIAdd* returns a stable control index. UIHandleEvent returns a MERLIN_UI_EVENT_*
   value and writes the activated control index, or -1 when none was activated. */
MerlinUIContext *NewUIContext(void);
int UIAddButton(MerlinUIContext *context, NewButton *button);
int UIAddTextField(MerlinUIContext *context, MerlinTextField *field);
int UIAddListBox(MerlinUIContext *context, MerlinListBox *list);
int UIAddComboBox(MerlinUIContext *context, MerlinComboBox *combo);
int UISetFocus(MerlinUIContext *context, int control_index);
int UIGetFocus(const MerlinUIContext *context);
int UIHandleEvent(MerlinUIContext *context,
    const merlin_window_event *event, int *activated_control);
int UIDraw(MerlinUIContext *context);
void UIDestroy(MerlinUIContext *context);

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
/* Full MerlinFS capacity snapshot (syscall 58). Sector fields are authoritative;
   divide data-sector counts by two for KiB. Table counts include files and dirs. */
typedef struct merlin_fs_statfs_info {
    unsigned int total_sectors;
    unsigned int data_sectors_total;
    unsigned int data_sectors_used;
    unsigned int data_sectors_free;
    unsigned int table_entries_total;
    unsigned int table_entries_used;
    unsigned int table_entries_free;
    unsigned int regular_files;
    unsigned int directories;
    unsigned int sector_size_bytes;
    unsigned int reserved_sectors;
    unsigned int data_start_sector;
    unsigned int bitmap_sectors;
} merlin_fs_statfs_info;
int merlin_fs_statfs(merlin_fs_statfs_info *info);
/* Read-only consistency scan (syscall 59). A zero return means the report was
   completed; report->issues is zero only when the filesystem is clean. */
typedef struct merlin_fsck_report {
    unsigned int entries_used;
    unsigned int entries_capacity;
    unsigned int regular_files;
    unsigned int directories;
    unsigned int referenced_data_sectors;
    unsigned int bitmap_used_data_sectors;
    unsigned int orphan_data_sectors;
    unsigned int unmarked_data_sectors;
    unsigned int duplicate_paths;
    unsigned int invalid_entries;
    unsigned int missing_parent_directories;
    unsigned int overlapping_extents;
    unsigned int extent_bitmap_errors;
    unsigned int metadata_bitmap_errors;
    unsigned int issues;
} merlin_fsck_report;
int merlin_fsck(merlin_fsck_report *report);
/* Backup-first bitmap repair (syscall 60). Returns 0 after repair, 1 when the
   filesystem was already clean, -2 for structural corruption, -3 when a
   backup path/table slot/contiguous safe extent is unavailable, -6 if
   post-repair verification reports issues, and -1 for I/O or memory failures.
   backup_number is 0..99 after the backup is published and 0xFFFFFFFF when no
   backup was made. The backup is /home/fsck-bitmap-NN.bak. */
typedef struct merlin_fsck_repair_result {
    merlin_fsck_report report;
    unsigned int backup_number;
} merlin_fsck_repair_result;
int merlin_fsck_repair(merlin_fsck_repair_result *result);

/* Additive descriptor API (syscall IDs 44-49). Descriptors are per-process,
   limited to 16 open files per process, and currently identify regular files.
   Open flags are a bitmask; READ or WRITE is required. CREATE, TRUNC and APPEND
   each require WRITE. Calls return byte counts/offsets, 0 on close/stat success,
   and a negative value on error. */
#define MERLIN_FD_READ   1
#define MERLIN_FD_WRITE  2
#define MERLIN_FD_CREATE 4
#define MERLIN_FD_TRUNC  8
#define MERLIN_FD_APPEND 16
#define MERLIN_SEEK_SET  0
#define MERLIN_SEEK_CUR  1
#define MERLIN_SEEK_END  2
typedef struct merlin_fd_info {
    unsigned int size_bytes;
    unsigned int type;       /* 1 = regular file */
    unsigned int offset;
    unsigned int open_flags;
} merlin_fd_info;
int merlin_fd_open(const char *path, int flags);
int merlin_fd_close(int fd);
int merlin_fd_read(int fd, void *buffer, unsigned int count);
int merlin_fd_write(int fd, const void *buffer, unsigned int count);
int merlin_fd_seek(int fd, int offset, int whence);
int merlin_fd_stat(int fd, merlin_fd_info *info);

/* OTA boot-volume controls. Boot state packs kernel_size * 4 + active_slot * 2
 * + recovery_pending; active_slot is 0 (A) or 1 (B). Slot transfers are
 * bounded to 16 KiB per call and target A=0, B=1, recovery=2. */
int merlin_ota_boot_state(void);
int merlin_ota_boot_set_state(int recovery_pending, int active_slot,
    unsigned int kernel_size);
/* Mark a newly installed kernel as a trial slot. `previous_slot` is restored
 * automatically if the trial kernel fails to reach a ready graphical shell
 * within `attempts` boots (currently bounded to 1 or 2). */
int merlin_ota_boot_trial_begin(int previous_slot, int active_slot,
    unsigned int previous_kernel_size, unsigned int kernel_size,
    unsigned int attempts);
int merlin_ota_boot_read(int slot, unsigned int offset, void *buffer,
    unsigned int length);
int merlin_ota_boot_write(int slot, unsigned int offset,
    const void *buffer, unsigned int length);
int merlin_reboot(void);

/* Process info returns 1 for a live slot, 0 for an empty slot, negative on error. */
int merlin_process_info(int slot, merlin_process_snapshot *snapshot);
int merlin_process_kill(int pid);
int merlin_uptime_seconds(void);
int merlin_network_info_get(merlin_network_info *info);
int merlin_network_dhcp(void);
int merlin_network_ping(const char *ipv4, merlin_ping_result *result);
/* Perform one bounded TCP byte exchange. The host may be an IPv4 literal or
   DNS name. The request is sent as one segment (at most 480 bytes); response
   is copied into caller storage (at most 1 MiB). Returns received bytes. */
int merlin_network_tcp_exchange(const char *host, unsigned int port,
    const void *request, unsigned int request_length,
    void *response, unsigned int response_capacity);
/* A single persistent TCP stream is available at a time system-wide. The
   returned handle is currently 1; close it on every success/error path.
   send accepts up to 480 bytes per call; receive accepts up to 16 KiB and
   returns 0 on peer close or a negative value on timeout/error. */
int merlin_network_tcp_connect(const char *host, unsigned int port);
int merlin_network_tcp_send(int handle, const void *data, unsigned int length);
int merlin_network_tcp_receive(int handle, void *data, unsigned int capacity,
    unsigned int timeout_ms);
int merlin_network_tcp_close(int handle);
/* HTTP/1.0 and HTTP/1.1 GET client for plain http:// URLs. Returns body bytes,
   or a negative error; status_code receives the HTTP response status. */
int merlin_http_get(const char *url, void *body, unsigned int body_capacity,
    int *status_code);
/* HTTPS GET with certificate-chain and hostname verification using the
   system CA bundle at /etc/cacert.pem. Negative values use the
   MERLIN_HTTPS_ERROR_* codes below. */
int merlin_https_get(const char *url, void *body, unsigned int body_capacity,
    int *status_code);
/* Detail from the most recent TLS operation; useful with an HTTPS error code. */
int merlin_tls_last_error_code(void);
const char *merlin_tls_last_error_message(void);
/* Converts HTTP/HTTPS negative results into a short diagnostic string. */
const char *merlin_http_error_string(int result);

enum {
    MERLIN_HTTPS_ERROR_INVALID_ARGUMENT = -20,
    MERLIN_HTTPS_ERROR_CRYPTO_INIT = -21,
    MERLIN_HTTPS_ERROR_CA_BUNDLE = -22,
    MERLIN_HTTPS_ERROR_TLS_CONFIG = -23,
    MERLIN_HTTPS_ERROR_TLS_SETUP = -24,
    MERLIN_HTTPS_ERROR_HOSTNAME = -25,
    MERLIN_HTTPS_ERROR_NETWORK = -26,
    MERLIN_HTTPS_ERROR_DNS = -27,
    MERLIN_HTTPS_ERROR_ARP = -28,
    MERLIN_HTTPS_ERROR_TCP_CONNECT = -29,
    MERLIN_HTTPS_ERROR_HANDSHAKE = -30,
    MERLIN_HTTPS_ERROR_CERTIFICATE = -31,
    MERLIN_HTTPS_ERROR_TLS_WRITE = -32,
    MERLIN_HTTPS_ERROR_TLS_READ = -33,
    MERLIN_HTTPS_ERROR_EMPTY_RESPONSE = -34,
    MERLIN_HTTPS_ERROR_CA_PARSE = -35
};
/* RTC time split into a day count and seconds within that day. */
int merlin_clock_get(merlin_clock_time *time);
/* Spawn returns the child's PID; optional argument becomes argv[1]. */
int merlin_spawn(const char *program, const char *argument);
/* Launch a detached service. Its stdin is closed and writes to stdout/stderr
 * are redirected to log_path, or discarded when log_path is /dev/null. */
int merlin_spawn_service(const char *program, const char *log_path);
/* Foreground/waitable process helpers. The child is not auto-reaped. */
int merlin_spawn_waitable(const char *program, const char *argument);
int merlin_waitpid(int pid, int *exit_status);
/* Desktop settings are saved to persistent MerlinFS configuration. */
int merlin_desktop_add_icon(const char *path);
int merlin_desktop_set_wallpaper(const char *png_path);
int merlin_desktop_set_theme(int theme);

/* Reusable, event-driven multi-page installer/setup wizard SDK. The wizard
   uses the caller's managed window; WizardRun returns 1 on Finish, 0 on
   Cancel, and a negative value when the display/input API fails. */
typedef struct MerlinWizard MerlinWizard;
MerlinWizard *CreateNewWizard(const char *title);
int WizardSetWelcome(MerlinWizard *wizard, const char *heading,
    const char *body);
int WizardSetLicense(MerlinWizard *wizard, const char *text,
    int require_acceptance);
int WizardAddCheckbox(MerlinWizard *wizard, const char *label,
    int initially_checked);
int WizardAddRadio(MerlinWizard *wizard, const char *label, int group,
    int initially_selected);
int WizardAddTextField(MerlinWizard *wizard, const char *label,
    const char *initial_value, unsigned int capacity);
int WizardSetButtonLabels(MerlinWizard *wizard, const char *back,
    const char *next, const char *cancel, const char *finish);
int WizardRun(MerlinWizard *wizard);
int WizardGetCheckbox(const MerlinWizard *wizard, unsigned int item);
int WizardGetRadio(const MerlinWizard *wizard, int group);
const char *WizardGetText(const MerlinWizard *wizard, unsigned int item);
void WizardDestroy(MerlinWizard *wizard);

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
