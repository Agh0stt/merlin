#ifndef MERLIN_HTTP_INTERNAL_H
#define MERLIN_HTTP_INTERNAL_H

int merlin_http_parse_response(const unsigned char *raw, unsigned int received,
    void *body, unsigned int body_capacity, int *status_code);

#endif
