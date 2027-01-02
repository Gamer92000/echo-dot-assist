/* Echo Dot 4th gen 2020 (brownie), Fire OS NS6575 / 8349.  Worked out from the firmware: the device tree of the MP board
 * (boot.img's FIT, fdt-14 "Amazon Brownie MP", configuration brownie-mt8512-nand-mp), the kernel (its zImage a gzip
 * stream, IKCONFIG in it), init's files and the HALs.  Laser's platform (MT8512, kernel 4.9.77+, an MT7663;
 * libmixerAPI.so and libpryon.so byte for byte, the mixer daemon and libasp.so builds of their own) with cannoli's
 * storage (NAND, UBI, SquashFS).  Read on one Dot 4 since, rooted by firebreak's route: a DVT/PVT board (fdt-12), and
 * every path named below is there (devices/brownie/README.md, "What a Dot 4 showed").  The port runs on that Dot, set up
 * from a phone and taken on by Home Assistant; what below says "not run" or "until measured" is the firmware's word or
 * laser's where the two agree. */
#include "board.h"
#include <stddef.h>

/* The other amplifier: boards with a TI TAS5805M (tas5805m@2c; vendor mixer_paths.xml "normal-playback speaker-ti"
 * resets it and sets "Master TAS5805m Playback Volume A" 110, one channel).  A board photographed with the base off
 * has it: "5805" and TI's logo on AR1, the 28-pin chip below the USB pads.  The Dot 4 read has it too: tas5805m@2c
 * okay in its tree, no max98396 node, the control at 110.  Its digital volume as on cronos and athena (0..158, 0.5 dB
 * a step assumed: the chip's own; 118 was athena's speaker's limit), +4 dB at most until heard */
static const struct board_gain speaker_gains[] = {
    { "Master TAS5805m Playback Volume A", 110, 2, 0, 0, 118 },
    { NULL, 0, 0, 0, 0, 0 },
};

const struct board board = {
    .model = "Echo Dot 4 (brownie)",
    .project = "hassmic.echo-dot-4",
    .product = "Echo Dot 4 (hassmic)",
    .default_name = "Echo Dot 4",
    .codename = "brownie",
    .audio_mixer = 1,

    /* gpio-keys: volumeup KEY_VOLUMEUP, volumedown KEY_VOLUMEDOWN, action KEY_HELP, as cannoli's and laser's.
     * Resolve names, not event numbers: runtime probe order is unknown. */
    .keypad = "name:gpio-keys",
    /* the gpio-privacy driver as cannoli's and laser's: its input devices are the latch ("gpio-privacy-state",
     * SW_MUTE_DEVICE) and the button ("gpio-privacy-button", KEY_MUTE).  enable-gpio-toggle-duration 50 ms, cannoli's:
     * no early notice from the button needed */
    .privacy_input = "name:gpio-privacy-state",
    .privacy_state = "/sys/devices/platform/gpio-privacy/state",
    .privacy_latch = 1,
    .bt_dev = "/dev/stpbt",                             /* btmtksdio v0.0.1.13_2023062701, cannoli's and laser's */
    .bt_service = "btmanagerd",
    .bt_mac = "/proc/idme/bt_mac_addr",
    .wake_id = "alexa",
    .wake_manifest = "/system/local/models/keyword/en-US/ALEXA/pryon.manifest",
    .earcon_dir = "/system/local/share/earcon/base/",   /* 70 files */
    .thermal_type = "mtktscpu",                         /* the 4.9 kernel's SoC zone, as laser's */
    /* TSL2572 on the DSP's I2C (i2c-ipi, tsl25723@39), i2c 2-0039 by ueventd.mt8512.rc, its lines laser's word for word:
     * laser's calibrated lux, read on that Echo as iio:device1 beside the SoC's auxadc (here too, adc@11001000), and on
     * the Dot 4 read as iio:device1 too; iio:device0 in case the auxadc comes second */
    .light_sensor = { "/sys/bus/i2c/devices/2-0039/iio:device1/calibrated_lux",
                      "/sys/bus/i2c/devices/2-0039/iio:device0/calibrated_lux" },
    .volume_steps = 30,                                 /* volume_step-NN.animation of /system/etc/led-resources */
    /* 12 LEDs on one of three drivers, which U-Boot enables by what it finds (the MP device tree has all three
     * disabled; U-Boot carries lp5036-led-rgb, is31fl3246-led-rgb, aw21036-led-rgb): lp5036@31, is31fl3246@31 or
     * aw21036@36 on i2c 0, each LED a class device <chip>:ledmod_0..11.  libacehal_led.so (findLedDrvName) takes the
     * first of led_mute_ring_config.json's led_driver list whose ledmod_0/color is there, and writes "%d %d %d" into
     * each LED's color file, laser's way; no ledhven here (brownie's HAL has no such path), the level is PWM 6's and
     * global_current's (and the AW21036's whitebalance), which stay ledcontroller's.  rgbTable is per driver
     * (ringlive_table), in the file /system/etc/led_mute_ring_config.json links to, /data/ledcontroller's (laser's
     * way, main.sh led_frame copies it for hassmic): the HAL's copy of led_mute_ring_config_1.json or _2.json, two
     * sets of currents.  Its "pwm" is 1 at every level (the level is its "current", the driver's global current,
     * ledcontroller's), so the live ring's colours go at full duty as stock's do.  device.conf LED_FRAME globs the
     * same files.  From the firmware, not run */
    .ring_led_color = "/sys/class/leds/%s:ledmod_%d/color",
    .ring_led_chips = (const char *const[]){ "lp5036", "is31fl3246", "aw21036", NULL },
    /* measured on one Echo Dot 4 with the TAS5805M (2026-12-18, volcurve.c board_vol_brownie): a multitone through the
     * speaker, heard by a PC's microphone, the amplifier at stock gain (issue #388: the curve before it, heard by the
     * Echo's own microphones, flattened above 50).  Not measured on a MAX98396 board */
    .volume_curve = board_vol_brownie,
    /* The speaker amplifier is a Maxim MAX98396 (max98396@3d, i2c 0) or a TI TAS5805M (speaker_gains above), by board.
     * The MAX98396 as cannoli's: the mixer paths (mixer_paths_prq.xml, "speaker-maxim") set "Speaker Volume A" 11,
     * +15 dB of +4..+21 (cannoli's TLV, 1 dB a step; cannoli's stock is 10).  +6 dB at most until someone has listened
     * at full volume, as on cannoli: 17, the control's top.  spkgain.c takes whichever the card has */
    .speaker_gain = "Speaker Volume A",
    .speaker_gain_stock = 11,
    .speaker_gain_limit = 17,
    .speaker_gain_alt = speaker_gains,
    /* micHfp, from the firmware only: stock's own calls record it (libpjmedia-audiodev.so, byte for byte cannoli's and
     * laser's), and AFE.cfg has the "Voice" path (VOIP AEC, RES, NR, CNG, AGC, VOIP Tx limiter).  Not measured here, so
     * call.c's echo cap (call_echo_cap_db) stays off */
    .call_mic = 1,
    /* phone calls (docs/re-hfp.md): cannoli's path, from the firmware, not run here.  The same MT7663
     * (/system/vendor/firmware/mt7663_patch_e2_hdr.bin) behind the same btmtksdio, which sets the chip's PCM side itself.
     * The kernel's DAPM table (mt8512-afe-pcm, read out of the zImage's Image): DL6 -> I00/I01 -> "O00 I00"
     * / "O01 I01" -> PCM1 Playback, PCM1 Capture -> I02/I03 -> "O02 I02" / "O03 I03" -> UL5, and the machine driver's
     * "HFP Out"/"HFP In" on PCM1: cannoli's.  (The vendor mixer_paths' bt-sco paths, O00 I07 / O13 I00, are the HAL's
     * own streams, not ours.)  Channels as cannoli's (UL5 two whatever is asked) until measured */
    .sco = SCO_PCM, .sco_play = "DL6 Playback", .sco_cap = "UL5 Capture", .sco_play_ch = 1, .sco_cap_ch = 2,
    .sco_msbc_chip = 1,             /* not run here: cannoli's MT7663 and links, measured there (2026-11-25) */
    .sco_route = (const char *const[]){ "O00 I00 Switch", "O01 I01 Switch", "O02 I02 Switch", "O03 I03 Switch", NULL },
    /* Sendspin's output latency from the mixer's count (2026-12-06, the latency station, docs/sendspin-latency.md: an
     * INMP441 10 and 20 cm from the grille, 22 C, 70 s of stream before the chirps): with 70 counted, six runs of 30
     * chirps -23.44 ms early (run medians -22.56..-23.66; std 0.07-0.11 ms a run).  A session before it with 30 s of
     * stream had every run inside mixsteer's glide (-35 to -24 ms a run, tau 20 s).  70 - 23.44, so 47 */
    .music_latency_ms = 47,
};
