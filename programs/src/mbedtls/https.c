#include "merlin.h"
#include "http_internal.h"

#include <stddef.h>
#include <stdint.h>
#include <time.h>

#include <mbedtls/ssl.h>
#include <mbedtls/x509_crt.h>
#include <mbedtls/error.h>
#include <mbedtls/net_sockets.h>
#include <mbedtls/platform_time.h>
#include <psa/crypto.h>
#include <psa/crypto_extra.h>
#include <psa/crypto_platform.h>

#define MERLIN_CA_PATH "/etc/cacert.pem"
#define MERLIN_CA_LIMIT 524288u
#define MERLIN_TLS_READ_TIMEOUT 5000u
#define MERLIN_TLS_IO_CHUNK 4096u

static int g_merlin_https_last_tls_error;
static const char *g_merlin_https_last_tls_error_text = "";

int merlin_tls_last_error_code(void)
{
    return g_merlin_https_last_tls_error;
}

const char *merlin_tls_last_error_message(void)
{
    return g_merlin_https_last_tls_error_text;
}

static void merlin_https_set_tls_error(int error_code)
{
    g_merlin_https_last_tls_error = error_code;
    if (error_code == MBEDTLS_ERR_SSL_TIMEOUT) {
        g_merlin_https_last_tls_error_text = "TCP receive timed out during TLS";
    } else if (error_code == MBEDTLS_ERR_SSL_CONN_EOF) {
        g_merlin_https_last_tls_error_text = "peer closed the TCP connection during TLS";
    } else if (error_code == MBEDTLS_ERR_SSL_HANDSHAKE_FAILURE) {
        g_merlin_https_last_tls_error_text = "peer rejected the TLS handshake";
    } else if (error_code == MBEDTLS_ERR_NET_SEND_FAILED) {
        g_merlin_https_last_tls_error_text = "TCP send failed during TLS";
    } else if (error_code == MBEDTLS_ERR_NET_RECV_FAILED) {
        g_merlin_https_last_tls_error_text = "TCP receive failed during TLS";
    } else if (error_code == MBEDTLS_ERR_SSL_ALLOC_FAILED) {
        g_merlin_https_last_tls_error_text = "TLS ran out of memory";
    } else {
        g_merlin_https_last_tls_error_text = "unclassified Mbed TLS error; use the numeric code";
    }
}

static void merlin_https_set_peer_alert(int alert)
{
    switch (alert) {
    case MBEDTLS_SSL_ALERT_MSG_HANDSHAKE_FAILURE:
        g_merlin_https_last_tls_error_text = "server sent fatal alert: handshake_failure (no acceptable TLS parameters)";
        break;
    case MBEDTLS_SSL_ALERT_MSG_PROTOCOL_VERSION:
        g_merlin_https_last_tls_error_text = "server sent fatal alert: protocol_version";
        break;
    case MBEDTLS_SSL_ALERT_MSG_INSUFFICIENT_SECURITY:
        g_merlin_https_last_tls_error_text = "server sent fatal alert: insufficient_security";
        break;
    case MBEDTLS_SSL_ALERT_MSG_UNRECOGNIZED_NAME:
        g_merlin_https_last_tls_error_text = "server rejected the TLS SNI hostname";
        break;
    case MBEDTLS_SSL_ALERT_MSG_UNKNOWN_CA:
        g_merlin_https_last_tls_error_text = "server sent fatal alert: unknown_ca";
        break;
    case MBEDTLS_SSL_ALERT_MSG_UNSUPPORTED_CERT:
        g_merlin_https_last_tls_error_text = "server sent fatal alert: unsupported certificate type";
        break;
    case MBEDTLS_SSL_ALERT_MSG_CERT_UNKNOWN:
        g_merlin_https_last_tls_error_text = "server sent fatal alert: certificate_unknown";
        break;
    case MBEDTLS_SSL_ALERT_MSG_DECODE_ERROR:
        g_merlin_https_last_tls_error_text = "server sent fatal alert: decode_error";
        break;
    case MBEDTLS_SSL_ALERT_MSG_INTERNAL_ERROR:
        g_merlin_https_last_tls_error_text = "server sent fatal alert: internal_error";
        break;
    case MBEDTLS_SSL_ALERT_MSG_UNSUPPORTED_EXT:
        g_merlin_https_last_tls_error_text = "server sent fatal alert: unsupported_extension";
        break;
    default:
        g_merlin_https_last_tls_error_text = "server sent a fatal TLS alert with an unrecognized description";
        break;
    }
}

/* Freestanding replacements for two libc helpers used by Mbed TLS. */
void explicit_bzero(void *memory, size_t length)
{
    volatile unsigned char *bytes = (volatile unsigned char *)memory;
    while (length-- != 0) { *bytes++ = 0; }
}

int inet_pton(int address_family, const char *source, void *destination)
{
    unsigned char parsed[4];
    unsigned int component = 0;
    unsigned int digits = 0;
    unsigned int value = 0;
    unsigned int i;
    if (address_family != 2) { return -1; }
    if (source == 0 || destination == 0 || source[0] == '\0') { return 0; }
    for (i = 0; ; i++) {
        unsigned char c = (unsigned char)source[i];
        if (c >= '0' && c <= '9') {
            if (++digits > 3) { return 0; }
            value = value * 10u + (unsigned int)(c - '0');
            if (value > 255u) { return 0; }
        } else if (c == '.' || c == '\0') {
            if (digits == 0 || component >= 4) { return 0; }
            parsed[component++] = (unsigned char)value;
            digits = 0;
            value = 0;
            if (c == '\0') { break; }
        } else {
            return 0;
        }
    }
    if (component != 4) { return 0; }
    memcpy(destination, parsed, sizeof(parsed));
    return 1;
}

typedef struct merlin_tls_transport {
    int handle;
} merlin_tls_transport;

static int merlin_rdrand32(uint32_t *value)
{
    uint32_t eax = 1u;
    uint32_t ebx;
    uint32_t ecx;
    uint32_t edx;
    unsigned char supported;
    unsigned char ready;
    unsigned int attempts;
    __asm__ volatile ("cpuid"
        : "+a" (eax), "=b" (ebx), "=c" (ecx), "=d" (edx)
        :
        : "cc");
    supported = (unsigned char)((ecx >> 30) & 1u);
    if (!supported) { return 0; }
    for (attempts = 0; attempts < 10u; attempts++) {
        eax = 0;
        __asm__ volatile (".byte 0x0f, 0xc7, 0xf0; setc %1"
            : "=a" (eax), "=qm" (ready)
            : "0" (eax)
            : "cc");
        if (ready) { *value = eax; return 1; }
    }
    return 0;
}

psa_status_t mbedtls_psa_external_get_random(
    mbedtls_psa_external_random_context_t *context,
    uint8_t *output, size_t output_size, size_t *output_length)
{
    size_t offset = 0;
    (void)context;
    if (output_length == 0 || (output == 0 && output_size != 0)) {
        return PSA_ERROR_INVALID_ARGUMENT;
    }
    *output_length = 0;
    while (offset < output_size) {
        uint32_t word;
        size_t amount = output_size - offset;
        if (!merlin_rdrand32(&word)) { return PSA_ERROR_INSUFFICIENT_ENTROPY; }
        if (amount > sizeof(word)) { amount = sizeof(word); }
        memcpy(output + offset, &word, (unsigned int)amount);
        offset += amount;
    }
    *output_length = output_size;
    return PSA_SUCCESS;
}

int64_t merlin_tls_time(int64_t *time_value)
{
    merlin_clock_time now;
    int64_t value = 0;
    if (merlin_clock_get(&now) == 0 && now.days_since_epoch >= 0 &&
        now.seconds_today >= 0 && now.seconds_today < 86400) {
        value = (int64_t)now.days_since_epoch * 86400 + now.seconds_today;
    }
    if (time_value != 0) { *time_value = value; }
    return value;
}

/* Mbed TLS's timeout helpers use these standard C time entry points. */
time_t time(time_t *time_value)
{
    time_t value = (time_t)merlin_tls_time(0);
    if (time_value != 0) { *time_value = value; }
    return value;
}

int clock_gettime(clockid_t clock_id, struct timespec *value)
{
    (void)clock_id;
    value->tv_sec = (time_t)merlin_uptime_seconds();
    value->tv_nsec = 0;
    return 0;
}

struct tm *mbedtls_platform_gmtime_r(const mbedtls_time_t *timestamp,
    struct tm *result)
{
    int64_t days;
    int64_t seconds;
    int year = 1970;
    int month = 0;
    int year_day = 0;
    static const int month_days[12] =
        { 31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31 };
    if (timestamp == 0 || result == 0 || *timestamp < 0) { return 0; }
    days = *timestamp / 86400L;
    seconds = *timestamp % 86400L;
    while (days >= ((year % 4 == 0 && year % 100 != 0) || year % 400 == 0 ? 366 : 365)) {
        int in_year = ((year % 4 == 0 && year % 100 != 0) || year % 400 == 0) ? 366 : 365;
        days -= in_year;
        year_day += in_year;
        year++;
    }
    year_day += (int)days;
    while (month < 11) {
        int span = month_days[month];
        if (month == 1 && ((year % 4 == 0 && year % 100 != 0) || year % 400 == 0)) {
            span++;
        }
        if (days < span) { break; }
        days -= span;
        month++;
    }
    result->tm_sec = (int)(seconds % 60);
    result->tm_min = (int)((seconds / 60) % 60);
    result->tm_hour = (int)(seconds / 3600);
    result->tm_mday = (int)days + 1;
    result->tm_mon = month;
    result->tm_year = year - 1900;
    result->tm_wday = (int)(((*timestamp / 86400) + 4) % 7);
    result->tm_yday = year_day;
    result->tm_isdst = 0;
    return result;
}

static int merlin_tls_send(void *opaque, const unsigned char *buffer, size_t length)
{
    merlin_tls_transport *transport = (merlin_tls_transport *)opaque;
    size_t offset = 0;
    if (transport == 0 || buffer == 0 || length == 0) {
        return MBEDTLS_ERR_NET_SEND_FAILED;
    }
    while (offset < length) {
        unsigned int amount = (unsigned int)(length - offset);
        int sent;
        if (amount > 480u) { amount = 480u; }
        sent = merlin_network_tcp_send(transport->handle, buffer + offset, amount);
        if (sent <= 0 || (unsigned int)sent > amount) {
            return MBEDTLS_ERR_NET_SEND_FAILED;
        }
        offset += (size_t)sent;
    }
    return (int)length;
}

static int merlin_tls_receive(void *opaque, unsigned char *buffer, size_t length)
{
    merlin_tls_transport *transport = (merlin_tls_transport *)opaque;
    unsigned int amount;
    int received;
    if (transport == 0 || buffer == 0 || length == 0) {
        return MBEDTLS_ERR_NET_RECV_FAILED;
    }
    amount = (unsigned int)length;
    if (amount > MERLIN_TLS_IO_CHUNK) { amount = MERLIN_TLS_IO_CHUNK; }
    received = merlin_network_tcp_receive(transport->handle, buffer, amount,
        MERLIN_TLS_READ_TIMEOUT);
    if (received < 0) { return MBEDTLS_ERR_SSL_TIMEOUT; }
    return received;
}

static int merlin_tls_load_roots(mbedtls_x509_crt *roots)
{
    merlin_fd_info info;
    unsigned char *pem;
    unsigned int offset = 0;
    int fd;
    int parsed;
    fd = merlin_fd_open(MERLIN_CA_PATH, MERLIN_FD_READ);
    if (fd < 0) { return -1; }
    if (merlin_fd_stat(fd, &info) != 0 || info.type != 1 ||
        info.size_bytes == 0 || info.size_bytes >= MERLIN_CA_LIMIT) {
        (void)merlin_fd_close(fd);
        return -1;
    }
    pem = (unsigned char *)malloc(info.size_bytes + 1u);
    if (pem == 0) {
        (void)merlin_fd_close(fd);
        return -1;
    }
    while (offset < info.size_bytes) {
        unsigned int amount = info.size_bytes - offset;
        int received;
        if (amount > 4096u) { amount = 4096u; }
        received = merlin_fd_read(fd, pem + offset, amount);
        if (received <= 0 || (unsigned int)received > amount) {
            free(pem);
            (void)merlin_fd_close(fd);
            return -1;
        }
        offset += (unsigned int)received;
    }
    if (merlin_fd_close(fd) != 0) {
        free(pem);
        return -1;
    }
    pem[info.size_bytes] = 0;
    parsed = mbedtls_x509_crt_parse(roots, pem,
        (size_t)info.size_bytes + 1u);
    free(pem);
    /* Mbed TLS reports the number of certificates it could not parse when a
       PEM bundle is only partly usable. Unsupported roots must not make every
       supported root unusable: verification still trusts only certificates
       that were successfully parsed, and fails closed when none were loaded. */
    if (parsed < 0 || roots->raw.len == 0) { return -2; }
    return 0;
}

int merlin_https_exchange(const char *host, unsigned int port,
    const void *request, unsigned int request_length,
    void *response, unsigned int response_capacity)
{
    mbedtls_ssl_context ssl;
    mbedtls_ssl_config config;
    mbedtls_x509_crt roots;
    merlin_tls_transport transport;
    unsigned char chunk[MERLIN_TLS_IO_CHUNK];
    unsigned int total = 0;
    int handle = -1;
    int result = -1;
    int ret;
    g_merlin_https_last_tls_error = 0;
    g_merlin_https_last_tls_error_text = "";
    if (host == 0 || request == 0 || request_length == 0 ||
        response == 0 || response_capacity == 0 || response_capacity > 1048576u ||
        port == 0 || port > 65535u) { return MERLIN_HTTPS_ERROR_INVALID_ARGUMENT; }
    if (psa_crypto_init() != PSA_SUCCESS) { return MERLIN_HTTPS_ERROR_CRYPTO_INIT; }

    mbedtls_ssl_init(&ssl);
    mbedtls_ssl_config_init(&config);
    mbedtls_x509_crt_init(&roots);
    ret = merlin_tls_load_roots(&roots);
    if (ret < 0) {
        result = ret == -2 ? MERLIN_HTTPS_ERROR_CA_PARSE :
            MERLIN_HTTPS_ERROR_CA_BUNDLE;
        goto cleanup;
    }
    ret = mbedtls_ssl_config_defaults(&config, MBEDTLS_SSL_IS_CLIENT,
        MBEDTLS_SSL_TRANSPORT_STREAM, MBEDTLS_SSL_PRESET_DEFAULT);
    if (ret != 0) {
        merlin_https_set_tls_error(ret);
        result = MERLIN_HTTPS_ERROR_TLS_CONFIG;
        goto cleanup;
    }
    mbedtls_ssl_conf_min_tls_version(&config, MBEDTLS_SSL_VERSION_TLS1_2);
    mbedtls_ssl_conf_max_tls_version(&config, MBEDTLS_SSL_VERSION_TLS1_2);
    mbedtls_ssl_conf_authmode(&config, MBEDTLS_SSL_VERIFY_REQUIRED);
    mbedtls_ssl_conf_ca_chain(&config, &roots, 0);
    ret = mbedtls_ssl_setup(&ssl, &config);
    if (ret != 0) {
        merlin_https_set_tls_error(ret);
        result = MERLIN_HTTPS_ERROR_TLS_SETUP;
        goto cleanup;
    }
    ret = mbedtls_ssl_set_hostname(&ssl, host);
    if (ret != 0) {
        merlin_https_set_tls_error(ret);
        result = MERLIN_HTTPS_ERROR_HOSTNAME;
        goto cleanup;
    }

    handle = merlin_network_tcp_connect(host, port);
    if (handle < 0) {
        result = handle == -2 ? MERLIN_HTTPS_ERROR_DNS :
            handle == -3 ? MERLIN_HTTPS_ERROR_ARP :
            handle == -4 ? MERLIN_HTTPS_ERROR_TCP_CONNECT :
            MERLIN_HTTPS_ERROR_NETWORK;
        goto cleanup;
    }
    transport.handle = handle;
    mbedtls_ssl_set_bio(&ssl, &transport, merlin_tls_send,
        merlin_tls_receive, 0);
    ret = mbedtls_ssl_handshake(&ssl);
    if (ret != 0) {
        merlin_https_set_tls_error(ret);
        if (ret == MBEDTLS_ERR_SSL_FATAL_ALERT_MESSAGE) {
            merlin_https_set_peer_alert(mbedtls_ssl_get_fatal_alert(&ssl));
        }
        result = MERLIN_HTTPS_ERROR_HANDSHAKE;
        goto cleanup;
    }
    if (mbedtls_ssl_get_verify_result(&ssl) != 0) {
        result = MERLIN_HTTPS_ERROR_CERTIFICATE;
        goto cleanup;
    }

    {
        unsigned int sent = 0;
        while (sent < request_length) {
            ret = mbedtls_ssl_write(&ssl,
                (const unsigned char *)request + sent, request_length - sent);
            if (ret <= 0) {
                merlin_https_set_tls_error(ret);
                result = MERLIN_HTTPS_ERROR_TLS_WRITE;
                goto cleanup;
            }
            sent += (unsigned int)ret;
        }
    }

    while (total < response_capacity) {
        unsigned int amount = response_capacity - total;
        if (amount > sizeof(chunk)) { amount = sizeof(chunk); }
        ret = mbedtls_ssl_read(&ssl, chunk, amount);
        if (ret > 0) {
            memcpy((unsigned char *)response + total, chunk, (unsigned int)ret);
            total += (unsigned int)ret;
            continue;
        }
        if (ret == 0 || ret == MBEDTLS_ERR_SSL_PEER_CLOSE_NOTIFY ||
            ret == MBEDTLS_ERR_SSL_CONN_EOF) { break; }
        result = MERLIN_HTTPS_ERROR_TLS_READ;
        merlin_https_set_tls_error(ret);
        goto cleanup;
    }
    if (total == 0) { result = MERLIN_HTTPS_ERROR_EMPTY_RESPONSE; goto cleanup; }
    result = (int)total;

cleanup:
    if (handle >= 0) {
        (void)mbedtls_ssl_close_notify(&ssl);
        (void)merlin_network_tcp_close(handle);
    }
    mbedtls_ssl_free(&ssl);
    mbedtls_ssl_config_free(&config);
    mbedtls_x509_crt_free(&roots);
    return result;
}
