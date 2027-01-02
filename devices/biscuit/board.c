/* Echo Dot 2nd gen 2016 (biscuit), Fire OS 6574.1.  Values checked on the running Echo (2026-09-28, the rest
 * 2026-09-30); device facts: docs/re-platform.md shows what each field is for (as found on donut). */
#include "board.h"
#include <stddef.h>

const struct board board = {
    .model = "Echo Dot 2 (biscuit)",
    .project = "hassmic.echo-dot-2",
    .product = "Echo Dot 2 (hassmic)",
    .default_name = "Echo Dot 2",
    .codename = "biscuit",
    .audio_mixer = 1,

    /* event1 "mtk-kpd": action (•) = KEY_HELP, mic mute = KEY_MUTE, volume down; event2 "keys": volume ± (getevent -il) */
    .keypad = "/dev/input/event1",
    .keypad2 = "/dev/input/event2",
    /* Mute latch kept by the keypad driver, as on radar (same SoC, same line in init.mt8163_amazon.rc).  On the Echo:
     * world-readable, 0 with the mics on; not yet read with the button lit.  Read only this file of the directory:
     * power_button_state beside it takes the kernel down (NULL gpio in get_power_button_state, watchdog reboot). */
    .privacy_state = "/sys/devices/soc/10010000.keypad/amz_privacy/state",
    .privacy_input = NULL,
    .privacy_latch = 1,

    .bt_dev = "/dev/stpbt",                                         /* bluetooth:net_bt_stack on the Echo */
    .bt_service = "btmanagerd",
    .bt_mac = "/proc/idme/bt_mac_addr",                             /* 12 hex digits, read on the Echo */

    .wake_id = "alexa",
    .wake_manifest = "/system/local/models/keyword/en-US/ALEXA/pryon.manifest",   /* confirmed on the Echo */
    .earcon_dir = "/system/local/share/earcon/base/",
    .thermal_type = "mtktscpu",                                     /* thermal_zone1 on the Echo */
    /* TSL2540 at 0-0039 on this Echo; the HAL (als_lidar_puffin_facade) first tries a TSL2584 at 0-0029, which is on the
     * bus but has no driver bound here: another hardware revision */
    .light_sensor = { "/sys/bus/i2c/devices/0-0029/iio:device0/calibrated_lux", "/sys/bus/i2c/devices/0-0039/als_calibrated_lux" },
    .volume_steps = 30,                                             /* /system/etc/led-resources/volume_step-01..30 */
    /* ISSI IS31FL3236 at I2C 0-003f, as the Dot 3's: 12 x RRGGBB text; reads back as written, no calibration seen
     * (PLAN.md "Light ring live", 2026-11-13) */
    .ring_frame = "/sys/bus/i2c/devices/0-003f/frame",
    .volume_curve = board_vol_dot2,                                 /* measured here (volcurve.c); others' stand-in */
    /* TI TLV320AIC32x4 at 2-0018: its headphone driver feeds the speaker amplifier.  0..35 = -6..+29 dB; the HAL's
     * ext_speaker_output path (/system/etc/audio_device.xml) sets 6, the 3.5 mm jack's 11 (issue #19, 2026-10-11) */
    .speaker_gain = "HP Driver Gain Volume",
    .speaker_gain_stock = 6,
    /* micHfp in call mode, 300-3400 Hz (2026-11-17): a talker 22 dB over the room (micAsr 11), at -30 dBFS (micAsr -55);
     * the Echo's own speech 15 dB under micRaw's */
    .call_mic = 1,
    .call_echo_cap_db = -30,                        /* (board.h: the echo measured well under it) */
    /* phone calls (docs/re-hfp.md): MediaTek's integrated Bluetooth (CONSYS behind WMT): no PCM pins, the air's CVSD
     * through BTCVSD's /dev/ebc (group media, device.conf), coded here as the HAL's libcvsd_mtk.so does */
    .sco = SCO_EBC,
    /* Sendspin's output latency from the mixer's count (2026-12-03, the latency station, docs/sendspin-latency.md: an
     * INMP441 10 and 20 cm from the grille, 23 C, 70 s of stream before the chirps): with 70 counted, six runs of 30
     * chirps +24.58 ms late (run medians +24.09..+25.13; std 0.18-0.42 ms a run).  Before the count was followed the
     * same station found runs 11 ms apart (2026-12-02).  70 + 24.6, so 95 */
    .music_latency_ms = 95,
};
