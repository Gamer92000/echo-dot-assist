/* jack.c's switch-bits decode: SW_LINEIN_INSERT / SW_JACK_PHYSICAL_INSERT mean plugged. */
#include "jack.h"
#include "board.h"
#include <linux/input.h>
#include <stdio.h>
#include <string.h>

const struct board board = { 0 };           /* jack_present is not exercised here */

static int fails;
#define CHECK(cond) do { if (!(cond)) { printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); fails++; } } while (0)

static void setbit(unsigned long *sw, int b) { sw[b / (8 * sizeof *sw)] |= 1UL << (b % (8 * sizeof *sw)); }

int main(void)
{
    unsigned long sw[8] = { 0 };
    CHECK(jack_state_from_bits(sw, SW_MAX + 1) == 0);

    setbit(sw, SW_LINEIN_INSERT);
    CHECK(jack_state_from_bits(sw, SW_MAX + 1) == 1);

    memset(sw, 0, sizeof sw);
    setbit(sw, SW_JACK_PHYSICAL_INSERT);
    CHECK(jack_state_from_bits(sw, SW_MAX + 1) == 1);

    /* other switches (a headset mic, say) are not the line out */
    memset(sw, 0, sizeof sw);
    setbit(sw, SW_MICROPHONE_INSERT);
    setbit(sw, SW_HEADPHONE_INSERT);
    CHECK(jack_state_from_bits(sw, SW_MAX + 1) == 0);

    if (!fails) printf("jack: all passed\n");
    return fails != 0;
}
