#include "board.h"
#include <stddef.h>

const struct board board = {
    .model = "Echo Dot 3 Refresh (crumpet)",
    .project = "hassmic.echo-dot-3-refresh",
    .product = "Echo Dot 3 Refresh (hassmic)",
    .default_name = "Echo Dot 3 Refresh",
    .codename = "crumpet",

    .keypad = "name:gpio-keys",
    .privacy_state = "/sys/devices/platform/gpio-privacy/state",
    .privacy_input = "name:gpio-privacy",
    .privacy_latch = 1,
    .privacy_raw = 1,

    .wake_id = "alexa",
    .wake_manifest = "/system/local/models/keyword/en-US/ALEXA/pryon.manifest",
    .earcon_dir = "/system/local/share/earcon/base/",

    .light_sensor = {
        "/sys/bus/i2c/devices/0-0039/iio:device0/calibrated_lux"
    },

    .ring_frame = "/sys/bus/i2c/devices/0-003f/frame",

    .volume_steps = 30,
    /* volume curve not measured on this model yet: the Echo Dot 2's stands in */
    .volume_curve = board_vol_dot2,
    /* Sendspin output latency not measured yet; upstream's 70 ms default applies. */

    .bt_dev = "/dev/stpbt",
    .bt_service = "btmanagerd",
    .bt_mac = "/proc/idme/bt_mac_addr",
    .thermal_type = "mtktscpu",

};
