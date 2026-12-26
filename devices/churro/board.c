/* Echo Pop 1st gen 2023 (churro), Fire OS NS6575 / 8349.  Worked out from the firmware only (boot.img's FIT and
 * its device trees, the kernel's IKCONFIG and vmlinux, init's files and the HALs); no hardware measurements yet.
 * Values marked "not run" or "until measured" are the firmware's word or cannoli's where the two share the MT8519
 * platform. */
#include "board.h"
#include <stddef.h>

/* The other amplifier: a Maxim MAX98396 (max98396@38, i2c 0), on the same sound node's board list as the TAS5805m.
 * As cannoli's: its speaker gain "Speaker Volume A", 0..17 = +4..+21 dB, 1 dB a step (the kernel's TLV); vendor
 * mixer_paths.xml's "normal-playback speaker-maxim" sets the safe mode and IRQ controls but not this level, and
 * cannoli's stock is 10 (+14 dB).  +6 dB at most until someone has listened at full volume, as on cannoli: 16 */
static const struct board_gain speaker_gains[] = {
    { "Speaker Volume A", 10, 1, 1, 0, 16 },
    { NULL, 0, 0, 0, 0, 0 },
};

const struct board board = {
    .model = "Echo Pop (churro)",
    .project = "hassmic.echo-pop",
    .product = "Echo Pop (hassmic)",
    .default_name = "Echo Pop",
    .codename = "churro",
    /* gpio-keys: only volumeup (KEY_VOLUMEUP) and volumedown (KEY_VOLUMEDOWN); no action/KEY_HELP button */
    .keypad = "name:gpio-keys",
    .action_combo = 1,                                              /* the settings page's login, adb, Improv */
    .grab_keys = 1,                                                 /* else PhoneWindowManager turns its stream volume too */
    /* the gpio-privacy driver as athena's: its input devices are the latch ("gpio-privacy-state", SW_MUTE_DEVICE) and
     * the button ("gpio-privacy-button", KEY_MUTE).  The device tree's enable-gpio-toggle-duration is 1000 ms here,
     * as athena's, so the button's press is reported early and the latch follows */
    .privacy_input = "name:gpio-privacy-state",
    .privacy_state = "/sys/devices/platform/gpio-privacy/state",
    .privacy_latch = 1,
    .privacy_button = "name:gpio-privacy-button",
    .privacy_settle_ms = 2000,
    .bt_dev = "/dev/stpbt",
    .bt_service = "btmanagerd",                                     /* init.ace.rc / init.mt851x_amazon.rc */
    .bt_mac = "/proc/idme/bt_mac_addr",                             /* btmac.sh reads this first */
    .wake_id = "alexa",
    .wake_manifest = "/system/local/models/keyword/en-US/ALEXA/pryon.manifest",
    .earcon_dir = "/system/local/share/earcon/base/",
    /* ams TSL2540 on i2c 4-0039: stock's libacehal_ambientLightSensor.so names /sys/bus/i2c/devices/4-0039/ and
     * tsl2540, and ueventd.mt8519.rc declares i2c-4/4-0039/iio:device*.  No tsl2540 node appears in any of the
     * shipped FDTs (i2c@11008000 is disabled there), so this is kept from the HAL/ueventd evidence until a unit is
     * read */
    .light_sensor = { "tsl2540:/sys/bus/i2c/devices/4-0039" },
    .thermal_type = "soc_max",                                      /* the 5.4 kernel's SoC zone */
    .volume_steps = 30,                                             /* volume_step-01..30 in /system/etc/led-resources */
    /* Placeholder curve, as on other unmeasured upstream models. */
    .volume_curve = board_vol_dot2,
    /* The sound node names the TI TAS5805m (tas5805m@2d on i2c 0, "tas5805m_1_dac"), and the audio HAL checks
     * /sys/bus/i2c/drivers/tas5805m/0-002d.  Its digital volume "Master TAS5805m Playback Volume A" is 0..158 and
     * starts at 110 (the kernel's probe; 0.5 dB a step assumed, the chip's own, as brownie/ganache), so 118 is the
     * limit: +4 dB until heard.  The kernel's other control, "Speaker Volume A" (0..31, analog gain register 0x54),
     * starts at the device tree's ana-gain = 16; stock's mixer_paths "speaker-ti5805" path is empty.  The HAL also
     * checks a TAS2764 at 3-003e, not in the shipped trees; speaker_gains above covers the MAX98396 (0-0038) */
    .speaker_gain = "Master TAS5805m Playback Volume A",
    .speaker_gain_stock = 110,
    .speaker_gain_steps = 2,
    .speaker_gain_limit = 118,
    .speaker_gain_alt = speaker_gains,
    /* micHfp, from the firmware only: stock's own calls record it (libpjmedia-audiodev.so), and AFE.cfg has the
     * "Voice" path (AEC, Frequency Masking RES, FB AGC -23).  Not measured here, so call.c's echo cap stays off */
    .call_mic = 1,
    /* phone calls (docs/re-hfp.md): cannoli's path, from the firmware, not run here.  The same MT7663
     * (mt7663_patch_e2_hdr.bin) behind btmtksdio, which sets the chip's PCM side itself.  The kernel's DAPM table
     * (mt8519-afe-pcm, mendocino "HFP Out"/"HFP In"): DL6 -> O00/O01 -> PCM1, PCM1 -> O02/O03 -> UL5, as cannoli's.
     * Channels as cannoli's (UL5 two whatever is asked) until measured */
    .sco = SCO_PCM, .sco_play = "DL6 Playback", .sco_cap = "UL5 Capture", .sco_play_ch = 1, .sco_cap_ch = 2,
    .sco_msbc_chip = 1,             /* not run here: cannoli's MT7663 and links, measured there (2026-11-25) */
    .sco_route = (const char *const[]){ "O00 I00 Switch", "O01 I01 Switch", "O02 I02 Switch", "O03 I03 Switch", NULL },
    /* cannoli's, on the same MT8519 platform and mixer path; not measured on a churro */
    .music_latency_ms = 46,
};
