# Native reminder speech transport

Reminder records and due state live on the device. Recurring reminder
speech can be cached locally after successful decoding.
The ESPHome voice subscriber must also allow the device to perform Home
Assistant actions. The device requests assist_satellite.announce using the
satellite's MAC-based entity selection, with preannounce disabled. HA uses
the satellite's configured pipeline TTS engine (Piper for the local setup).
The returned announcement message must match the outstanding reminder.

One request is outstanding at a time. Cached recurring reminders can
play without HA. Uncached reminders remain pending while HA is unavailable. A missing response times out after 60 seconds; unsuccessful
delivery is retried with exponential backoff up to 64 seconds. The pending
record survives restart. Successful speech decode and playback queue drain
are required before committing completion. A failed persistence operation
is retried without replaying speech during the same process lifetime.
Ordinary Assist speech ducking/restoration is reused, rather than stopping
or restarting arbitrary music sources.

Bench verification:
- Confirm HA device actions are allowed and Piper is configured.
- A due reminder should chime, speak, pause 1.5 seconds, then chime and
  speak again. A one-time record disappears only following both passes;
  a recurring record remains.
- Disable HA before a cached recurring reminder is due: verify local playback.
- Repeat with an uncached reminder: reconnect and verify pending delivery.
- Edit or delete a recurring reminder: verify cache invalidation.
- Exhaust the cache budget: verify fallback to live speech.
- Interrupt speech or return invalid URL: record remains pending.
- Concurrent unrelated announcements must not complete pending reminder.
- Test with Bluetooth and Sendspin playing, and with a ringing alarm.
- Reboot during speech: pending delivery may repeat (at-least-once).
- Test DND, action permission disabled, and HA restart.

Reminder CRUD is available through the signed web API and keyed ESPHome
actions. Voice intents are separate. Hardware and full target build
verification of this contribution are still required.

## Notification sounds

The matching reminder announcement plays two chime/speech pairs with a
1.5-second playback-queue pause between them, through the same playback queue.
The second pass reuses cached speech when available, otherwise it fetches
the same already-generated TTS URL. HA receives only one announcement request. Completion requires both speech passes and
the final playback drain. An incomplete delivery remains pending for retry. One-time: alerts_notification_03.mp3.
Recurring: alerts_notification_02.mp3. alerts_notification_01.mp3 is reserved
for future paging (not implemented here). The files are read directly from
/system/local/share/earcon/base; no upload, copying or redistribution of stock notification sounds.
If the file is absent, speech still plays. Other HA announcements keep their
normal preannouncement behavior.


## Recurring speech cache

Only recurring reminder speech is cached, under the device state directory.
Entries are keyed by reminder ID and validated against the exact message.
Downloads are staged and committed atomically after successful decoding.
Editing the message or deleting the reminder invalidates its cache.

The aggregate cache budget is 4 MiB, including staged files. When space
within that budget is unavailable, playback falls back to live HA speech.
One-time reminders are not cached. Cached speech does not require a live
HA connection, but normal clock, DND and playback arbitration still apply.

The cache contains spoken reminder content. It is stored with mode 0600
and is not intended as a general-purpose audio archive.
