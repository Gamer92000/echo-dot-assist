/* Echo 2nd gen 2017 (radar), Fire OS 6572.  Values checked on the running Echo (2026-09-28): getevent -il, thermal
 * zones, /proc/idme, led-resources.  Input is laid out like biscuit's, not donut's. */
#include "board.h"
#include <stddef.h>

const struct board board = {
    .model = "Echo 2 (radar)",
    .project = "hassmic.echo-2",
    .product = "Echo 2 (hassmic)",
    .default_name = "Echo 2",
    .codename = "radar",
    .audio_mixer = 1,

    /* mtk-kpd: action (•) = KEY_HELP, mic mute = KEY_MUTE (and a volume key); "keys": volume ± (donut's event3 does
     * not exist here, so no button worked) */
    .keypad = "/dev/input/event1",
    .keypad2 = "/dev/input/event2",
    /* No gpio-privacy device as on donut, but the keypad driver keeps the mute latch: amz_privacy/state, the file init
     * hands to ace_button_mgr (init.mt8163_amazon.rc).  Read 1 with the button lit and the mics cut (2026-09-30).
     * Changes arrive as KEY_MUTE on the keypad. */
    .privacy_state = "/sys/devices/soc/10010000.keypad/amz_privacy/state",
    .privacy_input = NULL,
    .privacy_latch = 1,

    .bt_dev = "/dev/stpbt",                                         /* MediaTek combo, bluetooth:net_bt_stack */
    .bt_service = "btmanagerd",
    .bt_mac = "/proc/idme/bt_mac_addr",                             /* 12 hex digits */

    .wake_id = "alexa",
    .wake_manifest = "/system/local/models/keyword/en-US/ALEXA/pryon.manifest",   /* shipped in this build */
    .earcon_dir = "/system/local/share/earcon/base/",               /* same layout as donut */
    .thermal_type = "mtktscpu",                                     /* thermal_zone1 */
    /* TSL2540 at 0-0039 on this Echo; the HAL (als_radar_puffin_facade) first tries a TSL2584 at 0-0029, which is on the
     * bus but has no driver bound here: another hardware revision */
    .light_sensor = { "/sys/bus/i2c/devices/0-0029/iio:device0/calibrated_lux", "/sys/bus/i2c/devices/0-0039/als_calibrated_lux" },
    .volume_steps = 30,                                             /* volume_step-01..30 in led-resources */
    /* ISSI IS31FL3236 at I2C 0-003f, the Dot 2's: its firmware matches the Dot 2 measured in every part of the ring
     * (kernel driver, device tree, the HAL's frame and scaling code, libled_controller.so, the table; PLAN.md "Light
     * ring live", 2026-11-13); not probed on an Echo 2 itself */
    .ring_frame = "/sys/bus/i2c/devices/0-003f/frame",
    /* volume curve not measured on this model yet: the Echo Dot 2's stands in (devices/README.md: how to measure) */
    .volume_curve = board_vol_dot2,
    /* as biscuit's: the firmware's audio_device.xml sets the same control to 6 for the speaker, 11 for the 3.5 mm jack
     * (from the firmware only, not tried on an Echo 2) */
    .speaker_gain = "HP Driver Gain Volume",
    .speaker_gain_stock = 6,
    /* micHfp, from the firmware only (2026-11-26): stock's own calls (libpjmedia-audiodev.so) play on Voip and record
     * micHfp, and AFE.cfg has the "Voice" path (VAEC, Frequency Masking Lite RES, NR, CNG, FB AGC -26 dBFS, +17
     * constant, +12 at most).  The Dot 5's, taken from its firmware the same way, worked once measured; not measured
     * here.  The call path wherever a model has one (no setting since 2026-11-26) */
    .call_mic = 1,
    /* phone calls (docs/re-hfp.md): biscuit's hardware here (MT8163, Bluetooth integrated behind WMT, WMT_SOC.cfg; the
     * same audio.primary.mt8163_headless.so, AudDrv_BTCVSD in the kernel and mediatek,audio_bt_cvsd in its device
     * tree, /dev/ebc media:media): the air's CVSD through /dev/ebc as on biscuit.  From the firmware, not run here */
    .sco = SCO_EBC,
    /* Sendspin's output latency from the mixer's count (2026-12-03, the latency station, docs/sendspin-latency.md: an
     * INMP441 10 and 20 cm from the grille, 22 C, 70 s of stream before the chirps): with 70 counted, six runs of 30
     * chirps +51.68 ms late (run medians +50.65..+52.58; std 0.18-0.42 ms a run, the first gliding 1.25 ms over its
     * 30 s).  Some 76 ms more than the Dot 5's 46 on the same mixer count: the Echo 2's own processing behind it.
     * 70 + 51.7, so 122 */
    .music_latency_ms = 122,
};
