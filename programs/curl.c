#include "merlin.h"
#include "stdio.h"

#define CURL_BODY_CAPACITY 1048576u

static int curl_url_is_https(const char *url)
{
    static const char scheme[] = "https://";
    unsigned int i;
    if (url == 0) { return 0; }
    for (i = 0; i < sizeof(scheme) - 1; i++) {
        char c = url[i];
        if (c == '\0') { return 0; }
        if (c >= 'A' && c <= 'Z') { c = (char)(c + ('a' - 'A')); }
        if (c != scheme[i]) { return 0; }
    }
    return 1;
}

static int write_stdout(const unsigned char *bytes, unsigned int length)
{
    unsigned int offset = 0;
    while (offset < length) {
        unsigned int count = length - offset;
        int written;
        if (count > 4096u) { count = 4096u; }
        written = merlin_write((const char *)bytes + offset, count);
        if (written <= 0) { return 0; }
        offset += (unsigned int)written;
    }
    return 1;
}

static int write_file(const char *path, const unsigned char *bytes,
    unsigned int length)
{
    int fd;
    unsigned int offset = 0;
    if (path == 0 || strlen(path) == 0 || strlen(path) > 31u) { return 0; }
    fd = merlin_fd_open(path, MERLIN_FD_WRITE | MERLIN_FD_CREATE | MERLIN_FD_TRUNC);
    if (fd < 0) { return 0; }
    while (offset < length) {
        unsigned int count = length - offset;
        int written;
        if (count > 4096u) { count = 4096u; }
        written = merlin_fd_write(fd, bytes + offset, count);
        if (written <= 0 || (unsigned int)written > count) {
            merlin_fd_close(fd);
            return 0;
        }
        offset += (unsigned int)written;
    }
    return merlin_fd_close(fd) == 0;
}

int main(int argc, char **argv)
{
    const char *url = 0;
    const char *output_path = 0;
    unsigned char *body;
    int status = 0;
    int length;
    int i;
    if (argc < 2) {
        puts("Usage: curl [-o FILE] URL");
        return 2;
    }
    for (i = 1; i < argc; i++) {
        if (strcmp(argv[i], "-o") == 0 || strcmp(argv[i], "--output") == 0) {
            if (i + 1 >= argc || output_path != 0) {
                puts("curl: -o requires one output path");
                return 2;
            }
            output_path = argv[++i];
        } else if (argv[i][0] == '-') {
            printf("curl: unsupported option %s\n", argv[i]);
            return 2;
        } else if (url == 0) {
            url = argv[i];
        } else {
            puts("curl: only one URL is supported per request");
            return 2;
        }
    }
    if (url == 0) { puts("curl: missing URL"); return 2; }
    body = (unsigned char *)malloc(CURL_BODY_CAPACITY);
    if (body == 0) { puts("curl: out of memory"); return 1; }
    length = curl_url_is_https(url) ?
        merlin_https_get(url, body, CURL_BODY_CAPACITY, &status) :
        merlin_http_get(url, body, CURL_BODY_CAPACITY, &status);
    if (length < 0) {
        int tls_error = curl_url_is_https(url) ?
            merlin_tls_last_error_code() : 0;
        if (tls_error != 0) {
            printf("curl: %s (Mbed TLS %d: %s)\n",
                merlin_http_error_string(length), tls_error,
                merlin_tls_last_error_message());
        } else {
            printf("curl: %s (error %d)\n",
                merlin_http_error_string(length), length);
        }
        free(body);
        return 1;
    }
    if (status < 200 || status >= 300) {
        printf("curl: server returned HTTP %d\n", status);
        free(body);
        return 1;
    }
    if (output_path != 0) {
        if (!write_file(output_path, body, (unsigned int)length)) {
            printf("curl: could not write %s\n", output_path);
            free(body);
            return 1;
        }
        printf("Saved %d bytes to %s\n", length, output_path);
    } else if (!write_stdout(body, (unsigned int)length)) {
        puts("curl: output failed");
        free(body);
        return 1;
    }
    free(body);
    return 0;
}
