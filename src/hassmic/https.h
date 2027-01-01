/* Media over HTTP and HTTPS (issue #30): TTS, announcements and play_media fetched through http.c and handed to the
 * decoder as a body socket. HTTPS uses hassmic's own TLS (tls.c). */
#ifndef HTTPS_H
#define HTTPS_H

struct https_stream;

/* Start an HTTP or HTTPS GET and return its body socket, or -1 on failure. HTTPS follows redirects. */
int https_open(const char *url, struct https_stream **out);
/* Wait for the final response headers. On success, length is -1 if unknown. */
int https_wait(struct https_stream *stream, long long *length);
/* Wake the header waiter and shut down the transfer's end of the body socket. */
void https_cancel(struct https_stream *stream);
/* Release the stream after closing its body socket. Returns -1 on a transfer failure observed by the reader. */
int https_close(struct https_stream *stream);

/* Check the server's certificate against the system's CAs and its name (setting "https_verify", on by default); 0
 * accepts any certificate except on a transfer using a local media CA.  -1 reads */
int https_verify(int set);

/* Seconds a media fetch waits for data, plain (SO_RCVTIMEO) or HTTPS, before it gives up: TTS may still be rendering.
 * 15; HASSMIC_MEDIA_WAIT for tests */
int media_wait_s(void);
#endif
