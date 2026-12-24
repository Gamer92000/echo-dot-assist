/* Cheesecake identity and stock metadata from NS6575 / 8349; Hassmic operation remains unverified. */
#include "board.h"

const struct board board = {
    .displayd = 1,
    .model = "Amazon Echo (AEOCZ, cheesecake)",
    .project = "hassmic.amazon-echo-cheesecake",
    .product = "Amazon Echo AEOCZ (hassmic)",
    .default_name = "Echo AEOCZ",
    .codename = "cheesecake",

    /* Match Cannoli's latch event: every Cheesecake 8349 HVT/EVT/DVT tree sets enable-gpio-toggle-duration to 50 ms. */
    .keypad = "name:gpio-keys",
    .privacy_input = "name:gpio-privacy-state",
    .privacy_state = "/sys/devices/platform/gpio-privacy/state",
    .privacy_enable = "/sys/bus/platform/drivers/gpio-privacy/gpio-privacy/enable",
    .privacy_latch = 1,

    /* Raw HCI smoke scan works under permissive Hassmic; enforcing access and higher-level Bluetooth paths remain unverified. */
    .bt_dev = "/dev/stpbt",
    .bt_service = "btmanagerd",
    .bt_mac = "/proc/idme/bt_mac_addr",

    /* These assets are present at these paths in the pinned firmware's system image. */
    .wake_id = "alexa",
    .wake_manifest = "/system/local/models/keyword/en-US/ALEXA/pryon.manifest",
    .earcon_dir = "/system/local/share/earcon/base/",

    /* Stock Android reads soc_max at thermal_zone0; Hassmic sensor reporting is untested. */
    .thermal_type = "soc_max",
    /* Android OOBE reads the raw TSL2540 attributes; lux calibration is untested. */
    .light_sensor = { "tsl2540:/sys/bus/i2c/devices/4-0039" },
    /* Image LED resources define volume_step-01 through volume_step-30. */
    .volume_steps = 30,

    /* volume curve not measured on this model yet: the Echo Dot 2's stands in. */
    /* shortcut: this is a build placeholder, replace after measuring Cheesecake on hardware */
    .volume_curve = board_vol_dot2,
};
