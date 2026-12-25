#include "merlin.h"

/* Demonstrates descriptor creation, byte I/O, seeking and file metadata. */
int main(void)
{
    static const char path[] = "/home/fd-demo.txt";
    static const char message[] = "Hello through a file descriptor.\n";
    char readback[16];
    merlin_fd_info info;
    int fd = merlin_fd_open(path,
        MERLIN_FD_READ | MERLIN_FD_WRITE | MERLIN_FD_CREATE | MERLIN_FD_TRUNC);
    int result;

    if (fd < 0) {
        puts("fd-demo: open failed (is /home available?)");
        return 1;
    }
    result = merlin_fd_write(fd, message, sizeof(message) - 1u);
    if (result != (int)(sizeof(message) - 1u)) {
        puts("fd-demo: write failed");
        merlin_fd_close(fd);
        return 2;
    }
    if (merlin_fd_seek(fd, 0, MERLIN_SEEK_SET) != 0) {
        puts("fd-demo: seek failed");
        merlin_fd_close(fd);
        return 3;
    }
    result = merlin_fd_read(fd, readback, sizeof(readback) - 1u);
    if (result < 0) {
        puts("fd-demo: read failed");
        merlin_fd_close(fd);
        return 4;
    }
    readback[result] = '\0';
    printf("Read %d bytes: %s\n", result, readback);
    if (merlin_fd_stat(fd, &info) == 0) {
        printf("File size: %u bytes; current offset: %u\n",
            info.size_bytes, info.offset);
    }
    if (merlin_fd_close(fd) != 0) {
        puts("fd-demo: close failed");
        return 5;
    }
    return 0;
}
