/* The kernel's tables of TCP sockets (/proc/net/tcp, tcp6) asked who owns a socket: the only way hassmic has to tell
 * which app is at the other end of a loopback connection, or which one listens on a port (Android gives every app a uid
 * of its own, and the tables carry it).  HASSMIC_PROC_NET: a folder standing for /proc/net (tests). */
#ifndef HASSMIC_PROCNET_H
#define HASSMIC_PROCNET_H

/* 1 when TCP port PORT has a listening socket that 127.0.0.1 reaches (bound to 127.0.0.1, ::1 or a wildcard, v4-mapped
 * included) and every listening socket on that port, whatever its address, is UID's; else 0 */
int procnet_listener_is(unsigned port, long uid);

/* the uid of the process at the other end of the loopback TCP connection FD: the client's own row of the tables, the
 * whole four-tuple (its local address and port = our peer, its remote = our own address and port), ESTABLISHED, in
 * tcp or tcp6 whichever family the client's socket has (a v4-mapped peer of ours may be either); -1 for none */
long procnet_peer_uid(int fd);

#endif
