#include "errno.h"
#include "merlin.h"
#include "stdio.h"
#include "stdlib.h"
#include "string.h"

#define MERLIN_FILE_READ  1u
#define MERLIN_FILE_WRITE 2u
#define MERLIN_FILE_OWNED 4u
#define MERLIN_FILE_STDIN 8u
#define MERLIN_FILE_STDOUT 16u
#define MERLIN_FILE_STDERR 32u
#define MERLIN_FILE_PUSHBACK_MAX 8u

struct MerlinFILE {
    int descriptor;
    unsigned int flags;
    int error;
    int eof;
    int pushed_character;
    unsigned char pushback[MERLIN_FILE_PUSHBACK_MAX];
    unsigned int pushback_count;
};

static FILE merlin_stdin_stream = { 0, MERLIN_FILE_READ | MERLIN_FILE_STDIN, 0, 0, -1, { 0 }, 0 };
static FILE merlin_stdout_stream = { 1, MERLIN_FILE_WRITE | MERLIN_FILE_STDOUT, 0, 0, -1, { 0 }, 0 };
static FILE merlin_stderr_stream = { 2, MERLIN_FILE_WRITE | MERLIN_FILE_STDERR, 0, 0, -1, { 0 }, 0 };

FILE *stdin = &merlin_stdin_stream;
FILE *stdout = &merlin_stdout_stream;
FILE *stderr = &merlin_stderr_stream;

static int merlin_stream_valid(FILE *stream)
{
    if (stream == 0 || (stream->flags & (MERLIN_FILE_READ | MERLIN_FILE_WRITE)) == 0) {
        errno = EINVAL;
        return 0;
    }
    return 1;
}

static int merlin_mode_flags(const char *mode, unsigned int *stream_flags,
    int *open_flags)
{
    unsigned int flags = 0;
    int fdflags;
    int plus = 0;
    int binary = 0;
    const char *cursor;
    if (mode == 0 || mode[0] == '\0') { return 0; }
    switch (mode[0]) {
    case 'r':
        flags = MERLIN_FILE_READ;
        fdflags = MERLIN_FD_READ;
        break;
    case 'w':
        flags = MERLIN_FILE_WRITE;
        fdflags = MERLIN_FD_WRITE | MERLIN_FD_CREATE | MERLIN_FD_TRUNC;
        break;
    case 'a':
        flags = MERLIN_FILE_WRITE;
        fdflags = MERLIN_FD_WRITE | MERLIN_FD_CREATE | MERLIN_FD_APPEND;
        break;
    default:
        return 0;
    }
    for (cursor = mode + 1; *cursor != '\0'; cursor++) {
        if (*cursor == '+' && !plus) {
            plus = 1;
        } else if (*cursor == 'b' && !binary) {
            binary = 1;
        } else {
            return 0;
        }
    }
    if (plus) {
        flags |= MERLIN_FILE_READ | MERLIN_FILE_WRITE;
        fdflags |= MERLIN_FD_READ | MERLIN_FD_WRITE;
    }
    *stream_flags = flags;
    *open_flags = fdflags;
    return 1;
}

FILE *fopen(const char *path, const char *mode)
{
    FILE *stream;
    unsigned int flags;
    int open_flags;
    int fd;
    if (path == 0 || !merlin_mode_flags(mode, &flags, &open_flags)) {
        errno = EINVAL;
        return 0;
    }
    fd = merlin_fd_open(path, open_flags);
    if (fd < 0) {
        errno = EIO;
        return 0;
    }
    stream = (FILE *)malloc(sizeof(*stream));
    if (stream == 0) {
        merlin_fd_close(fd);
        errno = ENOMEM;
        return 0;
    }
    stream->descriptor = fd;
    stream->flags = flags | MERLIN_FILE_OWNED;
    stream->error = 0;
    stream->eof = 0;
    stream->pushed_character = -1;
    stream->pushback_count = 0;
    return stream;
}

FILE *freopen(const char *path, const char *mode, FILE *stream)
{
    unsigned int flags;
    int open_flags;
    int fd;
    if (stream == 0) { return fopen(path, mode); }
    if (!merlin_stream_valid(stream) ||
        (stream->flags & MERLIN_FILE_OWNED) == 0 || path == 0 ||
        !merlin_mode_flags(mode, &flags, &open_flags)) {
        errno = EINVAL;
        return 0;
    }
    merlin_fd_close(stream->descriptor);
    stream->descriptor = -1;
    stream->flags = 0;
    stream->error = 0;
    stream->eof = 0;
    stream->pushed_character = -1;
    stream->pushback_count = 0;
    fd = merlin_fd_open(path, open_flags);
    if (fd < 0) {
        errno = EIO;
        return 0;
    }
    stream->descriptor = fd;
    stream->flags = flags | MERLIN_FILE_OWNED;
    return stream;
}

int fflush(FILE *stream)
{
    if (stream == 0) { return 0; }
    return merlin_stream_valid(stream) ? 0 : EOF;
}

int fclose(FILE *stream)
{
    int result;
    if (!merlin_stream_valid(stream)) { return EOF; }
    if ((stream->flags & MERLIN_FILE_OWNED) == 0) {
        errno = EINVAL;
        return EOF;
    }
    result = merlin_fd_close(stream->descriptor);
    stream->flags = 0;
    free(stream);
    if (result < 0) {
        errno = EIO;
        return EOF;
    }
    return 0;
}

static int merlin_stream_read(FILE *stream, unsigned char *byte)
{
    int result;
    if (!merlin_stream_valid(stream) || (stream->flags & MERLIN_FILE_READ) == 0) {
        if (stream != 0) { stream->error = 1; }
        errno = EBADF;
        return EOF;
    }
    if (stream->pushback_count != 0) {
        *byte = stream->pushback[--stream->pushback_count];
        return 1;
    }
    if (stream->pushed_character >= 0) {
        *byte = (unsigned char)stream->pushed_character;
        stream->pushed_character = -1;
        return 1;
    }
    if ((stream->flags & MERLIN_FILE_STDIN) != 0) {
        result = getchar();
        if (result < 0) {
            stream->eof = 1;
            return 0;
        }
        *byte = (unsigned char)result;
        return 1;
    }
    result = merlin_fd_read(stream->descriptor, byte, 1);
    if (result < 0) {
        stream->error = 1;
        errno = EIO;
        return EOF;
    }
    if (result == 0) {
        stream->eof = 1;
        return 0;
    }
    return 1;
}

static int merlin_stream_write(FILE *stream, const unsigned char *bytes,
    unsigned int count)
{
    unsigned int offset = 0;
    if (!merlin_stream_valid(stream) || (stream->flags & MERLIN_FILE_WRITE) == 0) {
        if (stream != 0) { stream->error = 1; }
        errno = EBADF;
        return -1;
    }
    while (offset < count) {
        unsigned int chunk = count - offset;
        int result;
        if (chunk > 4096u) { chunk = 4096u; }
        if ((stream->flags & (MERLIN_FILE_STDOUT | MERLIN_FILE_STDERR)) != 0) {
            result = merlin_write((const char *)bytes + offset, chunk);
        } else {
            result = merlin_fd_write(stream->descriptor, bytes + offset, chunk);
        }
        if (result <= 0) {
            stream->error = 1;
            errno = EIO;
            return offset == 0 ? -1 : (int)offset;
        }
        offset += (unsigned int)result;
    }
    return (int)offset;
}

size_t fread(void *buffer, size_t size, size_t count, FILE *stream)
{
    unsigned char *bytes = (unsigned char *)buffer;
    size_t total;
    size_t done = 0;
    if (size == 0 || count == 0) { return 0; }
    if (buffer == 0) {
        if (stream != 0) { stream->error = 1; }
        errno = EINVAL;
        return 0;
    }
    if (count > 0xffffffffu / size) {
        if (stream != 0) { stream->error = 1; }
        errno = EOVERFLOW;
        return 0;
    }
    if (!merlin_stream_valid(stream) ||
        (stream->flags & MERLIN_FILE_READ) == 0) {
        if (stream != 0) { stream->error = 1; }
        errno = EBADF;
        return 0;
    }
    total = size * count;
    while (done < total) {
        unsigned int chunk = (unsigned int)(total - done);
        int result;
        if (chunk > 4096u) { chunk = 4096u; }
        if (stream->pushback_count != 0 || stream->pushed_character >= 0) {
            int byte_result = merlin_stream_read(stream, bytes + done);
            if (byte_result <= 0) { break; }
            done++;
        } else if ((stream->flags & MERLIN_FILE_STDIN) != 0) {
            unsigned int i;
            for (i = 0; i < chunk; i++) {
                int byte_result = merlin_stream_read(stream, bytes + done + i);
                if (byte_result <= 0) { break; }
            }
            done += i;
            if (i != chunk) { break; }
        } else {
            result = merlin_fd_read(stream->descriptor, bytes + done, chunk);
            if (result < 0) {
                stream->error = 1;
                errno = EIO;
                break;
            }
            if (result == 0) {
                stream->eof = 1;
                break;
            }
            done += (unsigned int)result;
            if ((unsigned int)result < chunk) { break; }
        }
    }
    return done / size;
}

size_t fwrite(const void *buffer, size_t size, size_t count, FILE *stream)
{
    const unsigned char *bytes = (const unsigned char *)buffer;
    size_t total;
    int written;
    if (size == 0 || count == 0) { return 0; }
    if (buffer == 0 || count > 0xffffffffu / size) {
        if (stream != 0) { stream->error = 1; }
        errno = buffer == 0 ? EINVAL : EOVERFLOW;
        return 0;
    }
    total = size * count;
    written = merlin_stream_write(stream, bytes, (unsigned int)total);
    return written < 0 ? 0 : (size_t)written / size;
}

int fseek(FILE *stream, long offset, int origin)
{
    int result;
    long long actual_offset = (long long)offset;
    if (!merlin_stream_valid(stream) ||
        (stream->flags & MERLIN_FILE_OWNED) == 0 || origin < SEEK_SET ||
        origin > SEEK_END) {
        if (stream != 0) { stream->error = 1; }
        errno = EINVAL;
        return -1;
    }
    if (origin == SEEK_CUR) {
        actual_offset -= (long long)stream->pushback_count +
            (stream->pushed_character >= 0 ? 1ll : 0ll);
    }
    if (actual_offset < -0x7ffffe00ll || actual_offset > 0x7ffffe00ll) {
        stream->error = 1;
        errno = EINVAL;
        return -1;
    }
    result = merlin_fd_seek(stream->descriptor, (int)actual_offset, origin);
    if (result < 0) {
        stream->error = 1;
        errno = ESPIPE;
        return -1;
    }
    stream->eof = 0;
    stream->pushed_character = -1;
    stream->pushback_count = 0;
    return 0;
}

long ftell(FILE *stream)
{
    int result;
    if (!merlin_stream_valid(stream) ||
        (stream->flags & MERLIN_FILE_OWNED) == 0) {
        errno = ESPIPE;
        return -1L;
    }
    result = merlin_fd_seek(stream->descriptor, 0, SEEK_CUR);
    if (result < 0) {
        stream->error = 1;
        errno = ESPIPE;
        return -1L;
    }
    return (long)result - (long)stream->pushback_count -
        (stream->pushed_character >= 0 ? 1L : 0L);
}

void rewind(FILE *stream)
{
    if (fseek(stream, 0, SEEK_SET) == 0) { clearerr(stream); }
}

int fgetpos(FILE *stream, fpos_t *position)
{
    long current;
    if (position == 0) { errno = EINVAL; return -1; }
    current = ftell(stream);
    if (current < 0) { return -1; }
    *position = (fpos_t)current;
    return 0;
}

int fsetpos(FILE *stream, const fpos_t *position)
{
    if (position == 0) { errno = EINVAL; return -1; }
    return fseek(stream, *position, SEEK_SET);
}

int fgetc(FILE *stream)
{
    unsigned char byte;
    int result = merlin_stream_read(stream, &byte);
    return result <= 0 ? EOF : (int)byte;
}

int fputc(int character, FILE *stream)
{
    unsigned char byte = (unsigned char)character;
    return merlin_stream_write(stream, &byte, 1) == 1 ? byte : EOF;
}

char *fgets(char *buffer, int capacity, FILE *stream)
{
    int count = 0;
    if (buffer == 0 || capacity <= 0 || !merlin_stream_valid(stream) ||
        (stream->flags & MERLIN_FILE_READ) == 0) {
        if (stream != 0) { stream->error = 1; }
        errno = EINVAL;
        return 0;
    }
    while (count + 1 < capacity) {
        int character = fgetc(stream);
        if (character == EOF) {
            if (count == 0) { return 0; }
            break;
        }
        buffer[count++] = (char)character;
        if (character == '\n') { break; }
    }
    buffer[count] = '\0';
    return buffer;
}

int fputs(const char *text, FILE *stream)
{
    size_t length;
    int result;
    if (text == 0) { errno = EINVAL; return EOF; }
    length = strlen(text);
    result = merlin_stream_write(stream, (const unsigned char *)text,
        (unsigned int)length);
    return result < 0 || (size_t)result != length ? EOF : 0;
}

int ungetc(int character, FILE *stream)
{
    if (character == EOF || !merlin_stream_valid(stream) ||
        (stream->flags & MERLIN_FILE_READ) == 0 ||
        stream->pushback_count >= MERLIN_FILE_PUSHBACK_MAX) {
        return EOF;
    }
    stream->pushback[stream->pushback_count++] = (unsigned char)character;
    stream->eof = 0;
    return (unsigned char)character;
}

int feof(FILE *stream)
{
    return merlin_stream_valid(stream) ? stream->eof != 0 : 0;
}

int ferror(FILE *stream)
{
    return merlin_stream_valid(stream) ? stream->error != 0 : 0;
}

void clearerr(FILE *stream)
{
    if (merlin_stream_valid(stream)) {
        stream->error = 0;
        stream->eof = 0;
    }
}

int fileno(FILE *stream)
{
    if (!merlin_stream_valid(stream)) { return -1; }
    return stream->descriptor;
}

int setvbuf(FILE *stream, char *buffer, int mode, size_t size)
{
    (void)buffer;
    (void)size;
    if (!merlin_stream_valid(stream)) { return -1; }
    if (mode != _IONBF) {
        errno = ENOSYS;
        return -1;
    }
    return 0;
}

void setbuf(FILE *stream, char *buffer)
{
    (void)setvbuf(stream, buffer, buffer == 0 ? _IONBF : _IOFBF, 0);
}

void perror(const char *prefix)
{
    if (prefix != 0 && *prefix != '\0') {
        (void)fputs(prefix, stderr);
        (void)fputs(": ", stderr);
    }
    (void)fputs(strerror(errno), stderr);
    (void)fputc('\n', stderr);
}

int remove(const char *path)
{
    if (path == 0) { errno = EINVAL; return -1; }
    if (merlin_fs_remove(path, 0) != 1 &&
        merlin_fs_remove(path, 1) != 1) { errno = EIO; return -1; }
    return 0;
}

int rename(const char *old_path, const char *new_path)
{
    if (old_path == 0 || new_path == 0) { errno = EINVAL; return -1; }
    if (merlin_fs_move(old_path, new_path) != 1) { errno = EIO; return -1; }
    return 0;
}

int vfprintf(FILE *stream, const char *format, va_list args)
{
    va_list measure_args;
    va_list format_args;
    char *buffer;
    int length;
    int result;
    if (!merlin_stream_valid(stream) || (stream->flags & MERLIN_FILE_WRITE) == 0 ||
        format == 0) {
        errno = EINVAL;
        return -1;
    }
    __builtin_va_copy(measure_args, args);
    length = vsnprintf(0, 0, format, measure_args);
    __builtin_va_end(measure_args);
    if (length < 0) { return -1; }
    buffer = (char *)malloc((size_t)length + 1u);
    if (buffer == 0) { errno = ENOMEM; return -1; }
    __builtin_va_copy(format_args, args);
    result = vsnprintf(buffer, (size_t)length + 1u, format, format_args);
    __builtin_va_end(format_args);
    if (result != length) {
        free(buffer);
        return -1;
    }
    result = (int)fwrite(buffer, 1, (size_t)length, stream);
    free(buffer);
    return result == length ? length : -1;
}

int fprintf(FILE *stream, const char *format, ...)
{
    va_list args;
    int result;
    __builtin_va_start(args, format);
    result = vfprintf(stream, format, args);
    __builtin_va_end(args);
    return result;
}

int vprintf(const char *format, va_list args)
{
    return vfprintf(stdout, format, args);
}

int sprintf(char *destination, const char *format, ...)
{
    va_list args;
    int result;
    __builtin_va_start(args, format);
    result = vsprintf(destination, format, args);
    __builtin_va_end(args);
    return result;
}

int snprintf(char *destination, size_t capacity, const char *format, ...)
{
    va_list args;
    int result;
    __builtin_va_start(args, format);
    result = vsnprintf(destination, capacity, format, args);
    __builtin_va_end(args);
    return result;
}

int vsprintf(char *destination, const char *format, va_list args)
{
    if (destination == 0) { errno = EINVAL; return -1; }
    return vsnprintf(destination, 0xffffffffu, format, args);
}

