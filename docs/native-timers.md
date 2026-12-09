# Native countdown timers

Countdowns are device-owned and use the monotonic clock. They continue
during HA disconnection but do not survive a daemon restart.

## Management

Signed GET /api/timers returns tab-separated rows:

ID, ACTIVE, ORIGINAL_SECONDS, REMAINING_SECONDS, NAME.

Signed POST /api/timers accepts the following commands. The keyed
ESPHome timer_manage action accepts the same command string.

- start SECONDS [NAME]
- pause [ID or NAME]
- resume [ID or NAME]
- cancel [ID or NAME]
- adjust SIGNED_SECONDS [ID or NAME]
- dismiss

Durations are bounded to seven days. An omitted target is accepted
only when exactly one countdown exists. Ambiguous names are rejected.
Dismiss stops ringing timers without cancelling running countdowns.

Countdown and ringing storage are dynamically allocated. Both tables
reserve sufficient space before a new timer is accepted.

## Home Assistant

- Timers: whole-number text count of active and paused countdowns.
- Timer ringing: binary sensor.
- Ringing timers: names of ringing timers.
- Stop ringing: existing dismissal button.

The old Next timer entities and HA-owned timer events are retired.
Voice sentence integration is outside this contribution.

## Regression checklist

- Start multiple named and unnamed timers.
- Start more than eight concurrent timers.
- Pause, resume, adjust and cancel individual timers.
- Reject ambiguous names, invalid durations and oversized commands.
- Verify simultaneous expiry and dismissal.
- Disconnect HA while countdowns are running.
- Verify timer volume, LED behavior and music restoration.
- Verify alarms and reminders remain unaffected.

Dedicated timer tests and target hardware validation remain outstanding.
