# Native reminder management

Signed GET /api/reminders returns TSV: header @reminders, valid clock,
local civil day, pause-until civil day (0 if inactive). Each record:
ID, HOUR, MINUTE, MASK, ENABLED, TARGET_DAY, STATE, TEXT.
State 0 idle, 1 due, 2 delivery in progress. Sunday is bit 0.
Civil days are days since 1970-01-01 in the local calendar.

Signed POST /api/reminders:
- put ID H M MASK ENABLED DAY TEXT (ID 0 creates, DAY 0 picks next occurrence)
- in MINUTES TEXT (minute resolution; 1..525600)
- delete ID
- enable ID 0|1
- pause DAYS (1..365 calendar days)
- resume

ESPHome keyed actions: reminder_put/reminder_in/reminder_enable take
a string named reminder; reminder_delete takes id; reminder_pause takes
days; reminder_resume has no arguments. Commands omit the leading verb.
Text sensors: native_reminder_pending (count as text),
native_reminder_paused_until (date or empty), native_reminder_next
(local date and time or empty). Binary sensor: native_reminding.
The complete reminder list remains available through the signed web API.

The web Reminders page is separate from Alarms. Pending reminders can be
deleted or disabled; in-progress delivery cannot be edited or deleted.
Relative time uses local civil minute arithmetic, not a monotonic timer.
Recurring reminder speech can be cached locally within a shared 4 MiB
budget. Uncached reminders require HA for speech generation.
Voice sentence/intent integration is a separate follow-up.

Bench checks: create a reminder in 2 minutes, confirm live chime and
speech and removal; test recurrent, disabled, pause/resume, edits,
deletion, reconnect delivery, reboot persistence and HA actions.
