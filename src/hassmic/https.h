/* Media over HTTPS (issue #30): what Home Assistant hands us for TTS, announcements and play_media when it serves
 * HTTPS itself, fetched through http.c (hassmic's own TLS, tls.c) and handed on as a socket like a plain http:// fetch. */
#ifndef HTTPS_H
#define HTTPS_H

/* GET url (https://, redirects followed); a socket that reads the body, or -1 (logged).  Blocks until the response's
 * headers are in.  shutdown() or close() on the socket stops the transfer.  The body read whole ends in 0; a transfer
 * that failed midway (media_wait_s() without data, a reset) in -1 after what came, as a plain fetch's read. */
int https_open(const char *url);

/* Check the server's certificate against the system's CAs and its name (setting "https_verify", on by default); 0
 * accepts any certificate (self-signed, or not naming the address Home Assistant gives out).  -1 reads */
int https_verify(int set);

/* Seconds a media fetch waits for data, plain (SO_RCVTIMEO) or HTTPS, before it gives up: TTS may still be rendering.
 * 15; HASSMIC_MEDIA_WAIT for tests */
int media_wait_s(void);
#endif
