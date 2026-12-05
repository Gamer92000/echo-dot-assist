/* Echo Dot 4th gen 2020 (brownie), Fire OS NS6575 / 8349.  Every value below was read on a rooted unit over adb
 * (2026-12-04); the evidence files are in devices/brownie/evidence/ and PORTING_NOTES.md maps each field to one.
 * Based on laser's board.c (same SoC MT8512, same build, same kernel 4.9.77+).  Nothing here was run with hassmic on
 * the unit yet: no field is marked "tested". */
#include "board.h"
#include <stddef.h>

const struct board board = {
    .model = "Echo Dot 4 (brownie)",
    .project = "hassmic.echo-dot-4",
    .product = "Echo Dot 4 (hassmic)",
    .default_name = "Echo Dot 4",
    .codename = "brownie",

    /* gpio-keys: KEY_VOLUMEDOWN (0x72), KEY_VOLUMEUP (0x73), KEY_HELP (0x8a), event3 on the unit (evidence/input_caps.txt).
     * Resolved by name, not event number */
    .keypad = "name:gpio-keys",
    /* gpio-privacy as laser's: input devices "gpio-privacy-state" (SW 0x0e, SW_MUTE_DEVICE; event1) and
     * "gpio-privacy-button" (KEY 0x71, KEY_MUTE; event2).  The device tree's enable-gpio-toggle-duration is 0x32 = 50 here
     * (laser: 2 ms), so the latch confirms within 50 ms of a press (evidence/users_dt.txt); a privacy_button early
     * notice is left off until someone sees the latch lag */
    .privacy_input = "name:gpio-privacy-state",
    .privacy_state = "/sys/devices/platform/gpio-privacy/state",
    .privacy_latch = 1,
    .bt_dev = "/dev/stpbt",                             /* 241,0 on brownie (laser 240,0), bluetooth:net_bt_stack 0660 */
    .bt_service = "btmanagerd",
    .bt_mac = "/proc/idme/bt_mac_addr",                 /* twelve hex digits, no colons */
    .wake_id = "alexa",
    .wake_manifest = "/system/local/models/keyword/en-US/ALEXA/pryon.manifest",
    .earcon_dir = "/system/local/share/earcon/base/",   /* 70 files, counted on the unit */
    /* thermal_zone9 is mtktscpu on the unit (evidence/thermal.txt) */
    .thermal_type = "mtktscpu",
    /* TSL2572 on i2c 2-0039, IIO iio:device1, calibrated_lux readable (evidence/thermal.txt): laser's node unchanged */
    .light_sensor = { "/sys/bus/i2c/devices/2-0039/iio:device1/calibrated_lux" },
    .volume_steps = 30,                                 /* 30 volume_step-NN.animation in /system/etc/led-resources */
    /* 12 LEDs, one LP5036 at i2c 0-0031 (lp5036:ledmod_0..11; there is no ledmod_12 and no 0-0030), the animations are
     * 12 colours a frame (evidence/leds.txt, evidence/led_hal.txt).  So ring_leds stays 0 (a ring of all of them) and the
     * ring is the Dots' 12 as in donut.  The live ring is laser's mechanism, a colour file per LED
     * (libacehal_led.so: "%s/%s:%s%d/color" under /sys/class/leds), but there is NO ledhven on this board (find /sys -name
     * 'ledhven*' is empty, and libacehal_led.so does not mention it): ring_led_power is NULL.  Brightness is a PWM
     * instead, /sys/class/pwm/pwmchip0/pwm6 (init.ledcontroller.rc), which hassmic does not drive: not tested whether a
     * ring written live is visible while ledcontroller has the duty cycle at 0 (PORTING_NOTES.md, pending) */
    .ring_led_color = "/sys/class/leds/lp5036:ledmod_%d/color",
    .ring_led_power = NULL,
    /* volume curve not measured on this model yet: the Echo Dot 2's stands in.  Laser's board_vol_laser is measured on
     * laser's speaker and enclosure, not this one's (a Dot 4 has a different driver and box) */
    .volume_curve = board_vol_dot2,
    /* amplifier: TI TAS5805M on i2c 0-002c as on laser (evidence/audio.txt); its ALSA controls were not listed (no
     * tinymix on the unit, /system/bin/mixer aborts without arguments), speaker_gain stays unset as on laser */
    /* micHfp: AFE.cfg has the "Voice" path (VOIP AEC, Frequency Masking RES, NR, CNG), read in
     * /system/vendor/etc/audio-algorithms/AFE.cfg on the unit; not measured, call_echo_cap_db stays off */
    .call_mic = 1,
    /* phone calls: the same MT7663 (mt7663_patch_e2_hdr.bin, btmtksdio.ko) and the same PCM names on card 0 (DL6
     * Playback = 00-03, UL5 Capture = 00-07, evidence/audio.txt), BUT vendor mixer_paths.xml's routes differ from
     * laser's: "normal-playback bt-sco" is O00 I07 / O01 I08, "normal-capture bt-sco" is O13 I00 / O14 I01 / O11 I10
     * (evidence/mixer_paths_head.txt, mixer3.txt).  Channels as laser's.  Not run here */
    .sco = SCO_PCM, .sco_play = "DL6 Playback", .sco_cap = "UL5 Capture", .sco_play_ch = 1, .sco_cap_ch = 2,
    .sco_msbc_chip = 1,             /* not run on brownie: the same chip family as laser's/cannoli's, measured there */
    .sco_route = (const char *const[]){ "O00 I07 Switch", "O01 I08 Switch", "O13 I00 Switch", "O14 I01 Switch",
                                        "O11 I10 Switch", NULL },
    /* no 802.15.4 radio: no /dev/gp, no ot-rcp, no otservice/connthreadsvc/zigbeeservice (evidence/bt.txt,
     * services_defined.txt).  radio_rcp stays NULL */
    .radio_rcp = NULL,
    /* Sendspin output latency: not measured on brownie.  0: 70 ms stands in (docs/sendspin-latency.md; PLAN.md lists
     * the models still without one).  Laser's 90 is laser's own */
    .music_latency_ms = 0,
};
