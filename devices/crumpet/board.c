/* Echo Dot 3rd gen refresh (crumpet), Fire OS 6575.1 (NS6575).  Device facts: this file's own comments (crumpet has no
 * docs/re-platform.md section yet; see devices/crumpet/README.md).  Paths and values marked "confirmed" were read
 * directly from a mp-prq board-revision unit, 2026-12-16; values marked "from donut" are an acoustic-calibration
 * stand-in, never measured on this model (same convention donut's own board.c uses for volume_curve). */
#include "board.h"
#include <stddef.h>

const struct board board = {
    .model = "Echo Dot 3 refresh (crumpet)",
    .project = "hassmic.echo-dot-3-refresh",
    .product = "Echo Dot 3 refresh (hassmic)",
    .default_name = "Echo Dot 3",
    .codename = "crumpet",

    .keypad = "/dev/input/event3",                                  /* confirmed: gpio-keys, same handler as donut */
    .privacy_state = "/sys/devices/platform/gpio-privacy/state",    /* confirmed: present, same driver as donut */
    .privacy_input = "/dev/input/event1",                           /* confirmed: gpio-privacy, same handler as donut */
    .privacy_latch = 1,                                             /* from donut: same driver name, not independently re-measured here */

    .bt_dev = "/dev/stpbt",                                         /* confirmed: MediaTek WMT combo chip, same as donut */
    .bt_service = "btmanagerd",                                     /* confirmed: device.conf BT_SERVICE, running on this unit */
    .bt_mac = "/proc/idme/bt_mac_addr",                             /* confirmed: populated (12 hex digits) on this unit */

    .wake_id = "alexa",
    .wake_manifest = "/system/local/models/keyword/en-US/ALEXA/pryon.manifest",   /* confirmed: present, same file set as donut */
    .earcon_dir = "/system/local/share/earcon/base/",               /* confirmed: present, same file set as donut */
    .thermal_type = "mtktscpu",                                     /* confirmed: listed under /sys/class/thermal/thermal_zone<N>/type */
    .light_sensor = { "/sys/bus/i2c/devices/0-0039/iio:device0/calibrated_lux" },  /* confirmed: TSL2572 (IIO) at the same address as donut */
    .volume_steps = 30,                                             /* from donut: a UI range, not independently chosen here */
    /* ISSI IS31FL3236 at I2C 0-003f: confirmed present (same frame node as donut) */
    .ring_frame = "/sys/bus/i2c/devices/0-003f/frame",
    /* volume curve not measured on this model yet: donut's (itself a stand-in from the Echo Dot 2) covers it for now */
    .volume_curve = board_vol_dot2,
    /* TI TAS5770 amplifier at i2c 2-0034 (donut's TAS2770 at 2-0044 is not on this board -- the mp-prq DTB fix this
     * port needed; devices/crumpet/README.md).  Despite the different chip, tinymix on this unit confirms the same
     * control name and the same stock value as donut's TAS2770: "DAC Playback Volume" = 16.  dB-per-step (speaker_gain_steps)
     * was not independently re-measured for the TAS5770 and is donut's own value, carried over on the strength of
     * the matching control name and stock value. */
    .speaker_gain = "DAC Playback Volume",                          /* confirmed: control exists, value 16 on this unit */
    .call_mic = 1,                                                   /* from donut: phone calls not exercised on this unit yet */
    .call_echo_cap_db = -30,                                        /* from donut: not independently re-measured here */
    .speaker_gain_stock = 16,                                       /* confirmed: tinymix reads 16 on this unit, matching donut */
    .speaker_gain_steps = 2,                                        /* from donut: see comment above */
    .sco = SCO_PCM, .sco_play = "MultiMedia2_PLayback", .sco_cap = "VOIP_Call_BT_Capture", .sco_play_ch = 1, .sco_cap_ch = 1,  /* from donut: BT calling not exercised on this unit yet */
    .sco_route = (const char *const[]){ "O00 I07 Switch", "O01 I08 Switch", "O13 I00 Switch", "O14 I01 Switch", "O11 I10 Switch", NULL },
    .bt_sco_cmd = (const unsigned char[]){ 0x72, 0xfc, 4, 0x03, 0x10, 0x00, 0x4a },
    .sco_msbc_chip = 1,
    .music_latency_ms = 60,                                         /* from donut: not independently re-measured on this unit (docs/sendspin-latency.md's method, not yet run here) */
};
