/* One local authority for the HTTPS media origin Home Assistant hands out (issue #490). */
#ifndef MEDIA_CA_H
#define MEDIA_CA_H
#include <stddef.h>

struct media_ca {
    char host[254], port[6], fingerprint[65];
    struct mbedtls_x509_crt *crt;
};

/* A snapshot per transfer. NULL on success (including no setting), otherwise an error message.
 * Pass a fresh struct, release its crt with tls_ca_free. */
const char *media_ca_load(struct media_ca *out);
/* NUL-terminated body (len excludes the NUL): host, port and public PEM separated by LF, or "remove".
 * Checked before an atomic save. Release out->crt with tls_ca_free even on a write error.
 * With save 0 the page can show the fingerprint before asking for confirmation. */
const char *media_ca_set(struct media_ca *out, const char *body, size_t len, int save);
#endif
