# Native alarms: Home Assistant and regression checklist

Reload the ESPHome integration after installing the new binary. In Developer Tools > Actions, look for the device-prefixed alarm_put, alarm_delete, alarm_dismiss and alarm_snooze actions. The keyed connection is required.

alarm_put takes one string argument named alarm, formatted as ID H M MASK ENABLED SNOOZE VOLUME NAME. ID 0 creates a new record; existing IDs update. Mask Sunday=1, Monday=2, Tuesday=4, Wednesday=8, Thursday=16, Friday=32, Saturday=64; 127 daily. Example: "0 7 30 62 1 5 70 Work alarm". Obtain IDs from the native web page. alarm_delete takes a string id. Dismiss and snooze take no arguments. Actions do not return a result payload; verify changes on the web page or device log. Voice intent routing and HA state entities are not included in this initial action interface.

## Host tests
Run from repository root:
```sh
gcc -std=c11 -Wall -Wextra -Werror tests/native_alarm_test.c -o /tmp/native_alarm_test && /tmp/native_alarm_test
gcc -std=c11 -Wall -Wextra -Werror tests/native_alarm_store_test.c -o /tmp/native_alarm_store_test && /tmp/native_alarm_store_test
make DEVICE=crumpet WIFI_ROAMING=0 -j4 build/crumpet/hassmic
```

## Device acceptance (not yet executed)
- Back up current working binary and state before deployment; keep wireless ADB and rollback available.
- Create, edit, disable, delete alarms via web and HA; reload page and reboot; verify IDs and settings persist.
- Schedule two alarms for the same minute; dismiss first and verify second rings; snooze and verify re-ring.
- Verify original sound and alternating LEDs, microphone mute indicator and Assist ring priority.
- Test Sendspin and Bluetooth separately: playing before alarm, paused before alarm, user starts another source during alarm, dismissal and snooze. Verify volume unchanged.
- Disconnect HA after clock sync; verify scheduled firing and physical dismissal. Cold boot offline with NTP available and unavailable; never fire on invalid clock.
- Verify local timezone and next-alarm display, DST repeated-hour suppression and skipped-hour policy using a test clock, not the production clock.
- Verify existing wake word, Assist timers, Drop In, volume buttons, music playback, web authentication and reboot.
- Restore previous binary if any regression occurs. Do not modify stable branch or firmware.
