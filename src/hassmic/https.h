/* Media over HTTPS (issue #30): what Home Assistant hands us for TTS, announcements and play_media when it serves
 * HTTPS itself, fetched through http.c (hassmic's own TLS, tls.c) and handed on as a socket like a plain http:// fetch. */
#ifndef HTTPS_H
#define HTTPS_H

struct https_stream;

/* GET url (https://, redirects followed); a socket that reads the body, or -1 (logged).  Blocks until the response's
 * headers are in. On success, length is the declared body length or -1 if unknown. */
int https_open(const char *url, struct https_stream **out, long long *length);
/* Release the stream after closing its body socket. Returns -1 on a transfer failure observed by the reader. */
int https_close(struct https_stream *stream);

/* Check the server's certificate against the system's CAs and its name (setting "https_verify", on by default); 0
 * accepts any certificate (self-signed, or not naming the address Home Assistant gives out).  -1 reads */
int https_verify(int set);
#endif
