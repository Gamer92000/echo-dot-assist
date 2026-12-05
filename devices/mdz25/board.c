#include "board.h"

/* MDZ-25-DA / S1201. Key codes are handled in buttons.c; an independent
 * hardware privacy latch has not been established. */
const struct board board = {
    .model = "Xiaomi AI Speaker MDZ-25-DA",
    .project = "hassmic.mdz25",
    .product = "Xiaomi AI Speaker MDZ-25-DA",
    .default_name = "Xiaomi AI Speaker",
    .codename = "mdz25",
    .keypad = "name:keys-cyttsp",
    .grab_keys = 1,
    .privacy_latch = 0,
    .volume_steps = 24,
    .wake_id = "none",
    /* Stand-in until the speaker's own gain curve has been measured. */
    .volume_curve = board_vol_dot2,
};
