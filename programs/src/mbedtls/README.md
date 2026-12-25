# MerlinOS HTTPS transport

MerlinOS vendors Mbed TLS 4.2.0 under `third_party/mbedtls` and builds the
TLS/X.509/PSA libraries for 32-bit freestanding applications. The selected
profile is TLS 1.2 with ECDHE, AES-GCM, RSA/ECDSA certificate verification,
the system clock, and hardware RDRAND entropy. If the CPU does not expose a
working RDRAND instruction, TLS fails closed instead of using predictable
randomness.

`/etc/cacert.pem` is the Mozilla CA bundle from curl.se. TLS verifies both the
certificate chain and the URL hostname. The TCP BIO uses Merlin's persistent,
single-connection stream syscalls; the existing one-shot HTTP/TCP APIs remain
available and unchanged.

Mbed TLS is Copyright The Mbed TLS Contributors and is distributed under
Apache-2.0 OR GPL-2.0-or-later. Its full upstream license and source are kept
in `third_party/mbedtls`.
