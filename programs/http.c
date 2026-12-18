#include "merlin.h"

#define MERLIN_HTTP_RAW_LIMIT 1048576u

static int http_lower(int c)
{
    if (c >= 'A' && c <= 'Z') { return c + ('a' - 'A'); }
    return c;
}

static int http_equal_ci(const char *a, const char *b, unsigned int length)
{
    unsigned int i;
    for (i = 0; i < length; i++) {
        if (http_lower((unsigned char)a[i]) !=
            http_lower((unsigned char)b[i])) { return 0; }
    }
    return 1;
}

static int http_append(char *out, unsigned int capacity, unsigned int *length,
    const char *text, unsigned int count)
{
    unsigned int i;
    if (*length > capacity || count > capacity - *length) { return 0; }
    for (i = 0; i < count; i++) { out[*length + i] = text[i]; }
    *length += count;
    return 1;
}

static int http_append_cstr(char *out, unsigned int capacity,
    unsigned int *length, const char *text)
{
    return http_append(out, capacity, length, text, strlen(text));
}

static int http_find_header_end(const unsigned char *bytes, unsigned int length)
{
    unsigned int i;
    for (i = 0; i + 3 < length; i++) {
        if (bytes[i] == '\r' && bytes[i + 1] == '\n' &&
            bytes[i + 2] == '\r' && bytes[i + 3] == '\n') {
            return (int)(i + 4);
        }
    }
    return -1;
}

static int http_header_value(const unsigned char *bytes,
    unsigned int header_end, const char *name, unsigned int *value_start,
    unsigned int *value_length)
{
    unsigned int name_length = strlen(name);
    unsigned int line = 0;
    while (line + 1 < header_end && !(bytes[line] == '\r' && bytes[line + 1] == '\n')) {
        unsigned int end = line;
        unsigned int colon;
        while (end + 1 < header_end && !(bytes[end] == '\r' && bytes[end + 1] == '\n')) { end++; }
        colon = line;
        while (colon < end && bytes[colon] != ':') { colon++; }
        if (colon < end && colon - line == name_length &&
            http_equal_ci((const char *)bytes + line, name, name_length)) {
            unsigned int start = colon + 1;
            unsigned int finish = end;
            while (start < finish && (bytes[start] == ' ' || bytes[start] == '\t')) { start++; }
            while (finish > start && (bytes[finish - 1] == ' ' || bytes[finish - 1] == '\t')) { finish--; }
            *value_start = start;
            *value_length = finish - start;
            return 1;
        }
        line = end + 2;
    }
    return 0;
}

static int http_parse_decimal(const unsigned char *bytes, unsigned int length,
    unsigned int *value)
{
    unsigned int i;
    unsigned int result = 0;
    if (length == 0) { return 0; }
    for (i = 0; i < length; i++) {
        unsigned int digit;
        if (bytes[i] < '0' || bytes[i] > '9') { return 0; }
        digit = (unsigned int)(bytes[i] - '0');
        if (result > (0xFFFFFFFFu - digit) / 10u) { return 0; }
        result = result * 10u + digit;
    }
    *value = result;
    return 1;
}

static int http_decode_chunked(const unsigned char *source,
    unsigned int source_length, unsigned char *destination,
    unsigned int destination_capacity)
{
    unsigned int pos = 0;
    unsigned int written = 0;
    for (;;) {
        unsigned int chunk = 0;
        unsigned int digits = 0;
        while (pos < source_length && source[pos] != '\r') {
            unsigned int c = source[pos++];
            unsigned int digit;
            if (c == ';') {
                while (pos < source_length && source[pos] != '\r') { pos++; }
                break;
            }
            if (c >= '0' && c <= '9') { digit = c - '0'; }
            else if (http_lower((int)c) >= 'a' && http_lower((int)c) <= 'f') {
                digit = (unsigned int)(http_lower((int)c) - 'a' + 10);
            } else { return -1; }
            if (chunk > (0xFFFFFFFFu - digit) / 16u) { return -1; }
            chunk = chunk * 16u + digit;
            digits++;
        }
        if (digits == 0 || pos + 1 >= source_length || source[pos] != '\r' ||
            source[pos + 1] != '\n') { return -1; }
        pos += 2;
        if (chunk == 0) {
            if (pos + 1 < source_length && source[pos] == '\r' && source[pos + 1] == '\n') {
                return (int)written;
            }
            while (pos + 3 < source_length) {
                if (source[pos] == '\r' && source[pos + 1] == '\n' &&
                    source[pos + 2] == '\r' && source[pos + 3] == '\n') {
                    return (int)written;
                }
                pos++;
            }
            return -1;
        }
        if (chunk > source_length - pos || source_length - pos - chunk < 2 ||
            source[pos + chunk] != '\r' || source[pos + chunk + 1] != '\n' ||
            chunk > destination_capacity - written) { return -1; }
        memcpy(destination + written, source + pos, chunk);
        written += chunk;
        pos += chunk + 2;
    }
}

int merlin_http_get(const char *url, void *body, unsigned int body_capacity,
    int *status_code)
{
    char host[254];
    char authority[262];
    char path[300];
    char request[480];
    unsigned char *raw;
    unsigned int url_length;
    unsigned int pos;
    unsigned int host_length = 0;
    unsigned int authority_length = 0;
    unsigned int path_length = 0;
    unsigned int request_length = 0;
    unsigned int port = 80;
    unsigned int raw_capacity;
    unsigned int header_value_start;
    unsigned int header_value_length;
    unsigned int content_length = 0;
    int has_content_length = 0;
    int is_chunked = 0;
    int received;
    int header_end;
    unsigned int body_length;
    unsigned int i;
    int status;
    if (url == 0 || body == 0 || body_capacity == 0 || status_code == 0 ||
        body_capacity > MERLIN_HTTP_RAW_LIMIT) { return -1; }
    url_length = strlen(url);
    if (url_length < 8 || url_length > 700 ||
        !http_equal_ci(url, "http://", 7)) { return -1; }
    pos = 7;
    while (pos < url_length && url[pos] != '/' && url[pos] != '?' &&
        url[pos] != '#' && url[pos] != ':') {
        if ((unsigned char)url[pos] <= 32 || (unsigned char)url[pos] >= 127 ||
            url[pos] == '@' || host_length >= 253) { return -1; }
        host[host_length++] = url[pos++];
    }
    if (host_length == 0) { return -1; }
    for (i = 0; i < host_length; i++) { authority[authority_length++] = host[i]; }
    if (pos < url_length && url[pos] == ':') {
        unsigned int parsed_port = 0;
        unsigned int digits = 0;
        pos++;
        while (pos < url_length && url[pos] >= '0' && url[pos] <= '9') {
            unsigned int digit = (unsigned int)(url[pos++] - '0');
            if (parsed_port > (65535u - digit) / 10u) { return -1; }
            parsed_port = parsed_port * 10u + digit;
            digits++;
        }
        if (digits == 0 || parsed_port == 0 || parsed_port > 65535 ||
            authority_length + digits + 1 >= sizeof(authority)) { return -1; }
        port = parsed_port;
        authority[authority_length++] = ':';
        /* Copy the already-validated decimal port from the URL. */
        i = pos - digits;
        while (i < pos) { authority[authority_length++] = url[i++]; }
    }
    if (pos < url_length && url[pos] != '/' && url[pos] != '?' && url[pos] != '#') {
        return -1;
    }
    host[host_length] = '\0';
    authority[authority_length] = '\0';
    if (pos < url_length && url[pos] == '#') { return -1; }
    if (pos == url_length || url[pos] == '#') {
        path[path_length++] = '/';
    } else if (url[pos] == '?') {
        path[path_length++] = '/';
    }
    while (pos < url_length && url[pos] != '#') {
        unsigned char c = (unsigned char)url[pos++];
        if (c <= 32 || c == 127 || path_length + 1 >= sizeof(path)) { return -1; }
        path[path_length++] = (char)c;
    }
    path[path_length] = '\0';
    if (!http_append_cstr(request, sizeof(request), &request_length, "GET ") ||
        !http_append(request, sizeof(request), &request_length, path, path_length) ||
        !http_append_cstr(request, sizeof(request), &request_length, " HTTP/1.0\r\nHost: ") ||
        !http_append(request, sizeof(request), &request_length, authority, authority_length) ||
        !http_append_cstr(request, sizeof(request), &request_length,
            "\r\nConnection: close\r\nUser-Agent: MerlinPak/1\r\nAccept: */*\r\n\r\n")) {
        return -1;
    }
    raw_capacity = body_capacity + 8192u;
    if (raw_capacity < body_capacity || raw_capacity > MERLIN_HTTP_RAW_LIMIT) {
        raw_capacity = MERLIN_HTTP_RAW_LIMIT;
    }
    raw = (unsigned char *)malloc(raw_capacity);
    if (raw == 0) { return -2; }
    received = merlin_network_tcp_exchange(host, port, request, request_length,
        raw, raw_capacity);
    if (received <= 0) { free(raw); return -2; }
    header_end = http_find_header_end(raw, (unsigned int)received);
    if (header_end < 0 || (unsigned int)received < 12 ||
        !http_equal_ci((const char *)raw, "HTTP/1.", 7) || raw[7] < '0' ||
        raw[7] > '1' || raw[8] != ' ' || raw[9] < '0' || raw[9] > '9' ||
        raw[10] < '0' || raw[10] > '9' || raw[11] < '0' || raw[11] > '9') {
        free(raw);
        return -3;
    }
    status = (raw[9] - '0') * 100 + (raw[10] - '0') * 10 + raw[11] - '0';
    *status_code = status;
    if (http_header_value(raw, (unsigned int)header_end, "Content-Length",
        &header_value_start, &header_value_length)) {
        if (!http_parse_decimal(raw + header_value_start, header_value_length,
            &content_length)) { free(raw); return -3; }
        has_content_length = 1;
    }
    if (http_header_value(raw, (unsigned int)header_end, "Transfer-Encoding",
        &header_value_start, &header_value_length) &&
        http_equal_ci((const char *)raw + header_value_start, "chunked",
            header_value_length)) { is_chunked = 1; }
    body_length = (unsigned int)received - (unsigned int)header_end;
    if (is_chunked) {
        int decoded = http_decode_chunked(raw + header_end, body_length,
            (unsigned char *)body, body_capacity);
        free(raw);
        return decoded;
    }
    if (has_content_length && content_length > body_length) {
        free(raw);
        return -4;
    }
    if (has_content_length) { body_length = content_length; }
    if (body_length > body_capacity) { free(raw); return -4; }
    memcpy(body, raw + header_end, body_length);
    free(raw);
    return (int)body_length;
}
