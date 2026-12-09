# Native alarm and reminder volumes

Sound > Volume > Separate volumes now includes Alarms and Reminders.
Each has its own level or follows music with an offset, saved like the
existing voice/sounds/timer/call controls. The Reminder level applies
to both the stock notification sound and spoken message. It does not
change ordinary announcements or Assist replies.

Existing alarms retain their explicit 0..100 volume. New web-created
alarms default to the Sound page setting. Edit an existing alarm and
select Use Sound page alarm volume to migrate it without changing the
schedule. Native alarm API volume 101 means use the shared setting;
0..100 retain the existing override semantics. The on-disk format is
unchanged, but older firmware rejects records using 101; before rollback
convert such records back to explicit levels. With separate volumes off,
default alarms and reminders follow the main volume; explicit alarm
overrides still apply.

Bench checks: set reminder and voice reply levels far apart, confirm
both chime and reminder speech use the reminder level and ordinary
Assist is unchanged. Verify alarm override and default, volume linking,
music restoration and settings persistence across reboot. The hardware
volume keys adjust the shared alarm volume while a default alarm rings
and the reminder volume during speech (when separate and unlinked).
