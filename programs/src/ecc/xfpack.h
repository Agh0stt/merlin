#ifndef ECC_XFPACK_H
#define ECC_XFPACK_H

#include <stddef.h>

int ecc_write_merlin_xf(const char *assembly, const char *path,
                        char *error, size_t error_capacity);

#endif
