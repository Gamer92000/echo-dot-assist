/* Bluetooth speaker: A2DP sink (SBC) on the controller ble.c drives, beside the Bluetooth LE proxy; and the other way,
 * playing to a Bluetooth speaker (A2DP source). */
#ifndef A2DP_H
#define A2DP_H

#define A2DP_PAIR_SECONDS 120

void a2dp_start(void (*changed)(void));    /* takes the radio (ble.c's thread) if nothing has yet; changed(): a2dp_pairing()
                                              changed, called on the controller thread without locks.  Call again to set it */
void a2dp_name_changed(void);             /* any thread: the Bluetooth name (web_bluetooth_name) may differ: the controller's
                                         * thread looks again (it waits for good while it has nothing to do) */
int  a2dp_reconnect(int set);              /* any thread: page the phones and other sources that were connected and
                                              lost (issue #324): 1 on (default), 0 off, -1 reads */
void a2dp_pair(int on);                    /* any thread: discoverable and pairable for A2DP_PAIR_SECONDS, or stop */
int  a2dp_pairing(void);                   /* 1 while pairable */
void a2dp_leave(void);                     /* any thread: disconnect every phone and other source, as if its user had: still
                                              paired, not called back until it connects again */
/* any thread */
void a2dp_volume_changed(int percent);     /* the Echo's volume moved: tell the device (AVRCP absolute volume) */
void a2dp_speaker_volume(int percent);     /* lock held: what the speaker we play to is set to while it has absolute
                                              volume (main.c: the loudest kind with separate volumes); -1: the volume */
int  a2dp_button(int resume);              /* action button: 0 = pause the streaming device, 1 = resume it if the button
                                              paused it (within 30 min).  1 = consumed; needs AVRCP */
int  a2dp_skip(int dir);                   /* action button pressed twice (+1: next) or three times (-1: previous): the streaming device
                                              skips (AVRCP).  1 = sent */
void a2dp_pause(void);                     /* another source started: pause the device, or play nothing until it
                                              starts again or a2dp_unyield() when it has no AVRCP */
int  a2dp_stop(void);                      /* "<wake word>, stop": pause the streaming device (the button resumes it), or
                                              play nothing until it starts again without AVRCP.  1 = it streamed */
void a2dp_unyield(void);                   /* the other source stopped */
void a2dp_music_join(void);                /* its place in the core's table of music sources (core.h), whether or not
                                              a2dp_start runs: main() has it join first, the action button's order */

/* Playing to a Bluetooth speaker (the Echo as A2DP source; btout.c routes the mixer).  Any thread. */
void a2dp_out_search(int on);              /* look for a speaker in pairing mode for up to a minute, pair the nearest,
                                              play on it */
int  a2dp_out_searching(void);
void a2dp_out_enable(int on);              /* play on the paired speaker (connect, reconnect) or on the Echo again; on
                                              without one searches */
int  a2dp_out_enabled(void);
int  a2dp_out_stay(int set);               /* off keeps the link and only plays on the Echo again (-1 reads); a lost link
                                              is paged for once the switch is on again */
int  a2dp_out_delay(int set);              /* the speaker's latency for Sendspin in ms, -1 reads */
void a2dp_out_status(char *buf, unsigned n);   /* "None", "Searching...", "<name>: playing" and so on */

/* The Echo Wall Clock (wallclock.c draws on it): one paired with this Echo, held connected while the feature is on.
 * Any thread. */
void a2dp_clock_search(int on);            /* look for a clock in pairing mode (amber) for up to a minute and pair it */
int  a2dp_clock_searching(void);
void a2dp_clock_enable(int on);            /* the feature: connect and keep connected, or drop the link (the pairing stays) */
void a2dp_clock_status(char *buf, unsigned n); /* "None", "Searching...", "<name>: Connected" and so on */
int  a2dp_clock_paired(void);              /* a clock is paired here (connected or not) */
void a2dp_clock_forget(void);              /* unpair the clock here (it keeps calling until paired elsewhere) */
#endif
