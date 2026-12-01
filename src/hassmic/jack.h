/* Line-out jack detection: the 3.5 mm output's insertion switch.  On laser the
 * PMIC's accessory detector reports it as an input switch (board.jack_input,
 * "ACCDET": SW_LINEIN_INSERT / SW_JACK_PHYSICAL_INSERT); read for Home Assistant
 * only, the audio path does not depend on it. */
#ifndef JACK_H
#define JACK_H

int  jack_present(void);                /* board.jack_input names a device with the switch; probed once */
void jack_start(void (*changed)(void)); /* poll thread; changed(): jack_state() changed, no locks */
int  jack_enable(int set);              /* -1: query */
int  jack_state(void);                  /* 1 plugged in, 0 not, -1 while off or unknown */

/* Pure helper, tested on its own (tests/unit/jack_test.c): the switch bits
 * (EVIOCGSW layout) -> 1 plugged, 0 not. */
int  jack_state_from_bits(const unsigned long *sw, unsigned nbits);

#endif
