/* Echo Show 15 2nd gen 2024 (cypress), Fire OS 7575.1 (PS75751.7860N, build 0037146768516).  Amlogic SoC, Android 9,
 * 1920x1080 landscape touchscreen, TAS5805m tweeter+woofer amplifiers, TCS3400 light sensor, gpio-privacy latch and
 * button as on athena.  Probed over root/adb on a running Echo Show 15 on 2026-12-30. */
#include "board.h"
#include <stddef.h>

/* No earcon folder in this firmware: stock's sounds are resources of its apps, stored uncompressed (sounds.c reads
 * them out of the APKs).  Names and paths checked in this firmware's APKs (2026-12-30); the comms and alarm APKs have
 * their resource names shrunk, so only the entries that match athena's names are listed here for now. */
#define SIM  "/system/priv-app/SpeechInteractionManager/SpeechInteractionManager.apk"
#define KSUI "/system/priv-app/KnightSystemUI/KnightSystemUI.apk"
#define KSET "/system/priv-app/KnightSettings/KnightSettings.apk"
static const struct board_sound sounds[] = {
    { "ui_wakesound", SIM, "res/7E.mp3" },
    { "ui_wakesound_touch", SIM, "res/7E.mp3" },
    { "state_privacy_mode_on", KSUI, "res/raw/kni_controls_privacy_mode_on.mp3" },
    { "state_privacy_mode_off", KSUI, "res/raw/kni_controls_privacy_mode_off.mp3" },
    { "state_volume_adjust_tone", KSUI, "res/raw/kni_controls_volume_adjust.mp3" },
    { "state_bluetooth_connected", KSET, "res/raw/kni_system_bluetooth_bt_connected.mp3" },
    { "state_bluetooth_disconnected", KSET, "res/raw/kni_system_bluetooth_bt_disconnected.mp3" },
    { NULL, NULL, NULL },
};

const struct board board = {
    .model = "Echo Show 15 2nd gen (cypress)",
    .project = "hassmic.echo-show-15-2nd-gen",
    .product = "Echo Show 15 2nd gen (hassmic)",
    .kiosk = 1,
    .backlight = 1,
    .adaptive_colour = 1,                                           /* ambientdisplayinfo + com.amazon.feature.adaptive_color */
    .default_name = "Echo Show 15 2nd gen",                         /* + MAC; slug = the project's model */
    .codename = "cypress",

    /* gpio-keys (event6): KEY_VOLUMEUP/KEY_VOLUMEDOWN and the camera shutter (EV_SW 9).  No action button.  By name:
     * the event numbers depend on the probe order. */
    .keypad = "name:gpio-keys",
    .action_combo = 1,                                              /* the settings page's login, adb, Improv */
    .grab_keys = 1,                                                 /* else PhoneWindowManager turns its stream volume too */
    /* gpio-privacy driver: state is 1 with the mics muted; latch input is event4 (SW_MUTE_DEVICE), button event5
     * (KEY_POWER).  enable-gpio-toggle-duration is 1000 ms (device tree), so confirm the press from the latch within
     * 2 s like athena. */
    .privacy_state = "/sys/devices/platform/gpio-privacy/state",
    .privacy_input = "name:gpio-privacy-state",
    .privacy_latch = 1,
    .privacy_button = "name:gpio-privacy-button",
    .privacy_settle_ms = 2000,

    /* MT7961 over btmtk_sdio_79x1.ko: this driver registers hci0 through the kernel Bluetooth stack and only exposes
     * /dev/stpbtfwlog (no raw HCI character device).  hassmic's raw-HCI ble backend cannot open it; Android's
     * Bluetooth service is stopped (device.conf BT_SERVICE), Bluetooth proxy/pairing stay open for now. */
    .bt_dev = NULL,
    .bt_service = NULL,
    .bt_mac = "/proc/idme/bt_mac_addr",

    .wake_id = "alexa",
    .wake_manifest = "/system/local/models/keyword/en-US/ALEXA/pryon.manifest",
    .earcon_dir = "/data/local/hassmic/earcon/",
    .earcon_zip = sounds,
    .thermal_type = "soc_thermal",
    /* TCS3400 (RGBC) input device tcs3400_als; its als_lux stays 0 without calibration, so main.c computes the lux from
     * the raw channels as stock's virtual_als does */
    .light_sensor = { "tcs3400:/sys/devices/virtual/input" },
    .volume_steps = 100,                                            /* the light band (ring_band.c) shows the level in % */
    /* volume curve not measured on this model yet: the Echo Dot 2's stands in (devices/README.md: how to measure) */
    /* Amazon's call processing (audio_android.c): this HAL has libasp's "Voice" pipeline for VOICE_COMMUNICATION */
    .call_mic = 1,
    .volume_curve = board_vol_dot2,
    /* cold output not measured yet: audio_android.c's 350 ms lead-in stands in */
    /* OpenSL ES fast track not measured on cypress yet; the normal mixer path is left to the default */
    /* speaker gain: card 0 has separate "Tweeter Master Volume" and "Woofer Master Volume" controls (both 110 at
     * boot), no combined control.  A single-control raise would unbalance the two amplifiers, so no speaker_gain
     * setting until both can be moved together. */
    /* Bluetooth calls: no SCO route configured yet (no raw HCI backend on this driver) */
};
