/* The audio jack: whether a plug is in the 3.5 mm jack (PR #286 by Mongey).  Every model with a jack (all but the Echo
 * Dot 5) has MediaTek's accessory detector, which tells of it through an input device "ACCDET", the switch class's
 * h2w or its own accdet_plugged, whichever the kernel has (jack.c).  Read for Home Assistant only: nothing of hassmic's
 * goes by it.  Off by default; on, a binary sensor "Audio jack" (device class plug). */
#ifndef JACK_H
#define JACK_H

#include <stddef.h>

int  jack_present(void);                /* this model has a jack to read (or HASSMIC_FAKE_JACK); probed once */
void jack_start(void (*changed)(void)); /* the thread; changed(): jack_state() changed, no locks held */
int  jack_enable(int set);              /* -1: query */
int  jack_state(void);                  /* 1 a plug in, 0 none, -1 while off, before the first look or without a source */

/* The switch bits as EVIOCGSW (or EVIOCGBIT(EV_SW)) gives them, nbits of them: whether a plug is in.  caps: the device's
 * switches (EVIOCGBIT); where it has SW_JACK_PHYSICAL_INSERT that bit alone, else (or caps NULL) any insertion switch */
int  jack_state_from_bits(const unsigned long *sw, const unsigned long *caps, unsigned nbits);
/* h2w's state or accdet_plugged as read, n bytes: 1 a plug, 0 none, -1 not a number */
int  jack_state_from_text(const char *s, size_t n);

#endif
