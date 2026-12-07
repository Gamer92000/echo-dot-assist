/* The audio jack: whether a plug is in the 3.5 mm jack (PR #286 by Mongey).  The Echo 4's (laser: line in and out in
 * one jack) is reported by the PMIC's accessory detector, input device "ACCDET" (board.jack_input), as two switches,
 * SW_JACK_PHYSICAL_INSERT and SW_LINEIN_INSERT.  Read for Home Assistant only: nothing of hassmic's goes by it.
 * Off by default; on, a binary sensor "Audio jack" (device class plug). */
#ifndef JACK_H
#define JACK_H

int  jack_present(void);                /* board.jack_input names a device with an insertion switch, or HASSMIC_FAKE_JACK;
                                         * probed once */
void jack_start(void (*changed)(void)); /* the thread; changed(): jack_state() changed, no locks held */
int  jack_enable(int set);              /* -1: query */
int  jack_state(void);                  /* 1 a plug in, 0 none, -1 while off, before the first look or without the device */

/* The switch bits as EVIOCGSW (or EVIOCGBIT(EV_SW)) gives them, nbits of them: whether an insertion switch is set */
int  jack_state_from_bits(const unsigned long *sw, unsigned nbits);

#endif
