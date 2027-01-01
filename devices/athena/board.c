/* Echo Show 8 2nd gen 2021 (athena), Fire OS 7574.1 (PS75741, build 7080).  MediaTek MT8183, Android 9, 8" touchscreen,
 * TAS5805m speaker amplifier, TCS3400 light sensor, a privacy gating driver as on the Dots.  Probed over adb on a running
 * Echo Show 8 on 2026-10-14, then installed on it (docs/re-athena.md). */
#include "board.h"
#include <stddef.h>

/* No earcon folder, as on checkers and crown: stock's sounds are resources of its apps, stored uncompressed (sounds.c reads
 * them out of the APKs, and out of /system/hassmic-removed once the install took the apps off the partition).  crown's entries
 * and the wake sound, checked in this firmware's APKs (aapt dump resources, 2026-10-14).  Unlike crown's, athena's
 * SpeechInteractionManager has ful_ui_wakesound_hybrid (res/7E.mp3, as on checkers; ban_ui_wakesound is res/-E.ogg, the
 * other product's) and ful_ui_endpointing (res/Eh.mp3, not used).  No setup beacon in any app: the built-in tone stays for Identify. */
#define SIM "/system/priv-app/SpeechInteractionManager/SpeechInteractionManager.apk"
#define KSUI "/system/priv-app/KnightSystemUI/KnightSystemUI.apk"
#define KSET "/system/priv-app/KnightSettings/KnightSettings.apk"
#define COMM "/system/priv-app/com.amazon.comms.multimodaltachyonarm/com.amazon.comms.multimodaltachyonarm.apk"
#define ALRM "/system/priv-app/com.amazon.alarms/com.amazon.alarms.apk"
static const struct board_sound sounds[] = {
    { "ui_wakesound", SIM, "res/7E.mp3" },
    { "ui_wakesound_touch", SIM, "res/7E.mp3" },
    { "state_privacy_mode_on", KSUI, "res/raw/kni_controls_privacy_mode_on.mp3" },
    { "state_privacy_mode_off", KSUI, "res/raw/kni_controls_privacy_mode_off.mp3" },
    { "state_volume_adjust_tone", KSUI, "res/raw/kni_controls_volume_adjust.mp3" },
    { "state_bluetooth_connected", KSET, "res/raw/kni_system_bluetooth_bt_connected.mp3" },
    { "state_bluetooth_disconnected", KSET, "res/raw/kni_system_bluetooth_bt_disconnected.mp3" },
    { "comms_drop_in_incoming", COMM, "res/raw/ful_comms_drop_in_incoming.mp3" },
    { "comms_call_connected", COMM, "res/raw/ful_comms_call_connected.mp3" },
    { "comms_call_disconnected", COMM, "res/raw/ful_comms_call_disconnected.mp3" },
    { "comms_call_incoming_ringtone", COMM, "res/raw/ful_comms_call_incoming_ringtone.mp3" },
    { "comms_outbound_ringtone", COMM, "res/raw/ful_comms_outbound_ringtone.mp3" },
    /* the timer's and the alarm's, as the Dots' (issue #63; the alarms app keeps them, stored) */
    { "system_alerts_melodic_02", ALRM, "res/raw/system_alerts_melodic_02.mp3" },
    { "system_alerts_melodic_01", ALRM, "res/raw/system_alerts_melodic_01.mp3" },
    { NULL, NULL, NULL },
};

const struct board board = {
    .model = "Echo Show 8 2nd gen (athena)",
    .project = "hassmic.echo-show-8-2nd-gen",
    .product = "Echo Show 8 2nd gen (hassmic)",
    .kiosk = 1,
    .backlight = 1,
    .adaptive_colour = 1,                                           /* verified ambientdisplayinfo + adaptive_color feature */
    .default_name = "Echo Show 8 2nd gen",                          /* + MAC; slug = the project's model */
    .codename = "athena",

    /* gpio-keys: volume up/down and the camera shutter (EV_SW 9).  No action button.  By name: the event numbers depend
     * on the probe order (getevent -il: gpio-keys is event4 on the Echo Show 8, 2026-10-14) */
    .keypad = "name:gpio-keys",
    .action_combo = 1,                                              /* the settings page's login, adb, Improv */
    .grab_keys = 1,                                                 /* else PhoneWindowManager turns its stream volume too */
    /* the gpio-privacy driver (as donut's): state is 1 with the mics muted, its two input devices are the latch ("gpio-privacy-state",
     * SW_MUTE_DEVICE) and the button ("gpio-privacy-button", KEY_POWER).  state is system's, 0444 */
    .privacy_state = "/sys/devices/platform/gpio-privacy/state",
    .privacy_input = "name:gpio-privacy-state",
    .privacy_latch = 1,
    /* the driver holds the enable line for enable-gpio-toggle-duration (1000 ms, device tree) before it changes state and
     * reports it: measured 2026-10-15, button event to latch 1.23 and 1.29 s muting, 0.28 s unmuting, while the red light
     * under the button follows the press at once.  The press itself is early enough to show it */
    .privacy_button = "name:gpio-privacy-button",
    .privacy_settle_ms = 2000,

    .bt_dev = "/dev/stpbt",                                         /* btmtksdio.ko */
    /* no init service of Amazon's: the HIDL HAL that holds the node (bluetooth-1-0) is stopped by alexa-off.sh (device.conf
     * BT_SERVICE), Android's Bluetooth app is off the partition (STOCK_APPS_OUT) */
    .bt_service = NULL,
    .bt_mac = "/proc/idme/bt_mac_addr",

    .wake_id = "alexa",
    .wake_manifest = "/system/local/models/keyword/en-US/ALEXA/pryon.manifest",
    .earcon_dir = "/data/local/hassmic/earcon/",
    .earcon_zip = sounds,
    .thermal_type = "mtktscpu",
    /* TCS3400 (RGBC), an input device of its own whose attributes carry the raw channels; its als_lux stays 0 (no
     * calibration table), so main.c computes the lux as stock's virtual_als does.  The input's number is not fixed, but
     * this driver's name is. */
    .light_sensor = { "tcs3400:/sys/devices/virtual/input" },
    .volume_steps = 100,                                            /* the light band (ring_band.c) shows the level in % */
    /* volume curve not measured on this model yet: the Echo Dot 2's stands in (devices/README.md: how to measure) */
    /* Amazon's call processing (audio_android.c "a call as stock's calls have it"): stock's calls record
     * VOICE_COMMUNICATION, which this HAL gives libasp's "Voice" pipeline (getAspPipelineType: 7 -> 1), in
     * MODE_IN_COMMUNICATION, beside the wake word's HOTWORD (2026-11-26: the Show 5 ran it, the others by the same
     * firmware code) */
    .call_mic = 1,
    .volume_curve = board_vol_dot2,
    /* Cold output (tools/cold-lead.py with USB mic, 2026-12-04): at 0 ms lead-in after 4, 8, 15 and 30 s idle (TAS5805m
     * in deep sleep) tone A lost 4, 2, 0 and 0 ms (41-42 dB over the room; dmesg shows tas5805m unmuting ~89 ms before
     * mtk_pcm_I2S0dl1_start clocks out PCM).  In logcat, AudioALSAPlaybackHandlerNormal() -> open() -> first write takes
     * 93-110 ms (+ 85 ms = ~195 ms, well inside earsup.c's 400 ms D_MAX). */
    .cold_lead_ms = -1,
    /* OpenSL ES's fast track waited ~633 ms in every player's start ("did not receive expected priority boost on time":
     * avc denied setsched from system_server, 2026-11-29); the normal mixer reaches its first callback in 4 ms cold,
     * 13 ms warm.  sepolicy.rules allows setsched since 2026-12-06, but installs before it keep their policy, and the
     * fast track with it was never measured here */
    .sl_perf_none = 1,
    .music_ts_trusted = 1,          /* its AudioTrack timestamp known to be good (the maintainer, 2026-12-21) */
    /* TI TAS5805m amplifier: its "Master TAS5805m Playback Volume" is a digital volume, 0..158, 100 at boot, no dB table
     * (0.5 dB steps assumed: the chip's own).  Listened to with music at full volume, 2026-10-15: 115 and 120 clean, 122
     * clean, 130 distorted ("gross"); a rap track's bass then clipped at 122, so 118 is the limit: +9 dB on that assumption.  The
     * audio HAL did not rewrite it after a voice reply or a change of the setting (2026-10-15); the watcher stays, as on the Dot 2. */
    .speaker_gain = "Master TAS5805m Playback Volume",
    .speaker_gain_stock = 100,
    .speaker_gain_steps = 2,
    .speaker_gain_limit = 118,
    /* phone calls (docs/re-hfp.md "The Echo Show 8 2nd gen's pins"): from the firmware, this path not run yet.  An MT7663
     * behind btmtksdio v0.0.1.13, which sets the chip's PCM side itself after every reset, with cannoli's command.  The
     * HAL's own BTSCO devices, VOIP_Call_BT_Playback / _Capture, drive the SoC's DAI BT / MRG interface, which no pin
     * state of its device tree selects: a call on them was garbled noise (issue #476).  The device tree muxes I2S3_DO (GPIO3) and
     * I2S0_BCK / _LRCK / _DI (GPIO5-7), I2S1 and I2S2 being the speaker's amplifier and the microphones' ADC: taken for
     * the chip's PCM pins.  The control has I2S0 and I2S3 share one clock pair, and is read as the devices start */
    .sco = SCO_PCM, .sco_play = "I2S3DL3_PLayback", .sco_cap = "I2S0VUL2_Capture", .sco_play_ch = 2, .sco_cap_ch = 2,
    .sco_route = (const char *const[]){ "Audio_I2S0_I2S3_4pin", NULL },
    .sco_msbc_chip = 1,             /* not run here: an MT7663 as cannoli's, measured there (2026-11-25) */
};
