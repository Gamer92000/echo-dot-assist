# Cheesecake 8349: DisplayD and Hassmic integration

This report combines static analysis of the pinned Fire OS 6.5.7.5 (`NS6575/8349`) rootfs with runtime observations from the rooted v10 device on 2026-11-29 and 2026-11-30.
`displayd` owns the white dot-matrix display, including its native clock and volume overlay; the RGB ring belongs to the separate `ledcontroller` process.
The Cheesecake profile now has a separate DisplayD backend while retaining `screen_none.c` for the Echo Show interface, which is not the matrix display.

## Evidence and provenance

Static paths below are relative to `firmware/cheesecake/rootfs/` in this component.
The pinned package and unpacking provenance are recorded in [the Cheesecake profile](../devices/cheesecake/README.md).
The outer workspace also contains `firmwares/work/cheesecake-8349/{system.img,boot.img}`.
The following SHA-256 values matched the local unpacked files and bytes read directly from the running `/system` files through `adb exec-out cat`, hashed on the host:

| File | SHA-256 |
|---|---|
| `system/bin/displayd` | `623dde63f09245061c7d465bb7bd1d172cbef02f6bbbb16ce2ae1a55a2e29e81` |
| `system/lib/libdisplay_hal.so` | `ec6622c00fe9b9973a37a0a647eda17c68294bb4a347e4e2f6997d4690139bbb` |
| `system/etc/DisplayConfig.json` | `f75ce4425678851367e2f9994628cf5e1125060842e7ac5c85b112cd8fde64f0` |

Reading `system/bin/displayd` directly from the pinned SquashFS with `unsquashfs -cat` gives the same hash.
The pinned `boot.img` is a FIT with `kernel-1`, `ramdisk-1`, and HVT/EVT/DVT device-tree images; its SHA-256 is `f58b26e7625c2302f120ec6c0f00bc6823cc5a29392bd6ef3bf611122881b8fd`.
Its `ramdisk-1` data is a gzip-compressed newc archive despite the FIT compression property being `none`.
Inspection of that archive found displayd-related labels in `file_contexts.bin` and `property_contexts`, but no displayd init service definition there.
The service definition described below comes from the SquashFS `/system/etc/init/` directory.

**Confidence:** matching hashes and the live process evidence are direct observations for this build and boot.
Binary strings and imported symbols establish that code/interfaces exist, but do not prove their complete schemas, authorization, or behavior.
A single socket/process snapshot does not establish behavior throughout boot or in every stock mode.

## Startup, identity, and confinement

`system/etc/init/init.displayd.rc:55` starts `displayd` when `amazon.headless.BOOT_COMPLETED=1`.
The service block is:

```rc
service displayd /system/bin/displayd
   class main
   user display_controller
   group aipc dbus ace_group system ace_maplite ace_kvstore als wakelock davs
```

There are no command-line arguments, explicit `disabled`/`oneshot` flags, or explicit capabilities in that block.
The property hook is an explicit startup path; the absence of `disabled` means it should not be described as the only possible init startup path without tracing class startup too.
The live process had init as its parent, command line `/system/bin/displayd`, and `init.svc.displayd=running`.
Its four UID fields were 5104 (`display_controller`), its primary GID was 2901 (`aipc`), and supplementary groups were `1000 1038 3010 5002 5003 5014 5102 5121`.
Permitted/effective capabilities were `0000000800000000`, corresponding to `CAP_WAKE_ALARM`; inheritable and ambient sets were zero.
`NoNewPrivs` and `Seccomp` were both 0 in this snapshot.
The executable is an ARM32 little-endian ELF PIE using `/system/bin/linker`.

SELinux was **Enforcing**, the process domain was `u:r:displayd:s0`, and the binary label was `u:object_r:displayd_exec:s0`.
The live AIPC directory/socket had `displayd_aipc_tmpfs` labels, and the display frame, brightness, and whitebalance nodes inspected had `sysfs_display_frame` labels.
`property_contexts` labels `displayd.already_launched` as `displayd_already_launched_prop`.
The policy also contains `displayd`, `display_service`, and related type names, but the full allow rules and caller-domain permissions were not decoded.
Root ADB access therefore does not establish that a future confined Hassmic service can use these interfaces.

## Hassmic-domain read-only check (2026-11-29)

On the running v9 debug image, a Hassmic-domain `lipc-probe -v com.amazon.displayd` completed successfully with the intended Puffin UID and configured `aipc`/`dbus` groups.
It returned `displayType` and `i18nConfigPath` without issuing a display command or changing a property; the resource path value is omitted here.
This confirms read-only LIPC property access under `u:r:hassmic:s0`, but does not validate AIPC command delivery or matrix control.
The same Hassmic-domain `aipc-probe com.amazon.displayd` exited with signal 11, and the matching log window contained no AVC explaining the crash.
A Hassmic-domain read attempt on an AW21036 brightness node returned `Permission denied`, but no matching AVC was isolated for that access.
Frame writes remain unavailable through DAC because the frame attributes are owned by `display_controller:display_controller` with mode `0664`, while Hassmic is not in the `display_controller` group.
No display property was written, no frame or brightness node was changed, and no animation or render command was sent.

## Hassmic-domain read-only check on v10 (2026-11-30)

On v10, `displayd` remained running in its stock `display_controller` identity and `u:r:displayd:s0` domain.
From Hassmic's `u:r:hassmic:s0` context, `lipc-probe -v com.amazon.displayd` returned `displayType` and `i18nConfigPath` without writing either property.
The LIPC `displayType` value was empty, and the generated resource path is omitted.
The same-domain `aipc-probe -v com.amazon.displayd` completed successfully and returned `brightnessSlider=50`, `displayBrightness=0`, `userAdaptiveBrightnessState=1`, `userBrightness=50`, and an empty `displayType`.
These values are a read-only snapshot and may change with ambient brightness or service state.
The v9 AIPC probe had exited with signal 11, while the v10 probe succeeded with Hassmic marked permissive; this difference is observed but does not isolate the cause.
No AIPC request, property write, frame/brightness sysfs write, animation, or visually observed output was attempted.
The results establish access to the probe's read-only property surface, not a command envelope, acknowledgement, focus lifecycle, or safe matrix-write contract.

## Hassmic-domain comparison with Enforcing policy (2026-11-30)

The v10.3 temporary policy helper was used to remove only `permissive hassmic`, leaving global SELinux Enforcing and preserving the root recovery domain.
The Hassmic-domain `lipc-probe -v com.amazon.displayd` exited successfully, but the output filter captured no properties, so this run adds no new LIPC values.
The first read-only `aipc-probe -v com.amazon.displayd` exited with status 139 while Hassmic was enforced, with recorded denials involving `/proc/self/comm` and the `aipcd_tmpfs` directory.
A follow-up enforced run succeeded with a temporary candidate whose only effective addition was `allow hassmic aipcd_tmpfs dir { read search }`; a requested `proc_comm` write rule produced no policy delta.
The successful AIPC probe returned `brightnessSlider=50`, `displayBrightness=0`, `userAdaptiveBrightnessState=1`, `userBrightness=50`, and an empty `displayType`.
A separate enforced LIPC read returned an empty `displayType` and exited 0; its generated `i18nConfigPath` value is omitted.
The exact temporary policy and device-state snapshots were restored and verified after both runs.
No AIPC command, property write, frame write, animation, or visible output test was sent.
The [full v10 live report](../../../../research/cheesecake-hassmic-v10-live-2026-11-30.md) records the commands and adjacent policy/service state.

## Local control surface

The live Binder service list had `LedController: [com.amazon.ledcontroller.ILedController]`, with no displayd-named service.
`displayd` nevertheless held two `/dev/binder` descriptors and loaded `libbinder.so` transitively, so this is evidence about published service names, not proof of no Binder use.
Its directly observed control surface is AIPC and LIPC under `com.amazon.displayd`.

The process owned a Unix `SOCK_SEQPACKET` listening socket at `/dev/aipc/149/ss`, plus an accepted socket with the same path.
`/dev/aipc/149` was owned by `display_controller:aipc`, mode `0710`; `ss` was mode `0777` with the same ownership.
The directory and SELinux restrictions remain relevant despite the permissive socket mode.
The numeric directory is an observed routing detail; use service discovery rather than assuming it is a portable ABI.
Matching its open socket inodes against TCP/TCP6/UDP/UDP6/raw/raw6 tables found no Internet-family sockets owned by displayd in this snapshot.
Other unnamed Unix sockets were present and were not all resolved to peer processes.

`aipc-probe com.amazon.displayd` and its `-v` variant returned:

| Property | Type | Access | Read-only observation |
|---|---|---|---|
| `brightnessSlider` | int | read | 50 |
| `displayBrightness` | int | read | 105; ambient-dependent snapshot |
| `userAdaptiveBrightnessState` | int | read | 1 |
| `userBrightness` | int | read | 50 |
| `displayType` | string | read | empty |
| `i18nConfigPath` | string | read/write | DAVS resource path ending in `locale_to_led_hello_message_map.json` |

The resource-directory identifier is deliberately omitted.
`lipc-probe com.amazon.displayd` returned only `displayType` and `i18nConfigPath`, with the same access modes and values.
The empty `displayType` is a real live result despite `DisplayConfig.json` declaring `DotMatrix`; callers should not rely on this property alone for detection.
The stock LIPC transport uses the local D-Bus socket `/dev/socket/dbus` (`system/etc/dbus.conf`, EXTERNAL authentication and filesystem-based socket access).
The D-Bus configuration broadly allows messages and ownership after connection; per-service validation and SELinux still need examination.

### Additional API clues and untested controls

`displayd` imports `AipcWrapper::registerProperty`, `getInstance`, `sendEventWithPayload`, and payload getters for integers, strings, and character vectors from the Puffin utility stack.
Its `IPCHandle` strings name request handlers for user brightness and adaptive-brightness changes, plus event handlers for:

- `RenderAPLTDocument` and `ExecuteAPLTCommands`, including subscriptions from `com.amazon.demo.cx`.
- `SetAlert`, `DeleteAlert`, all-alert updates, timezone/time-format changes, volume and equalizer changes.
- Display state, adaptive brightness, brightness slider, notification indicator, and earcon changes.
- `DisplayStarted`, `adaptiveBrightnessStateChanged`, and `brightnessSliderChanged` outbound notifications.

The same binary names `com.amazon.puffin`, `com.amazon.visualindicator.uxeventsvc`, and `com.lab126.sntp` (`new_time`).
It looks for startup state including `Timezone`, `TimeFormat`, `displayState`, `adaptiveBrightnessState`, `AlertTypeAndStatus`, and `last_update`.
These are integration clues, not a validated list of independently writable DisplayD properties.
Property probing did **not** expose a writable text, frame, time, or brightness property.
Runtime tests below validate the clock readiness events, screen-state event, and volume overlay event; APL-T, brightness requests, and most other events remain untested.

### Alert request and parser schema recovered statically (2026-12-19)

The pinned `/system/bin/displayd` is SHA-256 `623dde63f09245061c7d465bb7bd1d172cbef02f6bbbb16ce2ae1a55a2e29e81`.
Its `IPCHandle` event dispatcher routes `SetAlert` to handler block `0x4c658`, `DeleteAlert` to `0x4c838`, and `AddAlerts` to `0x4cd88`.

| Event | Handler reads after the event-name string | Handler destination |
|---|---|---|
| `SetAlert` | Three required strings in order: token, alert type, scheduled time | `AlertDisplayManager::handleSetAlert` |
| `DeleteAlert` | One required string: alert token | `AlertDisplayManager::handleDeleteAlert` |
| `AddAlerts` | One required string named `alertsJSON` | `IPCHandle::handleAllAlerts`, then the AlertDisplayManager bulk path |

The AIPC event envelope starts with the event-name string, which the generic published-event receiver consumes before invoking these handlers.
Each `SetAlert` handler string is read by a separate `AipcPayload::getStringParam(std::string&)` call, and three local strings are then passed to the manager callback in token, type, time order.
The error branches identify the corresponding missing token, type, or time parameter, and the success log prints the alert type and time.
`DeleteAlert` makes one `getStringParam` call, logs a missing `alertToken` on failure, and passes the resulting string to the delete callback.
These are positional string parameters, not named JSON fields.

The static all-alert loader contains the JSON field strings `alerts`, `token`, `type`, and `scheduledTime`, with separate parse-error paths for token, type, and time.
The live `AddAlerts` probes below confirm a root object containing an `alerts` array of objects whose `token`, `type`, and `scheduledTime` values are strings.
One- and two-item arrays were tested, along with an empty array after two reminders had been added.
The empty array did not clear the existing reminders: both subsequent token deletes avoided the missing-alert warning, while a duplicate delete produced that warning as a positive control.
Arrays larger than two, unknown fields, and whether a batch is applied atomically remain unverified.

The static alert-type parser at `0x1c414` maps `TIMER`, `ALARM`, and `REMINDER` to internal values 1, 2, and 3, and its unknown-type branch rejects other values.
`AlertScheduler::scheduleUpcomingAlertTaskLocked` explicitly declines types other than `TIMER` and `ALARM` for its upcoming-alert notification task.
The 8349 call path is `SetAlert` dispatch at `0x4c658` → `AlertDisplayManager::addAlert` at `0x257a4` → `scheduleUpcomingAlertTaskLocked` at `0x29a8c`.
The scheduler deduplicates tasks by token and creates a `ScheduledExecutor` task whose callback reaches `handleUpcomingAlertLocked` at `0x2a508`; that callback updates the active alarm count only for ALARM, then invokes its stored client callback for upcoming-alert presentation.
`haltUpcomingAlertTaskLocked` at `0x2a268` is the scheduler's stop path, while `DeleteAlert` is dispatched separately at `0x4c838` to `AlertDisplayManager::handleDeleteAlert`.
No expiry or session-completion callback was identified in this scheduler path, consistent with the live TIMER session remaining active about 29.9 seconds after its scheduled time until explicit `DeleteAlert`; this does not exclude other expiry logic elsewhere in DisplayD.
The time parser at `0x1c5c8` contains this anchored timestamp pattern:

```text
^([0-9]{4})-(1[0-2]|0[1-9])-(0[1-9]|[12][0-9]|3[01])T([01][0-9]|2[0-3]):([0-5][0-9]):([0-5][0-9])(\.[0-9]{3})?(Z|[+-]([01][0-9]|2[0-3]):?(00|30|45))$
```

The pattern accepts seconds, an optional three-digit fractional second, and either `Z` or a signed hour offset with minute component `00`, `30`, or `45`.
The live `alerts-time-smoke` probe exercised seconds, milliseconds, `Z`, `+00:00`, `+02:30`, and `+02:45`; the two nonzero offsets were accepted lexically but not applied during epoch conversion.
Negative offsets, colonless offsets, impossible calendar dates, and millisecond timestamps with numeric offsets remain untested.

The saved [deep alerts AIPC log](../../../research/capability-evaluations/stage2/guided-cheesecake-20261217T221011.627064Z/captures/cheesecake-ipc-20261217T221013.520000Z/aipc.log) cross-checks the three-string `SetAlert` tuple with observed `REMINDER`, `TIMER`, and `ALARM` values and token-only `DeleteAlert` events.
The companion [operator steps](../../../research/capability-evaluations/stage2/guided-cheesecake-20261217T221011.627064Z/steps.jsonl) report no pending-reminder indication, a five-minute timer countdown, and a pending alarm time with its separate indicator.

### Alert timestamp offset handling checked live (2026-12-19)

The new `alerts-time-smoke` mode sent five far-future `REMINDER` values through the existing three-string `SetAlert` event and then sent `DeleteAlert` for all five tokens.
Each source timestamp represented Unix second `1797772401`, and DisplayD created an alert object for each event.
The forms `2026-12-20T13:13:21Z`, `2026-12-20T13:13:21.000Z`, and `2026-12-20T13:13:21+00:00` all parsed to `1797772401000` milliseconds.
The equivalent `2026-12-20T15:43:21+02:30` and `2026-12-20T15:58:21+02:45` forms parsed to `1797781401000` and `1797782301000` milliseconds, respectively.
The numeric offset suffix was accepted but did not change the epoch derived from the wall-clock fields, making these parsed times 2.5 and 2.75 hours later than the represented instants.
The probe received local queue status 1 for every event, and DisplayD logged all five `SetAlert` receipts, parse results, and five normal delete handlers without missing-token warnings.
The [initial capture](../../../research/capability-evaluations/display-alert-timestamps-20261219T131300Z/) and [validated rerun](../../../research/capability-evaluations/display-alert-timestamps-validation-20261219T131834Z/) preserve both probe outputs, timestamp comparisons, before/after service state, and scoped DisplayD logs.
Puffin remained stopped, DisplayD remained PID 1964, global SELinux was Enforcing, `MainVolume` stayed 20, and the temporary device binary was removed.
No final `scheduledAlertsCount` property readback or visual state check was made because the probe kept Puffin stopped and used `REMINDER` entries scheduled a day ahead.
Callers should normalize local times to UTC before publishing and send a `Z` timestamp; the probe used Puffin's stock publisher identity from the configured Puffin Unix UID/GID and does not establish a separate publisher or Hassmic enforcing-policy contract.

### Reversible native alert event probe (2026-12-19)

The existing ARM32 `AipcWrapper` probe now supports `alert-smoke` and validates its serialized string order before publishing a unique `REMINDER` token with a UTC timestamp one day ahead, followed one second later by `DeleteAlert` for that same token.
With Puffin stopped, the probe's `SetAlert` and `DeleteAlert` calls both returned local `queue_status=1`.
DisplayD's log confirms receipt of `SetAlert`, creation of an alert object, and parsing of the scheduled timestamp to `1797769004000` milliseconds, followed by receipt of `DeleteAlert` and execution of `AlertDisplayManager::handleDeleteAlert`.
The [probe output](../../../research/capability-evaluations/display-alert-probe-20261219T121612Z/probe-run.txt), [DisplayD log excerpt](../../../research/capability-evaluations/display-alert-probe-20261219T121612Z/alert-log.txt), and [post-test state](../../../research/capability-evaluations/display-alert-probe-20261219T121612Z/status-after.txt) record the run.
Puffin was restored as PID 15973, DisplayD remained PID 1964, `displayState` returned 1, and `MainVolume` remained 20.
No visual state or independent alert-count readback was sampled during this short `SetAlert`-only reminder run.
The probe used Puffin's stock AIPC module identity with Puffin's Unix UID/GID from a root ADB launch; it does not establish a replacement publisher identity or Hassmic SELinux authorization.

### Direct TIMER and ALARM SetAlert display sessions (2026-12-19)

The host `set-alert-smoke TIMER` mode sent the same three-string SetAlert shape with a unique NotificationsV4 token and a timestamp five minutes ahead, sampled the three AW21036 frame files, then sent DeleteAlert after three seconds.
DisplayD parsed the timestamp, created the alert, and activated a priority-2 queueable session; its log says the 298th second remains visible for only about 794 ms after the fade, so countdown starts from that value.
DeleteAlert reached `AlertDisplayManager`, dismissed the active session, and returned focus to `TimeDisplayService`; frame samples 7–17 matched the pre-event samples byte-for-byte.

The `ALARM` case used a unique Alarms token scheduled for the next day and showed one stable frame change: AW21036 `frame_2` index 35 changed from `0x00` to `0x2a` in samples 2–6.
After DeleteAlert, samples 7–17 returned byte-for-byte to baseline on all three channels, consistent with a pending alarm indicator that clears on deletion.
The channel-to-physical-LED mapping was not recovered, and the operator did not visually inspect the LED.

Both SetAlert and DeleteAlert returned local queue status 1, with DisplayD logs independently confirming receipt.
The test ran from root ADB with Puffin stopped, but the sender used Puffin's stock publisher identity and EventMgr module `0x401`; it does not establish a dedicated Hassmic publisher or enforcing-domain authorization.
The [capture](../../../research/capability-evaluations/display-setalert-timer-alarm-20261219T152640Z/) preserves the probe outputs, receiver logs, frame samples, and before/after status.
The short `SetAlert`/`DeleteAlert` capture established scheduling and cancellation before the scheduled time.
The later [direct TIMER expiry probe](../../../research/capability-evaluations/displayd-timer-expiry-20261219T221923Z/analysis.md) showed that priority-2 countdown presentation remained active at least 29.9 seconds after its scheduled time and completed after explicit `DeleteAlert`.
Neither capture tests audible timer firing or reboot persistence, and the physical channel layout and stock owner of expiry audio remain unknown.

The follow-up `REMINDER` probe used a unique NotificationsV4 token scheduled one day ahead and sampled all three AW21036 frame channels for 18 samples before deleting the token.
DisplayD logged alert-object creation and scheduled-time parsing followed by the normal delete handler, but no upcoming-alert task, focus request, or session activation appeared in the captured interval.
Every sampled frame matched the native-clock baseline byte-for-byte, so this pending reminder produced no immediate matrix indicator in the tested window.
This agrees with the earlier operator observation that a pending reminder has no indication, but the operator did not visually inspect the LED during this direct probe and the due-time behavior remains untested.
Static disassembly shows `AlertDisplayManager::addAlert` accepting the reminder object, while `AlertScheduler::scheduleUpcomingAlertTaskLocked` at `0x29a8c` schedules upcoming display tasks only for internal TIMER and ALARM types.
The REMINDER branch skips that task, and no reminder-specific indicator branch was found in the immediate timer/alarm indicator helper; this matches the live frames but does not rule out indirect property side effects or Puffin, UX-event, or remote reminder behavior.
The [reminder capture](../../../research/capability-evaluations/display-setalert-reminder-20261219T154427Z/) preserves the probe output, frames, DisplayD log, and before/after state.

### AddAlerts JSON envelope confirmed with a live probe (2026-12-19)

The existing ARM32 probe now supports `alerts-smoke`, which publishes one `AddAlerts` JSON string in the form `{"alerts":[{"token":"<token>","type":"REMINDER","scheduledTime":"<UTC_TIME>"}]}` and then sends `DeleteAlert` for the same token.
The test ran with baseline `scheduledAlertsCount=0`, `displayState=1`, and Puffin stopped; DisplayD logged receipt of `AddAlerts`, the `IPCHandle::handleAllAlerts` path, alert-object creation, and successful time parsing to `1797770067000` milliseconds.
One second later DisplayD logged receipt of `DeleteAlert` and execution of `AlertDisplayManager::handleDeleteAlert`, and after Puffin was restored the independent AIPC property read returned `scheduledAlertsCount=0`.
The [capture](../../../research/capability-evaluations/display-addalerts-probe-20261219T123425Z/) preserves the payload invocation, DisplayD log, and pre/post state.
The ARM32 probe compiled with `-Wall -Wextra -Werror`, the host wrapper passed `sh -n`, and the remote temporary binary was removed by the wrapper.
Puffin was then left stopped with DisplayD still running to keep the AIPC publisher identity available for continued probe work.
This verifies the tested one-item JSON shape and token deletion on this 8349 build; it does not establish batch atomicity, other alert object fields, or Hassmic-domain authorization.

### Two-item AddAlerts batch probe (2026-12-19)

The `alerts-batch-smoke` mode sends one `AddAlerts` event containing two `REMINDER` objects with distinct tokens and the same UTC scheduled time, then publishes `DeleteAlert` for each token.
Baseline `scheduledAlertsCount` was zero, and DisplayD PID 1964 remained running while Puffin was stopped for the event test.
DisplayD logged one `AddAlerts` receipt and `IPCHandle::handleAllAlerts`, followed by two `AlertDisplayManager::addAlert` calls and two successful time parses to `1797770611000` milliseconds.
It then logged two `DeleteAlert` receipts and delete-handler executions, one second apart.
After Puffin was started for property readback, `scheduledAlertsCount` returned zero, and Puffin was stopped again while DisplayD remained PID 1964.
The [batch capture](../../../research/capability-evaluations/display-addalerts-batch-20261219T124233Z/) contains the baseline, payload output, event log, property readback, and final service state.
Immediate property queries after Puffin startup returned no selected property rows on two occasions; retry queries returned the expected alert count, so callers should allow for property-service readiness after starting Puffin.
This verifies two valid entries are processed individually and deletable by token; it does not prove atomic batch application, partial-error behavior, larger arrays, or visual output.
The ARM32 probe compiled with `-Wall -Wextra -Werror`, the host wrapper passed `sh -n`, and the temporary device binary was removed.

### Empty AddAlerts array leaves existing alerts intact (2026-12-19)

The `alerts-empty-smoke` mode adds two temporary `REMINDER` objects, publishes `AddAlerts` with `{"alerts":[]}`, deletes each token, and then repeats the first deletion as a missing-token control.
DisplayD logged the initial batch as two alert-object creations with parsed scheduled time `1797771167000`, followed by the empty `AddAlerts` handler with no additional alert-object creation.
Both first deletes logged the normal delete path without the missing-alert warning, while only the duplicate delete emitted `Alert does not exist in the list of scheduled alerts, ignoring`.
This positive control shows that the empty array did not clear the two existing reminders in the tested path.
The independent post-test `scheduledAlertsCount` read returned zero after cleanup, and Puffin was left stopped with DisplayD PID 1964 running.
An initial run without the duplicate-delete control had the same event sequence but could not distinguish a clear from a no-op by itself; its [capture](../../../research/capability-evaluations/display-addalerts-empty-20261219T124918Z/alert-log.txt) is retained alongside the [confirmatory capture](../../../research/capability-evaluations/display-addalerts-empty-20261219T125224Z/).
The confirmatory capture contains the scoped event log, wrapper output, property states, and final service state.
The result does not establish whether an empty array clears other alert types, affects persistent state, or participates in batch replacement semantics.
It also does not establish access from an independent publisher or authorization for the Hassmic domain.

### Invalid alert object handling within AddAlerts (2026-12-19)

The `alerts-invalid-smoke` mode sends two two-item arrays: invalid type followed by valid `REMINDER`, then valid `REMINDER` followed by invalid type, using four distinct tokens and a valid common timestamp.
Both `AddAlerts` publishes returned `queue_status=1`, and DisplayD logged `Alert type is unknown` once for each `INVALID_TEST_TYPE` object.
In both orderings, the valid object was created and its time parsed to `1797771684000` milliseconds despite the invalid sibling.
Cleanup deletes for the two invalid-type tokens produced the missing-alert warning, while deletes for both valid reminders followed the normal delete path without that warning.
This shows that an unknown type is rejected per alert object and does not prevent a valid sibling from being added before or after it in the tested two-item batch.
The independent post-test `scheduledAlertsCount` read returned zero after cleanup, and Puffin was left stopped with DisplayD PID 1964 running.
The [capture](../../../research/capability-evaluations/display-addalerts-invalid-20261219T130059Z/alert-log.txt) preserves the scoped DisplayD messages, and the probe output records both payload publish statuses and cleanup attempts.
Missing fields, invalid timestamps, unknown JSON fields, larger batches, and behavior for invalid `ALARM` or `TIMER` siblings remain untested.

### APL-T receiver schema recovered statically (2026-11-30)

Disassembly of the pinned `displayd` recovered the JSON fields consumed by its two APL-T AIPC handlers without sending either event.

| Event | AIPC data consumed by handler | Required JSON root fields |
|---|---|---|
| `RenderAPLTDocument` | One character-vector parameter, converted from bytes to a JSON string | `presentationToken` string and `document` object |
| `ExecuteAPLTCommands` | One character-vector parameter, converted from bytes to a JSON string | `presentationToken` string and `commands` array |

The render handler begins at `0x4ca84`, calls `AipcPayload::getCharVectorParam` at `0x4cac6`, converts the bytes to `std::string`, and dispatches through facade virtual slot `+0x48`.
The execute handler begins at `0x4cb98`, calls the same getter at `0x4cbda`, converts the bytes to `std::string`, and dispatches through facade virtual slot `+0x4c`.
The render manager at `0x2f370` looks up `presentationToken` at `0x2f438`, requires a string, looks up `document` at `0x2f526`, and requires a JSON object.
The execute manager looks up `presentationToken` at `0x302d4`, requires a string, looks up `commands` at `0x303a8`, and requires a JSON array.
The command path checks the presentation token against the active render request; a mismatch is logged and ignored.
`libPuffinUtils.so` has SHA-256 `27f9c520a60e8d73f4438189ee505ab8783ba4aed6ef9a866a260e35d95682d9`; its character-vector serializer writes the two-byte tag `02 00`, a little-endian 32-bit byte length, then the raw bytes.
The stock `aipc-send-event` binary imports only integer and string parameter builders, so its string option is not a substitute for the required character-vector parameter.
Static inspection of the pinned `PuffinApp` now recovers the AIPC event framing on the sender side.
The inspected `PuffinApp`, `demo_cx`, and `libAPLT.so` SHA-256 values are `1a0ba97eaaffae987e3c1e1bbee3de14b8610047ae9762f889abeba1060856af`, `aeeddfcfc973fe3f549fc7278e949da109db9d6fab38e28fa21b7441ee8d7c5b`, and `69b8ef4169f5268c3213fd53f56ec8cb12c1463a3d1d65b76b51b09e35f79b80`, respectively.
PuffinApp's Render and Execute methods begin at `0x2309d8` and `0x230ac4`.
Its APLTPublisher Render and Execute methods call a shared helper with event enum `1`, the event name (`RenderAPLTDocument` or `ExecuteAPLTCommands`), and the JSON bytes as a character vector.
The helper serializes two ordered parameters: the event-name string followed by the character-vector payload.
The generic receiver in `libPuffinUtils.so` consumes the first string, checks the registered publisher and event-name subscription, then passes the remaining character-vector payload to the handler.
This matches the single character-vector argument consumed by the `displayd` handlers.
The event listener's category and event identifiers are `0xfa` and `1` for this published-event path.
The API is a published AIPC event rather than a directly addressed `com.amazon.displayd` request.
PuffinApp also emits LIPC events with a character-array parameter from both APLTPublisher methods, but their relationship to the AIPC path has not been established.
PuffinApp's helper returns the publish status, but the APLTPublisher call sites ignore it and no application-level render or command-completion acknowledgement was found.
The `demo_cx` binary embeds a render document with APLT version `1.0`, the literal token `DEMO`, a centered marquee `Text` item, and `settings.idleTimeout` set to `120000`.
This is a static stock sample; a separate live probe below confirms the timeout cleanup path for one document but does not establish token allocation or all cleanup behavior.
The receiver stores the successful render token at manager member `+0x34`; its Execute handler rejects a token that does not match that value and requires the active context at member `+0x2c`.
`libAPLT.so` advertises runtime APLT version `1.0`, but its directive cancellation handler is a no-op and does not establish display cleanup.
PuffinApp obtains its AIPC wrapper as `com.amazon.puffin`; `libPuffinUtils.so` maps that name to module ID `0x401` and registers the publisher with `aceEventMgr_registerPublisherEx`.
This identifies the stock publisher identity, but does not establish that Hassmic can register or safely reuse it.
The DisplayD session-status callback at `0x30f00` recognizes terminal `CANCELLED` and `COMPLETED` states (enum values 4 and 5) and clears its session pointers at `+0x60/+0x64` when the session is terminal.
That callback does not clear the active render context at `+0x2c` or token at `+0x34`; the inspected APL manager initializes those fields to null/zero and replaces them on a new render, but no other clear path was found in that manager region.
DisplayD's idle-timeout path at `0x30c9a` converts steady-clock elapsed nanoseconds to milliseconds, compares that value with the idle budget at `+0x50`, and invokes display-helper virtual slot `+0x14` at `0x30d2a` when the budget expires.
Activity can reset the context timestamp, so this is an activity-sensitive idle timeout rather than evidence of a hard maximum presentation duration.
The helper's vtable slot `+0x14` resolves to `0x46588`; it calls `clearDisplay` for the matching session, cancels scheduled work, and asks the focus manager to yield to the next highest-priority session.
The focus manager marks the active session `COMPLETED` (state 5) before arbitrating the next session; nonactive handling can mark a session `CANCELLED` (state 4).
This establishes that timeout and preemption release display focus, but not that they blank the matrix when no successor exists.
After the session pointer at manager `+0x60` is cleared, matching-token Execute still reaches the retained context's engine and invokes command execution without checking that session pointer.
The frame-update path separately rejects a null session and ignores the APLT frame update, so engine command acceptance does not prove visible rendering after completion.
Generic session arbitration at `0x43f50` marks a nonqueueable active session `CANCELLED` before admitting another; the session pointer is released while APL context/token state remains, but the visible result of preemption is unknown.
The live native APLT probe below confirms the published-event framing, AW21036 frame-buffer change, and idle-timeout release for one simple text document under the stock publisher identity.
Independent Hassmic publisher registration and authorization, token invalidation, preemption cleanup, acknowledgement and retry semantics, and an explicit blank or release operation remain unknown.

### Live native APLT render probe (2026-12-19)

The direct ARM probe called `AipcWrapper::initServer(0)`, added the `RenderAPLTDocument` event name as a string and the JSON document with `addCharVectorParam`, then sent the event with published-event enum value `1`.
The self-check confirmed the serialized event-name parameter followed by a character-vector parameter encoded as `02 00`, a little-endian 32-bit length, and the document bytes.
The JSON used a unique `ThirdPartySdkSpeechlet#TID#...` presentation token, APLT version `1.0`, a centered marquee `Text` item containing `HASSMIC IPC`, `msPerCharacter: 500`, and `settings.idleTimeout: 5000`.
DisplayD logged receipt, created priority-5 APLT session 10, made it active over priority-0 `TimeDisplayService` session 0, and cleared the APLT session about 5.9 seconds after the request.
All three AW21036 frame buffers differed during the render and matched their baseline bytes exactly after timeout, while DisplayD logged the clock session becoming active again.
The accepted publish returned `queue_status=1`; DisplayD's receipt log provides the separate evidence that the event reached its receiver.
The test ran with Puffin stopped, DisplayD PID 1964, SELinux Enforcing, and `MainVolume=20`, but it registered as `com.amazon.puffin` under the root ADB shell rather than testing the Hassmic SELinux domain.
The probe emitted a nonfatal `ScheduledConditionVariable::wait_for - Invalid duration received` warning during each render, including with the stock marquee pacing fields present; its cause is unknown.
The [initial direct capture](../../../research/capability-evaluations/display-aplt-native-probe-20261219T132928Z/) used a 283-byte document without explicit marquee pacing fields and confirmed exact post-timeout frame restoration.
The [first pacing-field repeat](../../../research/capability-evaluations/display-aplt-native-probe-20261219T134002Z/) shows the warning and a successful render, but its before and after frames crossed a displayed minute.
The [same-minute validation capture](../../../research/capability-evaluations/display-aplt-native-probe-validation-20261219T134342Z/) confirms the active frame change and exact post-timeout frame restoration.
This validates a bounded APLT text request and timeout path, but the matrix glyphs were not visually inspected by an operator.
Symbol rendering, non-empty APLT commands, a separate Hassmic publisher, and behavior under competing higher-priority sessions remain untested.

### APLT render from the Hassmic runtime identity (2026-12-19)

The `aplt-smoke-hassmic` host mode launched the same APLT event through the existing `runas` helper as the configured Puffin UID and supplementary groups with strict context selection `u:r:hassmic:s0`.
Puffin remained stopped, and DisplayD received the event, activated priority-5 session 12 over the clock, then completed the session after the five-second idle timeout.
The same-minute capture shows all three AW21036 frame buffers change during the render and match their baseline bytes after timeout; the temporary probe and runas binaries were removed afterward.
The live Magisk policy reports `permissive hassmic` even though global SELinux is Enforcing, so this run proves that the Hassmic runtime identity can exercise the path in the current evaluation image but does not prove enforcing-domain authorization.
The AIPC publisher still registers as `com.amazon.puffin` and module `0x401`, so a distinct Hassmic publisher identity is not tested.
The [first Hassmic-context capture](../../../research/capability-evaluations/display-aplt-hassmic-domain-20261219T135159Z/) crossed a displayed minute and is retained as a preliminary run.
The [same-minute validation capture](../../../research/capability-evaluations/display-aplt-hassmic-domain-validation-20261219T135306Z/) records the exact post-timeout frame restoration.

### Direct ExecuteAPLTCommands no-op and token guard (2026-12-19)

The `aplt-execute-smoke` mode sent a valid `RenderAPLTDocument` with a seven-second idle timeout, then sent `ExecuteAPLTCommands` with the active token and an empty `commands` array, followed by an empty array with a mismatched token.
The direct wrapper self-check confirmed character-vector payload sizes of 333 bytes for the render, 126 bytes for the matching execute, and 135 bytes for the mismatch control.
DisplayD logged the render and both execute events, created active priority-5 session 14, and emitted no error for the matching empty command array.
For the mismatched token, DisplayD logged the active token and ignored the request, confirming that execute commands are tied to the current render token.
All three AW21036 frame buffers changed during the render and returned byte-for-byte to baseline after the idle timeout as `TimeDisplayService` regained focus.
The session completed about 7.9 seconds after the initial render request; this run does not isolate whether the accepted execute event refreshed the seven-second idle timer.
The first attempt's [capture](../../../research/capability-evaluations/display-aplt-execute-smoke-20261219T140330Z/) records a malformed render JSON payload that DisplayD rejected with parse error code 6 before the source was corrected.
An intermediate corrected-payload [repeat](../../../research/capability-evaluations/display-aplt-execute-smoke-validation-20261219T140450Z/) confirms all three wrapper publishes and token-mismatch rejection, but its frame comparison crossed a displayed minute and its retained log excerpt is partial.
The [verified same-minute capture](../../../research/capability-evaluations/display-aplt-execute-smoke-verified-20261219T140623Z/) preserves the exact payloads, receiver log excerpt, and frame data.
In isolation, this capture verifies the event envelope, active-token guard, empty-array handling, and session cleanup; the later SetValue probe below tests a non-empty command.
The nonfatal `ScheduledConditionVariable::wait_for - Invalid duration received` warning also appeared during this render.

### Direct SetValue text update (2026-12-19)

The `aplt-setvalue-smoke` mode rendered an APLT 1.0 `Text` item with `id: probeText`, centered text `BEFORE`, and a 12-second idle timeout.
After three seconds it sent `ExecuteAPLTCommands` with the active token and one command: `{"type":"SetValue","componentId":"probeText","property":"text","value":"AFTER"}`.
The render and command character vectors were 305 and 206 bytes, respectively; both publishes returned `queue_status=1`.
DisplayD logged the render, activated priority-5 session 15, and received the matching Execute event without a command error.
Frame sample 7 was captured after render and before Execute, while sample 9 was captured after Execute; all three AW21036 frame channels differed between those samples.
The display-session log establishes temporal delivery and a resulting frame update, but the operator did not visually inspect the glyphs or independently decode the captured frame as the literal word `AFTER`.
The pinned `displayd` contains APL Core `CommandFactory::inflate` at `0x11a7b8`, `Sequencer::executeCommands` at `0x11a274`, `componentId` at `0x11a898`, `SetValueCommand` RTTI at `0x11cfc0`, and command-validation errors for an invalid type and missing required properties.
The same string table names `Sequential`, `SendEvent`, `SpeakItem`, `SpeakList`, `ScrollToIndex`, `ScrollToComponent`, and `SetPage`; RTTI-only classes such as `ParallelCommand`, `ScrollCommand`, and `SetValueCommand` do not by themselves prove their public JSON type names.
The live frame change supports this tested `SetValue` shape for updating a `Text.text` property; the broader [APLT SetValue specification](https://developer.amazon.com/en-GB/docs/alexa/alexa-presentation-language/standard-commands-aplt.html) lists the same command fields.
The Execute event arrived about three seconds after render, but the session yielded about 12.95 seconds after render, consistent with the original 12-second idle timeout and showing no observable timeout refresh from this command.
After timeout, DisplayD logged the clock session becoming active; AW21036 frame channels 0 and 1 matched their pre-test values while channel 2 differed for an unknown reason.
The AIPC `displayState` preflight read returned status 0 while Puffin was stopped, although the baseline frames showed the clock active.
The [capture](../../../research/capability-evaluations/display-aplt-setvalue-20261219T142547Z/) preserves the exact payloads, sampled frames, status, and time-scoped receiver log.
The nonfatal `ScheduledConditionVariable::wait_for - Invalid duration received` warning recurred during the render.

### A-to-B glyph delta confirmation (2026-12-19)

The `aplt-setvalue-glyph-smoke` mode rendered the centered glyph `A`, then sent the same matching-token `SetValue` command to replace it with `B` while sampling the three AW21036 frame files every 400 ms.
DisplayD logged `RenderAPLTDocument` and created active priority-5 session 16 at epoch 1797692149.254, then logged receipt of `ExecuteAPLTCommands` at 1797692152.250.
Frame samples 2–5 were stable for `A`; samples 6–17 were stable for `B`, and the transition changed exactly five channels in `frame_1`, with three changing from 0 to `0x2a` and two changing from `0x2a` to 0.
The stock glyph map gives `A` 12 lit positions and `B` 13, with three positions added and two removed, matching the observed channel-change counts and supporting the `SetValue` text update beyond a generic frame change.
The physical channel ordering has not been recovered, so this is not a pixel-by-pixel decode of the displayed `B` glyph.
The session completed at epoch 1797692160.149, about 10.9 seconds after render and 7.9 seconds after Execute, consistent with the 10-second idle timeout not being refreshed by the command.
After timeout, frame channels 0 and 1 matched the initial clock sample and channel 2 differed; the difference was not isolated from clock/frame timing.
The [capture](../../../research/capability-evaluations/display-aplt-setvalue-glyph-20261219T145548Z/) contains the sampled frames, event log, payloads, status, and frame comparison.

### Native time display path recovered (2026-11-30)

The pinned `displayd` contains a native `TimeDisplayService` that reads local time itself and schedules its next frame update at a one-second interval.
`DisplayPriorityConfig.json` puts `TimeDisplay` below overlays, so the native clock can continue as the background display while higher-priority stock content appears.
This is the preferred first display feature; it does not need Hassmic to draw glyphs or publish APL-T documents.

`TimeDisplayService` starts only after it has received both a time-updated notification and a valid time zone.
Its constructor starts with timezone `NONE`, 12-hour time format, and both readiness flags false.
The time-format value is not an additional readiness gate.
The time-update handler marks the time ready and starts the service; the time zone handler rejects empty, `NONE`, and `uninitialized`, calls `setenv("TZ", zone, 1)`, marks the zone ready, and starts the service.
On its registration-dependent first-zone path it delays startup by five seconds.
Once active, it refreshes the clock once per second.
The time-update handler sets its readiness byte at `displayd:0x51c00`; the timezone handler sets its readiness byte at `0x51d90` after applying `TZ` at `0x51d28`.
The common start gate at `0x50f7c` checks both readiness bytes, and either event order satisfies that gate.
The first-zone registration path can defer startup by 5000 ms, so sending the time event last does not guarantee immediate rendering.

| Input | Receiver contract | Source identity and behavior |
|---|---|---|
| Time updated | LIPC event `new_time`, no payload | Subscribed from `com.lab126.sntp`; startup readiness reads `com.lab126.sntp:last_update` and treats any successful value other than the binary's literal `UKNOWN` as ready. |
| Time zone changed | AIPC event `TimezoneChanged`, one string | DisplayD subscribes to this and the other stock events from publisher `com.amazon.puffin`; the zone is applied to DisplayD's own process with `setenv("TZ", ...)`. |
| Time format changed | AIPC event `TimeFormatChanged`, one string | Accepted literals are `12_HOURS` and `24_HOURS`; the constructor default is `12_HOURS`. |
| Display state changed | AIPC event `displayStateChanged`, one integer converted to boolean | This updates display/brightness state separately from the clock's time and time-zone readiness flags. |

The DisplayD startup routine also reads `displayState`, `adaptiveBrightnessState`, `TimeFormat`, and `Timezone` through AIPC service UUID `0x80`, then reads the SNTP LIPC property.
Successful startup reads are delivered independently, so a missing property does not stop the remaining initialization reads.
The binary also has an internal `displayTime(bool)` facade method at `0x48bf8` that starts or stops `TimeDisplayService` through virtual slots `+0x1c` and `+0x20`.
This is separate from `setDisplayState(bool)` at `0x48e2c`, which controls the physical screen gate through `setScreenPower`.
The `displayStateChanged` handler calls `setDisplayState` only; no clock-only event or IPC-receiver call to `displayTime(bool)` was found, so the stock entry point for stopping only the clock remains unknown.
The stock `PuffinApp` creates `DisplayPowerManager` from `libDisplayPowerChange.so`, whose strings identify the `Alexa.Display.Power` interface and `SetDisplayPower` directive.
Its `DisplaySettingsChangeObserver` callback maps the `DisplayPower` setting enum `0`/`1` to the same integer, updates the `displayState` LIPC and AIPC properties, and emits `displayStateChanged` through both transports.
This stock setting therefore drives the global DisplayD screen gate described below; the callback does not call the separate internal `displayTime(bool)` method.
No external clock-only route has been found, so the stock behavior that shows volume with DisplayPower disabled must involve another transient wake or clock-suppression path that remains unidentified.
Static review of PuffinApp's `SpeakerSettingsPublisher` volume callback at `0x23d904` shows it validates the reported level, serializes `SpeakerVolumeSet`, and sends that event through AIPC; the callback does not update `displayState`, emit `displayStateChanged`, or call a DisplayD clock/screen-power method.
The `InteractionManager` Volume Up/Down wrappers at `0x18c442` and `0x18c456` dispatch to `VolumeInteractionHandler` at `0x227480` and `0x227c40`, which share the volume adjustment helper at `0x2274e8`.
The traced Up closure at `0x228818` and Down closure at `0x228930` change SpeakerManager settings and request observer/cloud notification; the third wrapper at `0x18c46a` dispatches a mute closure at `0x228ba8`, and these traced paths contain no display-state, screen-power, or clock-service operation.
The physical-input observer's binding to these wrappers and the concrete SpeakerManager observer fanout are not yet established, so this narrows the stock path but does not fully exclude another transient display operation elsewhere.
Neither `DisplayConfig.json` nor `DisplayPriorityConfig.json` has a clock-enabled setting; the latter places the native clock below transient content such as the volume overlay.
The `TimezoneChanged`, `TimeFormatChanged`, and `displayStateChanged` event subscriptions are specifically registered for `com.amazon.puffin`.
Publishing the same event names under an unrelated Hassmic identity is not established to reach DisplayD.
The LIPC time notification is specifically subscribed from `com.lab126.sntp`.
The time event handler consumes no payload; the timezone and format handlers each consume one string, and no exact-one-argument check was found.
The format handler accepts `12_HOURS` and `24_HOURS`; a missing format property leaves the constructor's `12_HOURS` fallback, and format is not a readiness gate.
The live `TimeFormatChanged("24_HOURS")` event was accepted at 19:53:29 on 2026-11-30, and the next frame log rendered `19:53`; the user confirmed the physical clock changed to 24-hour format immediately.
That format test does not isolate screen wake behavior; the separate `displayStateChanged` tests below establish the screen on/off control.
Startup time readiness reads `com.lab126.sntp:last_update` and accepts any successful value except the literal `UKNOWN`.
Startup timezone and format reads use AIPC service UUID `0x80`, while `displayState` and `adaptiveBrightnessState` are read independently.
The LIPC subscription for `new_time` is at `0x4a726`, and event-name dispatch is at `0x4c190`.
The AIPC timezone path dispatches at `0x4c2c8` to handler `0x4ccac`, which calls `getStringParam` at `0x4ccee`.
The format path dispatches at `0x4c298` to handler `0x4c914`, which calls `getStringParam` at `0x4c932`.
Startup property checks are `deviceHasUpdatedTime` at `0x4b8b4`, `deviceHasUpdatedTimezone` at `0x4ba4c`, `deviceHasUpdatedDisplayState` at `0x4bb80`, and `deviceHasUpdatedTimeformat` at `0x4bd90`.

The stock `aipc-send-event` cannot publish these events under Puffin's identity because its source string is fixed as `com.util.aipcSendEvent` and it has no source override.
`libPuffinUtils.so` maps `com.amazon.puffin` to service UUID `0x80` and EventMgr module `0x401`, while the stock utility maps to UUID `0xfd` and module `0x405`.
The utility serializes the event name first and then its user-supplied string argument, and publishes EventMgr event type `250`.
It attempts to set GID `2901` and UID `1000` before using AIPC, but ignores failures from those calls.
The one-off helper builds a separate copy with only that fixed identity string changed to `com.amazon.puffin`; it never patches the firmware binary.
It invokes that copy from the root ADB shell so the utility can perform its intended credential drop, then uses the existing Hassmic `runas` for the LIPC sender.
The helper refuses to claim Puffin's identity while `puffin` or `PuffinApp` is running, and refuses a `new_time` send while `sntpd` may own `com.lab126.sntp`.
The one-off Puffin-identity sender has now published `TimezoneChanged`, `TimeFormatChanged`, `displayStateChanged`, and `SpeakerVolumeSet` successfully, and DisplayD logs confirm receipt.
The current sender creates events only; it does not register the persistent Puffin AIPC properties that DisplayD reads after a restart.
`lipc-send-event` accepts a source argument and creates that named LIPC source, so the `com.lab126.sntp` invocation can still fail if the daemon already owns it.
The running `sntpd` itself exposes write-only string property `set_time`, alongside read-only `last_update` and `ntp_servers`.
Its `set_time` callback searches for literal `Date: ` and parses the remainder with `curl_getdate`; this offers a way to reuse the daemon's existing publisher without claiming its LIPC identity.
On an accepted future/current date it sets the system clock, updates `persist.sys.saved_time` and `last_update`, and publishes `new_time` from its existing `com.lab126.sntp` source with a ctime string payload.
DisplayD ignores that payload, and the `set_time` property can silently skip an older date or a daemon already marked NTP-synced.
A controlled runtime test on 2026-11-30 sent `Date: Mon, 30 Nov 2026 16:29:44 GMT` through `lipc-set-prop -s com.lab126.sntp set_time` while `sntpd` remained running.
The call returned success, `persist.sys.saved_time` became `1796056184`, and the system clock followed that value.
The device log confirms `sntpd` sent `new_time` from `com.lab126.sntp` and `displayd` received the event.
DisplayD then logged that its time or timezone readiness was still missing and that it was not displaying anything; `persist.sys.timezone` remained empty, so this test did not establish visible clock output.
The staged HA sample was older than the helper's 600-second guard, so the test projected it using same-boot uptime after the sample timestamp and boot uptime matched the current boot; this does not validate the helper's stale-sample path.
An initial malformed attempt failed with `lipcErrUnknown` because Android Toybox `date -u @<epoch>` sets the system clock rather than formatting a date; it advanced the system clock but did not write the RTC or timezone.
Future code must format the HTTP `Date:` value off-device or with a formatting-only date invocation, and must verify event delivery rather than relying on `lipc-set-prop` status alone.
Reading `last_update` while it is `UKNOWN` can signal sntpd's network-time acquisition path when the network manager reports connected, so the helper's status action deliberately avoids that property.

A second one-off test set `persist.sys.timezone=Europe/Berlin` and published AIPC `TimezoneChanged` with string `Europe/Berlin` from `com.amazon.puffin`.
The event was received, DisplayD applied the zone to its own process, and `TimeDisplayService` became active and scheduled frames.
The device's local `date` output was 17:39 CET while UTC was 16:39, and DisplayD's `Display Time: -15:39` log represents 5:39 in its default 12-hour mode.
Static inspection shows the `-1` hour-tens value means “omit this digit”; the renderer skips that glyph, while the logger still prints the sentinel before the hour ones digit.
The physical matrix was not observed during this timezone-only test; later isolated screen-state tests below confirmed visible clock output.
The runtime AIPC notification's survival across a DisplayD restart remains unverified.

### Stock timezone source in the pinned OTA (2026-11-30)

The Cheesecake rootfs is a headless native image with no `/system/framework`, `app_process`, or Android Settings APK, so the usual Android `AlarmManagerService` path is not present in the examined OTA.
`init.puffin.rc:17–19` explicitly clears `persist.sys.timezone` on every boot, and the matching Cannoli 8349 init file is byte-identical.
`init.project.rc:9` declares PuffinApp with `AlexaClientSDKConfig.json`; that config points native device settings at `/data/avs/resources/deviceSettingsDatabase.db` and sets `defaultTimezone` to `NONE`.
`libAVSSystem.so` contains Alexa's native `System.SetTimeZone` directive handler, which accepts a JSON string field named `timeZone` and updates the associated SDK setting.
The OTA does not reveal which account, location, or backend rule chooses the value returned in that directive.
Puffin registers string property `Timezone` over both LIPC and AIPC with initial value `uninitialized`, then its `onTimezoneSettingChange` observer updates both properties when the SDK setting changes.
Those property updates emit `TimezoneChanged` over both transports; the AIPC `Timezone` property and event are the sources DisplayD reads and subscribes to under `com.amazon.puffin`.
The traced Puffin observer and property wrappers do not set `persist.sys.timezone`, and no stock writer of that property was found beyond init's boot-time clear.
The stock DisplayD timezone therefore comes from Puffin's native Alexa setting through AIPC, independently of Android's global timezone property.
`sntpd` and `sntp_time_update.sh` restore epoch time from `persist.sys.saved_time` and do not select a timezone; `tzdatacheck` only maintains timezone database files.
Cannoli 8349's `libAVSSystem.so` is byte-identical to Cheesecake's, so the same timezone directive and setting fanout is expected there.
In the Hassmic debug image Puffin is stopped, so the successful one-off AIPC event does not provide the persistent `Timezone` property that DisplayD can query after a restart.

### Screen-state control and physical clock output (2026-11-30)

Time and timezone readiness starts `TimeDisplayService`, but DisplayD also has a separate screen-on byte that initializes to false.
`displayFrameLocked` checks that byte and returns success without calling the display HAL while the screen is off, so an active clock session alone does not prove that frames reach the matrix.
The AIPC `displayStateChanged` handler consumes one integer from `com.amazon.puffin`, converts nonzero to true, and calls `setDisplayState`, which then calls `setScreenPower`.
Turning the screen on sets the internal byte and replays saved frames; turning it off clears the display and resets the byte.
The replay list is the display helper's per-group cache of the last successfully written HAL frames, with one cached frame for the matrix group; it is not a priority-ordered list of active sessions.
`displayFrameLocked` checks the screen gate before its HAL write and updates this cache only after a successful HAL write, so rendering a volume frame while gated off does not replace the replay cache.
On the running Hassmic image, Puffin was stopped and the panel was physically dark after time and timezone readiness had started the clock session.
A one-off `displayStateChanged=1` event published as `com.amazon.puffin` completed, and DisplayD received it.
The clock session transitioned from QUEUE to ACTIVE, replayed its saved frame, and the user confirmed that the physical clock became visible.
The live AIPC snapshot showed `displayBrightness=0`, `userBrightness=50`, `userAdaptiveBrightnessState=1`, and `brightnessSlider=50`; the three sysfs brightness values read `1` with maximum `255`.
The `displayBrightness=0` value alone did not indicate a dark panel, as the user saw the clock while this property was zero.
A later `displayStateChanged=0` event was received, and all three AW21036 frame files returned zero-filled frames after the asynchronous clear completed; the user confirmed that the display faded out.
No matrix sysfs writes were made during these tests.
The traced screen-power path changes DisplayD's internal screen gate and clears/replays frames; it does not toggle a separate GPIO or sysfs enable.
The events are runtime-only, and screen-state restoration after a DisplayD restart remains untested.

### Screen-gate readback surfaces (2026-12-19)

Read-only AIPC enumeration of `com.amazon.displayd` returned `brightnessSlider`, `displayBrightness`, `userAdaptiveBrightnessState`, `userBrightness`, `displayType`, and `i18nConfigPath`; LIPC enumeration returned only `displayType` and `i18nConfigPath`.
Neither DisplayD surface exposed `displayState`, a screen-enabled boolean, or another gate getter.
The live AIPC sample reported `displayBrightness=0` while the AW21036 frame files contained nonzero clock-like frames, consistent with earlier operator-confirmed observations that `displayBrightness` is not the screen gate.
DisplayD startup reads the separate Puffin `displayState` property through service UUID `0x80`, while the inbound `displayStateChanged` event controls DisplayD's internal gate without a documented state response.
The Puffin property was unavailable during the focused enumeration because Puffin was stopped, and a fresh filtered read timed out; this does not make the DisplayD gate unknowable when Puffin is running, but it confirms there is no readback from DisplayD itself in the tested interfaces.
An orchestrator should treat an accepted event as a requested state change rather than an acknowledged final state, and keep actual state unknown when Puffin's property or another validated observer is unavailable.
The [readback capture](../../../research/capability-evaluations/displayd-gate-readback-20261219/analysis.md) records the firmware hash, exact live property surfaces, and query limits.

### Hassmic-domain screen-gate transition (2026-12-19)

With `displayState=1`, Puffin stopped, and DisplayD PID 1964 left running, the numeric `AipcWrapper` probe ran as UID/GID 5100/2901 in `u:r:hassmic:s0` and published `displayStateChanged=0` followed by `displayStateChanged=1` through service UUID 128 and module `0x401`.
Both `initServer(0)` and `sendEvent` returned `1`, and DisplayD logged receipt and handler execution for both events.
After the `0` event, all three AW21036 frame files were zero-filled; after the `1` event, the saved frame bytes matched the pre-test clock frame exactly.
Puffin restarted as PID 13606, DisplayD remained PID 1964, `displayState` read back as `1`, and `MainVolume` remained `20`.
The probe ran while global SELinux was Enforcing but the active policy marked `hassmic` permissive, so this confirms the target UID, groups, and domain path only under permissive-domain policy.
No matrix sysfs writes or policy changes were made, and the complete output is retained in the [screen-gate capture](../../../research/capability-evaluations/display-gate-hassmic-20261219T114130Z/).

### Hassmic clock readiness after restart (2026-12-20)

The manual Cheesecake launcher at `/data/local/hassmic/run.sh` did not start the full root `main.sh`, so Hassmic's staged `state/clock` and `state/timezone` files were not consumed on that path.
The launcher now starts `main.sh clock` as a root sidecar, reusing the existing freshness checks, system clock and RTC setter, and timezone setter without starting the firewall, Wi-Fi, or stock-service managers.
After setting a fresh HA time, the helper asks the already-running `com.lab126.sntp` service to process its `set_time` property so SNTPD remains the source of DisplayD's `new_time` notification.
Hassmic now publishes AIPC `TimezoneChanged` through its existing Puffin-identity wrapper when a valid zone arrives and before it turns the display gate on.
This event matters because `persist.sys.timezone` alone does not satisfy DisplayD's timezone readiness gate.

On the live device, the first staged clock sample was older than the existing ten-minute guard and was rejected.
The sidecar consumed the staged `Europe/Berlin` zone and set `persist.sys.timezone` to that value.
DisplayD logged receipt of `TimezoneChanged`, queued `TimeDisplayService` session 8, made it active, and rendered `14:22` followed by `14:23` frames.
This confirms the Hassmic timezone event plus the already-ready SNTP time state restores the native clock after a Hassmic restart.
The fresh HA clock handoff and SNTPD `set_time` event were not observed in this run, so the helper's fresh-sample path still needs runtime confirmation.

Restarting DisplayD reloads `/system/etc/LEDSegmentConfig.json` when the path already resolves to the intended map; use `adb shell setprop ctl.restart displayd` from the root ADB shell.
After pushing a replacement over the staged overlay file, stop DisplayD, wait for it to exit, unmount the target, relabel the staged file as `u:object_r:system_file:s0`, bind-mount it over `/system/etc/LEDSegmentConfig.json`, and start DisplayD, because the old bind mount stays attached to the replaced inode.
No in-process reload signal was found in the inspected 8349 init declaration or binary strings, so the verified reload path is an init-managed service restart.
If DisplayD restarts while Hassmic remains up, the clock timezone is resent on the next display-on command or the next valid HA timezone update.

### Native volume overlay event (2026-11-30)

Static strings identify `SpeakerVolumeSet`, `handleVolumeSetEvent`, `VolumeDisplayValidator`, and the source labels `LOCAL_API` and `DIRECTIVE`.
A controlled event sent as the Puffin identity with integer level `20` followed by string source `LOCAL_API` was accepted by DisplayD.
The log recorded `Volume changed to 20`, validated display value `2`, and requested focus at priority 6 for a non-queueable settings display session.
The user confirmed that the matrix showed `2` for about three seconds before the clock resumed.
The event was also sent while the screen-state gate was off; DisplayD created the volume session, but the panel stayed dark and the AW21036 frame files remained zero-filled.
This proves that `SpeakerVolumeSet` does not itself wake the screen, but the test did not turn the gate on afterward.
`setScreenPower(1)` replays the last successful per-display HAL frame, not necessarily the volume session's current frame.
Because an off-screen volume frame does not update that replay cache, sending `SpeakerVolumeSet` before waking the panel is not established to suppress a cached clock frame or show the overlay immediately.
`LOCAL_API` was tested; `DIRECTIVE` was found in the binary but has not been exercised.
The tested sequence was `displayStateChanged=1`, `SpeakerVolumeSet -i 20 -s LOCAL_API`, then `displayStateChanged=0`; it produced clock, volume `2`, clock, and fade-out.
That ordering explicitly replayed the clock before the volume event and therefore does not establish how stock behaves when the clock is disabled.
The stock-only volume appearance reported by the user requires more than the tested screen-gate behavior; the likely `Alexa.Display.Power` setting path, any clock-session suppression, and the ordering of volume and screen-state changes remain unresolved.
The test issued a DisplayD event only; it did not write matrix sysfs or call a Mixer volume setter.

### Physical volume-button comparison (2026-11-30)

With the DisplayD screen gate on and the clock visible, the user pressed Volume Up once while `MainVolume` was 20.
`MainVolume` changed to 30, the clock stayed visible, and the focused DisplayD log capture showed no `SpeakerVolumeSet` event.
A follow-up `SpeakerVolumeSet` event with integer level `30` and source `LOCAL_API`, sent as `com.amazon.puffin` while Puffin remained stopped, was received and validated as display value `3`.
The user saw `3` briefly and then the clock returned, proving DisplayD's volume overlay still works without the Puffin process when an authorized publisher supplies the event.
The display was turned off, `MainVolume` was restored to 20 with one Volume Down press, all matrix frame files were cleared, and the temporary sender was removed.
This isolates the current Hassmic button-volume gap to the missing DisplayD notification; it does not establish the OEM event sequence when its `DisplayPower` setting is disabled.

### Companion settings and physical volume with the screen gate off (2026-12-14)

The completed Stage 2 capture used the rooted stock-service diagnostic image with PuffinApp running and attached to existing `aipc_thread` and `aipc_thread_q` workers in PuffinApp and DisplayD.
During the companion-app adaptive-brightness change, the trace showed PuffinApp sending `com.amazon.puffin.setAdaptiveBrightnessState` and `com.amazon.puffin.setUserBrightness` requests to DisplayD.
DisplayD then wrote `persist.brightness.cache.manual=80`; restoring adaptive mode wrote `persist.brightness.cache.auto=50`, and the watcher recorded `brightnessSliderChanged 80` and later `brightnessSliderChanged 50`.
The calls match `UserRequest::SET_ADAPTIVE_BRIGHTNESS_STATE` and `SET_USER_BRIGHTNESS` from `libBrightnessControllerInterface.so`.
The captured request does not recover the complete serialized field/cause schema, valid state/cause enumerations, acknowledgement contract, or behavior across DisplayD restarts.
The operator reported a significant brightness change around the adaptive-mode toggle and attributed it to ambient light, so this run does not establish a brightness curve or causal direction.

With the display disabled, one physical Volume Up press changed `MainVolume` to 40 and emitted `SpeakerVolumeSet 40 LOCAL_API`; the focused trace confirms that a DisplayD worker received the event.
The volume-step animation and earcon ran, the ring indicated the volume change, and the user confirmed that the matrix remained dark.
This differs from the 2026-11-30 Hassmic debug-image test where Puffin was stopped and no `SpeakerVolumeSet` was observed, so the stock-runtime and Puffin-disabled paths must remain separate observations.
The capture confirms that DisplayD receives the stock volume event while the screen gate is off, but does not show the matrix waking for that event.
The follow-up Stage 2 run compared the enabled and disabled screen gates at the same `MainVolume` starting level and confirmed that Puffin's stock event path produces the temporary numeral only when the gate is on.

The companion-app clock-format changes emitted `TimeFormatChanged 12_HOURS` and `TimeFormatChanged 24_HOURS`; DisplayD's event handler logged both values and the user observed the format update immediately.

The raw captures and operator observations are in the [Stage 2 run](../../../research/capability-evaluations/stage2/guided-cheesecake-20261214T170215.258651Z/steps.jsonl), including the [adaptive-brightness trace](../../../research/capability-evaluations/stage2/guided-cheesecake-20261214T170215.258651Z/adaptive_brightness-1797267770218499872.strace), [display-off volume trace](../../../research/capability-evaluations/stage2/guided-cheesecake-20261214T170215.258651Z/display_off_volume-1797272104911934325.strace), [clock-format trace](../../../research/capability-evaluations/stage2/guided-cheesecake-20261214T170215.258651Z/clock_format-1797272903756685870.strace), and [watcher log](../../../research/capability-evaluations/stage2/guided-cheesecake-20261214T170215.258651Z/watcher-console-3.log).

### Stage 2 display-on comparison and brightness overlay (2026-12-14)

The follow-up Stage 2 run repeated the physical volume check with the display enabled and recorded before/after settings for both gate states.
The display-off before snapshot had `Alexa.Display.Power=OFF`, Puffin `displayState=0`, `MainVolume=40` from `audio_manager_get_prop`, and the AIPC `SpeakerVolume` property at 44.
The Volume Up press changed `MainVolume` to 43 and published `SpeakerVolumeSet 43 LOCAL_API`.
DisplayD received the event, mapped level 43 to display value 5, requested a priority-6 settings session, and transitioned that session to ACTIVE even though the screen gate prevented visible matrix output.
The user observed ring feedback without a volume numeral while the screen was off.
The display-on before snapshot had `Alexa.Display.Power=ON`, `displayState=1`, `MainVolume=40`, and the AIPC `SpeakerVolume` property at 40.
The same Volume Up press again changed `MainVolume` to 43 and followed the same event, validation, and priority-6 session path.
The user observed the ring indication, the volume numeral, then the clock and a fade-out.
No screen-state change occurred during either focused button action, so the differing physical result is consistent with the already-set screen gate rather than a different `SpeakerVolumeSet` payload or an extra wake event.
The identical `MainVolume` baselines and `SpeakerVolumeSet` payloads make this a controlled screen-gate comparison.
The differing AIPC `SpeakerVolume` snapshot values show that this property should not be used as a substitute for the audio manager's `MainVolume` reading without further validation.

The adaptive-brightness trace also recovered the internal `BrightnessValueDisplayRequester::onBrightnessSliderValueChanged` path.
After the brightness request, DisplayD requested a priority-7 non-queueable session and logged “Displaying brightness value: 8” for slider value 80; the session completed after about three seconds and the clock resumed.
During restoration, slider value 50 produced displayed value 5 in session 39 with the same priority and approximate duration.
Only the 80-to-8 and 50-to-5 pairs were observed, so the general conversion rule is not established.

### Brightness feedback caller trace and cause probe (2026-12-20)

The focused Stage 2 AIPC trace places PuffinApp (PID 1139 in that capture) on the stock side of the brightness path.
During the companion app's adaptive-mode change, PuffinApp sent `com.amazon.puffin.setAdaptiveBrightnessState` to DisplayD, after which DisplayD requested the priority-7 brightness session and logged value 8.
DisplayD then published `brightnessSliderChanged 80` before PuffinApp sent `com.amazon.puffin.setUserBrightness` with brightness 80 and cause 2 (`LOCAL`).
That ordering means the captured brightness overlay follows the adaptive-state request and is not evidence that the later local brightness setter creates the overlay by itself.

Static inspection of the retained 8349 files places the companion-setting work in Puffin's Alexa capability agents: `PuffinApp` imports `DisplayBrightnessManager` and `AdaptiveBrightnessManager` from `libDisplayBrightnessChange.so` and `libAdaptiveBrightnessChange.so`, and contains callbacks named `onDisplayBrightnessSettingChanged` and `onAdaptiveBrightnessSettingChanged`.
`PuffinApp` also links `libBrightnessControllerInterface.so`, whose native manager exposes the brightness setters that issue the DisplayD AIPC requests seen in the trace.
The exact callback-to-request call graph is not fully recovered, but the live trace confirms PuffinApp as the sender and DisplayD as the renderer for this tested settings change.
No separate explicit "show brightness value" request has been identified; DisplayD's own `BrightnessValueDisplayRequester` opens the transient render session as a side effect of the accepted brightness update and its cause.

A temporary native probe ran as the Hassmic AIPC publisher while Hassmic was stopped, then restored Hassmic in ESPHome mode.
With adaptive mode off, `setUserBrightness(80, 2)` updated the native getter to 80 but did not open a brightness-value display session.
The same changed value with cause 1 (`CLOUD`) opened a priority-7 non-queueable session, logged display value 8, and returned to the native clock after about three seconds.
DisplayD's native cause parser maps 0 to `INITIALIZATION`, 1 to `CLOUD`, 2 to `LOCAL`, 3 to `AMBIENT`, and other values to `OTHER`.
The Hassmic web and ESPHome settings share `settings_set`, so changed manual brightness values now use cause 1 to request DisplayD's existing feedback session when adaptive mode is off.
Startup restoration, unchanged values, and brightness changes while adaptive mode is on keep cause 2.
This uses DisplayD's stock brightness renderer rather than a Hassmic-rendered number, though the local Hassmic request is represented to DisplayD with its `CLOUD` cause.

The Stage 2 watcher recorded `SpeakerVolumeSet` with source `DIRECTIVE` and values 39, 31, and 44 during setup alongside `AlarmVolumeChanged` for those values.
Those events were outside the focused syscall windows, so the source confirms an observed value for the event field but does not identify the originating caller or prove how DisplayD handled those instances.

The first prompt capture showed the native text path, but it did not demonstrate a symbol: “Thanks” displayed `SURE!`, while “Spell cheesecake” displayed the spelled word.

The follow-up run's evidence is in its [steps](../../../research/capability-evaluations/stage2/guided-cheesecake-20261214T184844.106025Z/steps.jsonl), [snapshots](../../../research/capability-evaluations/stage2/guided-cheesecake-20261214T184844.106025Z/snapshots.jsonl), [adaptive trace](../../../research/capability-evaluations/stage2/guided-cheesecake-20261214T184844.106025Z/adaptive_brightness-1797274195460141763.strace), [display-off volume trace](../../../research/capability-evaluations/stage2/guided-cheesecake-20261214T184844.106025Z/display_off_volume-1797274295748656277.strace), [display-on volume trace](../../../research/capability-evaluations/stage2/guided-cheesecake-20261214T184844.106025Z/display_on_volume-1797274412731033073.strace), [restoration trace](../../../research/capability-evaluations/stage2/guided-cheesecake-20261214T184844.106025Z/restore_display_settings-1797274541349051328.strace), and [watcher log](../../../research/capability-evaluations/stage2/guided-cheesecake-20261214T184844.106025Z/watcher-console-1.log).

### Assistant-generated APLT and repeated volume comparison (2026-12-14)

The next Stage 2 run repeated the physical volume comparison at `MainVolume=47` before each Volume Up press; both presses raised the level to 50 and emitted `SpeakerVolumeSet 50 LOCAL_API`.
Puffin's AIPC `SpeakerVolume` property also read 47 before and 50 after each press, so the mismatch from the preceding capture was not reproduced.
With the display disabled, the ring indicated the volume change while the matrix stayed dark.
With the display enabled, the matrix showed 5 for about three seconds, and the ring went dark before the clock returned.
This corroborates the screen-gate behavior from the previous run without introducing a different volume event path.

The operator prompted the device with “Thanks” twice and observed `SURE!` on the matrix rather than the expected `:)` symbol.
The operator later tried several additional incantations, none of which produced `:)`; these follow-up attempts were not separately traced.
The semantic watcher recorded `RenderAPLTDocument` from `com.amazon.puffin` twice, each with a `ThirdPartySdkSpeechlet` presentation token and an APLT `Text` item bound to `${payload.personality.properties.display.text}`.
The template centers the text, sets `overflow` to `marquee`, advances at 500 ms per character, and specifies an 8-second `idleTimeout`; its datasource text was `SURE!` on both responses.
The spoken TTS content differed from the display datasource: the captured speechmarks included “Absolutely! … Happy to help. … Hope you had a good Monday!” for one request and “Any time. Literally.” for the other.
This proves that the acknowledgement's display text is supplied separately from its spoken response, but this request did not demonstrate symbol rendering.

The “Spell cheesecake” interaction also produced a `RenderAPLTDocument` event from `com.amazon.puffin`, with a `Domain:Application:Knowledge` presentation token.
Its centered `Text` item binds `${payload.text}` and uses marquee overflow; the datasource supplied `CHEESECAKE ` with a trailing space.
The user observed one marquee pass, confirming the assistant-to-APLT-to-DisplayD text path end to end.
The spelling document had no explicit `idleTimeout` field in the captured payload, so its cleanup timing remains dependent on native behavior not recovered here.
No live `ExecuteAPLTCommands` event was observed.

The next guided Display iteration defers further smiley prompts and focuses on short-word spelling, spelling while the display gate is off followed by re-enabling it, and a weather request.
The runner can start directly at one of these new steps with `--start-at STEP_ID`, avoiding repeated brightness, volume, and clock-format actions.
The run's [operator results](../../../research/capability-evaluations/stage2/guided-cheesecake-20261214T201353.963396Z/steps.jsonl), [snapshots](../../../research/capability-evaluations/stage2/guided-cheesecake-20261214T201353.963396Z/snapshots.jsonl), [watcher log](../../../research/capability-evaluations/stage2/guided-cheesecake-20261214T201353.963396Z/watcher-console-1.log), [Thanks trace](../../../research/capability-evaluations/stage2/guided-cheesecake-20261214T201353.963396Z/display_thanks_symbol-1797279400805880117.strace), and [spelling trace](../../../research/capability-evaluations/stage2/guided-cheesecake-20261214T201353.963396Z/display_spell_text-1797279472203487220.strace) preserve the evidence.

### Short spelling, display-off gate, and weather APLT (2026-12-14)

The latest Stage 2 capture added [operator results](../../../research/capability-evaluations/stage2/guided-cheesecake-20261214T213805.830344Z/steps.jsonl), [snapshots](../../../research/capability-evaluations/stage2/guided-cheesecake-20261214T213805.830344Z/snapshots.jsonl), [action markers](../../../research/capability-evaluations/stage2/guided-cheesecake-20261214T213805.830344Z/stage2-markers.jsonl), a [watcher log](../../../research/capability-evaluations/stage2/guided-cheesecake-20261214T213805.830344Z/watcher-console-1.log), and three focused [spell](../../../research/capability-evaluations/stage2/guided-cheesecake-20261214T213805.830344Z/display_spell_short_text-1797284305125732183.strace), [screen-gate](../../../research/capability-evaluations/stage2/guided-cheesecake-20261214T213805.830344Z/display_aplt_screen_gate-1797284352530041482.strace), and [weather](../../../research/capability-evaluations/stage2/guided-cheesecake-20261214T213805.830344Z/display_weather_aplt-1797284494898991413.strace) traces.
The spelling request published `RenderAPLTDocument` with a `Domain:Application:Knowledge` token and `datasources.text` set to `CAT`.
Its document used a centered `Text` item bound to `${payload.text}` with marquee overflow, and the operator observed `CAT` centered on the display.
This confirms short text content renders through the same stock APLT event as the prior `CHEESECAKE ` and `SURE!` responses.
The focused syscall trace recovered the event name and complete JSON payload from `recvmsg` buffers on selected `aipc_thread` workers in both PuffinApp and DisplayD.
For `RenderAPLTDocument`, these buffers provide direct transport evidence without requiring an AIPC library hook.
It does not establish that other AIPC operations expose their full payloads through the same syscall buffers.

For the display-off check, the snapshots recorded `Alexa.Display.Power=OFF` and Puffin `displayState=0` before and after the action.
The watcher recorded `displayStateChanged 0 CLOUD` and a subsequent `RenderAPLTDocument` carrying `CAT`, while the operator reported that the panel stayed dark and showed no spelling text.
The focused trace also captured the `CAT` APLT event name and JSON payload in the selected PuffinApp and DisplayD workers while the gate was off.
The display was re-enabled at 21:41:25.931Z, about 128 seconds after the APLT event at 21:39:17.920Z and outside the focused syscall action window.
Therefore this run confirms that Puffin can publish APLT while the display gate is off and the panel remains dark, but it does not determine whether content is queued for a later wake.

The weather request used the same `RenderAPLTDocument` event with a `ThirdPartySdkSpeechlet` token and a literal APLT `Text` value of `☁️7°C↑7°C↓6°C`.
The item was left aligned, used marquee overflow at 500 ms per character, declared `idleTimeout: 30000`, and had `datasources: null`.
The focused syscall trace recovered the complete Unicode weather document from `recvmsg` buffers on selected PuffinApp and DisplayD workers.
The operator saw a cloud, 7°C, a second 3×3 box, then 6°C while the device spoke the forecast.
The watcher speechmarks described current conditions at 7 °C and a low of 6 °C, while the payload also contains upward and downward arrow glyphs around the temperatures.
The exact appearance or meaning of the second 3×3 box is not established by this capture.
This confirms cloud/weather text and symbol content travels through the existing APLT render event, but does not identify the forecast data source or establish general arbitrary-pattern support.

No new DisplayD operation was discovered, and the watcher recorded no `ExecuteAPLTCommands` event.
The document-level idle timeouts are known for this weather response and the prior `Thanks` response, but actual visible lifetime and cleanup were not timed in this run.
The next planned gate test was to re-enable the panel immediately after the APLT event while the focused trace remained active; the follow-up below records that result.

### APLT content across repeated display-gate toggles (2026-12-14)

The follow-up [operator results](../../../research/capability-evaluations/stage2/guided-cheesecake-20261214T222750.341045Z/steps.jsonl), [snapshots](../../../research/capability-evaluations/stage2/guided-cheesecake-20261214T222750.341045Z/snapshots.jsonl), [watcher log](../../../research/capability-evaluations/stage2/guided-cheesecake-20261214T222750.341045Z/watcher-console-1.log), [action markers](../../../research/capability-evaluations/stage2/guided-cheesecake-20261214T222750.341045Z/stage2-markers.jsonl), and [focused syscall trace](../../../research/capability-evaluations/stage2/guided-cheesecake-20261214T222750.341045Z/display_aplt_screen_gate-1797287294544614564.strace) close the immediate screen-gate question.
The before snapshot recorded `Alexa.Display.Power=OFF` and Puffin `displayState=0`.
The watcher recorded one AIPC `RenderAPLTDocument` for `CAT`, with a corresponding LIPC record, followed by `displayStateChanged` values `1`, `0`, and `1`.
The selected DisplayD `aipc_thread` received the CAT payload before those gate transitions, while power was off.
The operator reported that CAT appeared each time the app enabled the display, and no second APLT render event occurred between toggles.
This establishes that the existing content remains visible across rapid gate changes for at least about 4.6 seconds after the render event.
The behavior is consistent with the power gate hiding and revealing the current DisplayD content, but this capture cannot distinguish an active display session from retained framebuffer contents.

The action began with the display disabled and ended with it enabled.
The final restoration step was skipped with the note “already at original values,” but its after snapshot still recorded `Alexa.Display.Power=ON` while the session baseline was `OFF`.
The snapshot evidence therefore does not confirm restoration of the original display-power setting.

The temporary sender was a byte-patched copy of the stock `aipc-send-event` with its publisher literal changed to `com.amazon.puffin`.
It was run from root ADB only while `puffin` and `PuffinApp` were stopped, then removed from the device after each test.
The stock sender's default identity is `com.util.aipcSendEvent`, and DisplayD receipt from that identity has not been established.
The tests do not establish that the temporary publisher can coexist with stock Puffin or that its ephemeral events survive a DisplayD restart.

Hassmic already accepts authenticated Home Assistant time and time-zone replies and writes them to `state/clock` and `state/timezone`.
Its root-side `main.sh` applies the staged time to the system clock/RTC and sets `persist.sys.timezone`, but that property change does not set DisplayD's private time-zone readiness flag.
The current one-off diagnostic launch had no running root `main.sh` worker, so the HA-derived values remained staged rather than being applied.
The Cheesecake device profile does not override the Makefile's `SCREEN=src/hassmic/screen_none.c` default, so the current build's `screen_tz()` is a no-op and `screen_clock()` returns `-1`.
That no-screen backend confirms Hassmic has no Cheesecake display integration yet; the native clock still should be driven through DisplayD's readiness path rather than adding a matrix renderer.
The one-off host and device helpers, including the literal-rebinding builder, are archived under the workspace's `research/cheesecake-tools/display/` directory.
Its `status` action reports system properties and staged Home Assistant clock/timezone separately, while `preview` validates freshness and prints the planned changes without sending events.
The `apply`, `apply12`, and `apply24` actions require a staged authenticated HA sample no more than 600 seconds old, set the system clock/RTC and `persist.sys.timezone`, then send the DisplayD readiness events.
The helper does this directly because the current one-off image has no root `main.sh` clock worker; it sets `hassmic.clock.synced` after the clock update.
The host wrapper stages temporary files under `/data/local/tmp` and removes them after each action; no image overlay or system partition write is involved.
If an IPC send fails after the system clock/timezone update, those runtime settings remain applied and should be corrected by a fresh HA update or a deliberate manual restore.
The generated ARM32 sender copy has SHA-256 `1ca7baa01b79d72d64bcbbe2c6015916e0499f012e0dfb51a5523fd61fa2edcc`.
The helper itself was not pushed or run on the device; the `sntpd:set_time` and `TimezoneChanged` experiments were issued separately.
The tested AIPC sender was a temporary copy removed from `/data/local/tmp` after the event, and the persistent system timezone property remains `Europe/Berlin`.
DisplayD accepted both readiness notifications and activated its native time session; later screen-state tests confirmed the clock is physically visible when that separate gate is on.

`libBrightnessControllerInterface.so` exports `UserRequest::SET_USER_BRIGHTNESS` and `SET_ADAPTIVE_BRIGHTNESS_STATE`; its strings include `setUserBrightness` and `setAdaptiveBrightnessState`.
The displayd handler logs describe two integer payload fields: value/state followed by cause.
The exact serialized envelope, valid cause enumeration, response handling, and complete request registration remain unverified.
Stock `RenderAPLTDocument` content acceptance is now demonstrated for short text, long spelling text, acknowledgement text, and cloud/weather text with symbols.
Independent sender registration, token invalidation, visible output after focus release, and application-level acknowledgement have not been recovered or exercised.
No generic raw-frame IPC call was established.
Do not turn these strings into example write commands without first recovering the complete contract.

## Display layout, assets, and hardware ownership

`system/etc/DisplayConfig.json` declares 107 single-color LEDs: a 5-row by 21-column dot matrix with 105 LEDs, timer indicator 105, and alarm indicator 106.
All three are separate logical display groups; the matrix is `DotMatrixDisplay`, with `TimerIndicator` and `AlarmIndicator` alongside it.
`LEDSegmentConfig.json` contains glyph-to-LED mappings, including letters and localized characters, and says it was generated by `generate_dot_matrix.py`.
`DisplayPriorityConfig.json` orders content in ascending priority: time, audio analyzer, timer countdown, notification indicator, alarm/timer set, APL text, volume/equalizer changes, brightness changes.
This is an existing display-focus arbiter, so an IPC request may be queued or preempted by other stock content.

The live displayd process held writable frame/brightness/whitebalance descriptors for three AW21036 devices:

| Logical frame | Sysfs target under `/sys/devices/platform/soc/10019100.i2c/i2c-0/` |
|---|---|
| `aw21036:frame_0` | `0-0034/leds/aw21036:frame_0/` |
| `aw21036:frame_1` | `0-0037/leds/aw21036:frame_1/` |
| `aw21036:frame_2` | `0-0035/leds/aw21036:frame_2/` |

The aliases are under `/sys/class/leds/`; whitebalance is on each frame's `device/` parent.
The inspected frame node was mode `0664`, while brightness and whitebalance were `0644`, all owned by `display_controller:display_controller`.
`init.displayd.rc` establishes ownership for several supported driver families; those alternatives do not prove that they are installed in this device.
The live descriptors establish AW21036 as the active matrix driver on this unit.

`libdisplay_hal.so` exports `displayHal_getDisplayInfo`, `getGroupInfo`, `getNumDisplays`, `setDisplay`, and brightness getters/setters.
It reads `system/etc/led_display_config.json`, whose driver entries cover LP5036, IS31FL3246, and AW21036, with frame/brightness paths and 133-entry tables selected by cap-color category.
The AW21036 `global_br_paths` name `device/whitebalance`; the config also defines thermal indices.
Strings describe frame formatting, per-channel intensity scaling, IDME-based cap-color selection, and global brightness handling.
The byte ordering, per-chip partition of the 107 LEDs, exact frame encoding, and calibration/thermal behavior have not been reconstructed.
Direct sysfs writes would compete with the daemon and bypass some of this handling.

The process also held TSL2540 IIO descriptors under `/sys/devices/platform/soc/11008000.i2c/i2c-4/4-0039/iio:device0/`, including intensity channels, calibration scale, integration/wait timing, and threshold events.
A filtered `logcat -d -v brief -s displayd` read showed `BrightnessManager::onAmbientLightChanged` moving the brightness value from 96 through 105.
This supports an active stock ambient-brightness loop; it does not establish its complete curve or a persistent setting contract.
Binary strings name `persist.brightness.cache.auto`, `persist.brightness.cache.manual`, `persist.puffin.locale`, and `persist.puffin.i18nConfig`.
These properties were not changed.
Localized greeting assets start at `/system/etc/locale_to_led_hello_message_map.json` and can be replaced through a DAVS resource path, as observed in `i18nConfigPath`.

## Libraries and neighboring daemons

Direct `DT_NEEDED` dependencies are `libPuffinUtils.so`, `libace_log.so`, `liblipc.so`, `libacehal_ambientLightSensor.so`, `libacehal_device_info.so`, `libace_maplite.so`, `libdisplay_hal.so`, `librapidjson.so`, `libBrightnessControllerInterface.so`, `libAudioAnalyzer.so`, `libambientlight.so`, `libc++.so`, `libdl.so`, `libc.so`, and `libm.so`.
The live maps also contained the expected transitive AIPC, D-Bus, Binder, power, sensor, map, metrics, AVS, and networking libraries.
Loaded networking libraries alone do not establish displayd WAN traffic.
A future reuse should link against the pinned ABI or an existing component wrapper rather than assuming these are stable public Android interfaces.

`ledcontroller` was running independently, alongside `displayd` and `dbus-daemon`.
`system/etc/init/start_animation_noart.rc` starts ledcontroller and `boot2_anim_start` at `post-fs-data`; the daemon runs as `ledcontroller` with `aipc dbus als` groups.
`stop_animation_noart.rc` starts the one-shot boot-animation stop helper at the same headless boot-complete property used by displayd.
The root `init.ledcontroller.rc` grants ring access to LP5036 `ledmod_*` attributes, mute PWM, and MCU IPC; live sysfs had LP5036 LED modules at I2C `0-0031`, separate from the AW21036 matrix chips.
It also prepares `/data/ledcontroller` and mute-ring configs.
Ring animation assets live in `system/etc/led-resources/`, including compiled `.animation_bin` files and layer configs; they are not matrix glyph assets.
`system/etc/ledlipcconfig.json` names the ring's animation/brightness event subscriptions.
See [platform interfaces](re-platform.md) for the older devices' LED APIs, while retaining the distinction that their measured driver behavior is not Cheesecake evidence.
`uxeventd` and its config describe coordinated indicator/earcon behavior, but its live control path was not exercised here.

## Hassmic integration path

The Cheesecake build profile configures the native DisplayD backend independently of the RGB ring.
The integration preserves stock `displayd` and its native clock, brightness, volume overlay, glyph rendering, focus arbitration, and refresh timing.
It does not replace the Show UI backend in `screen_none.c` or write AW21036 frame sysfs nodes.
The matrix and RGB ring remain separate device features and ownership paths.
The display control implementation and its current validation limits are recorded below.
For the ring, use its own backend after validating Cheesecake's LedController ABI and calibration; DisplayD is not the ring renderer.

## Hassmic DisplayD control port

The native adapter is `src/hassmic/displayd_native.cpp`, with the C-facing state/settings layer in `src/hassmic/displayd.c`.
Cheesecake enables it through `DISPLAYD := 1` and `.displayd = 1`; other board profiles do not expose these controls.
The adapter publishes `displayStateChanged` and `RenderAPLTDocument` through an `AipcWrapper` constructed with numeric identity 128 and EventMgr module `0x401`.
Brightness uses the recovered `FOSBrightnessManager` factory and methods from `libBrightnessControllerInterface.so`, whose factory connects to DisplayD service UUID 149.
Adaptive state changes use the observed cause value 1, and manual brightness changes use cause value 2.
The adapter calls `AipcWrapper::initServer(0)`, matching DisplayD's documented publisher-only AIPC setup.
The workspace probes [brightness-api-probe.sh](../../../research/cheesecake-tools/display/brightness-api-probe.sh) and [native-display-smoke.sh](../../../research/cheesecake-tools/display/native-display-smoke.sh) read brightness 50/adaptive on, applied those same values through the native setters, and confirmed readback.
On the diagnostic image, removing its `permissive hassmic` exception alone denied search/read on `/dev/aipc` (`aipcd_tmpfs`).
The probe then passed with global SELinux Enforcing after temporarily applying `allow hassmic * * *`, which is already part of `scripts/system/sepolicy-hassmic.rules` for the installed Hassmic domain.
No additional DisplayD-specific policy rule was needed for these calls, and the original diagnostic policy was restored after the probe.
The 2026-12-20 smoke helper also rejected malformed UTF-8, queued `Cheesecake 18 °C — naïve ☀️` with a 3000 ms timeout, and observed DisplayD complete the APLT session before restoring its clock session.
An `enforce hassmic` candidate without the broad allow rule failed during AIPC initialization at `/dev/aipc/6/ss` and EventMgr publish-handle setup.
The [capture note](../../../research/capability-evaluations/display-native-smoke-20261220/capture.md) records the passing candidate, failed candidate, and limits of the visual check.
The operator has confirmed display control and text rendering from the persistent Hassmic Web UI on the device.
The new editable Home Assistant text entity has host-side protocol coverage and still needs an on-device Home Assistant check.
Event return success means local AIPC queue acceptance, not independent confirmation that DisplayD received or rendered the request.

Hassmic settings expose `display_on`, `display_adaptive_brightness`, `display_brightness`, `display_text_timeout`, and `display_clock_24h` on the Lights page.
The 24-hour clock toggle defaults to 12-hour mode, persists in Hassmic settings, and publishes `TimeFormatChanged("24_HOURS")` or `TimeFormatChanged("12_HOURS")`; Hassmic applies the selected value at startup and when the display is enabled.
ESPHome exposes a `matrix_display_text` text entity for direct Home Assistant entry and retains the `matrix_display_text(text)` action for automations.
The signed web endpoint is `POST /api/display/text` with JSON `{"text":"…"}`; all three paths use the configurable `display_text_timeout` setting.
Text is UTF-8 validated and limited to 255 bytes, and timeouts are limited to 0–300 seconds.
A timeout of 0 omits APLT's `idleTimeout`, so DisplayD calculates the duration from the mapped text width; explicit timeouts use `idleTimeout` in milliseconds.
Explicit text and Sendspin title renders leave DisplayD's native content arbitration in place.
Sendspin requests metadata on the matrix model and shows `$ARTIST - $TITLE` on playback start and when either value changes; it replaces the marquee with `⏸` for two seconds when playback pauses or stops.
A future Home Assistant media player add-on can use the same `displayd_media_title` renderer.
Unicode code points are accepted as input, but the stock matrix font has a finite glyph set, so unsupported characters may not render as supplied.
The display power control is a cached desired state because the adapter does not yet subscribe to an authoritative current-state property.
The registered `displayd` host test covers settings, signed web requests, UTF-8 validation, and ESPHome entity/service framing with a fake native adapter.
The standalone on-device helper validates the production adapter's native AIPC initialization, brightness getters/setters, UTF-8 rejection, and APLT queue path, but it does not exercise Home Assistant's text entity or service against the physical device.

### Hassmic volume feedback

Hassmic now publishes the recovered `SpeakerVolumeSet(level, "LOCAL_API")` event after an actual volume change.
The shared `core_set_volume` path covers the main volume used by the physical buttons, Web UI, ESPHome media player, Sendspin, and Bluetooth absolute-volume updates.
Independent volume changes from physical buttons, the Web UI, and ESPHome also publish their changed assistant, sounds, timer, or call level.
Startup restoration does not publish an event for the independent levels.
The Wyoming protocol has no volume-control command, so there is no Wyoming volume setter to wire.
DisplayD owns the temporary numeral session and its roughly three-second return to the clock.
`SpeakerVolumeSet` does not wake the display when its screen gate is off, so the existing native behavior remains visible only while DisplayD's gate is on.
The persistent daemon and on-device event delivery for these newly wired Hassmic paths have not yet been checked.

The first native clock bridge is implemented and running on the diagnostic device.
The remaining clock gates are:

1. Observe a fresh authenticated HA time sample pass the root worker's freshness check and confirm that SNTPD emits `new_time` from its existing service identity.
2. Confirm clock restoration after DisplayD restarts while Hassmic remains running and no display power toggle or HA timezone update follows.
3. Verify Hassmic's integrated clock and physical-button volume path across cold boot, minute/time-zone boundaries, overlay return, and DisplayD restart without taking ownership of matrix sysfs.

The native clock's readiness contract, physical clock output, screen on/off behavior, and three-second volume overlay are confirmed.
The exact stock sequence for showing volume with the clock disabled remains unknown: the Alexa `DisplayPower` observer only drives the global screen gate, and the `SpeakerSettingsPublisher` callback only publishes `SpeakerVolumeSet`; the upstream volume interaction path still needs tracing for another transient wake or clock-suppression mechanism.
The persistent AIPC state needed after a DisplayD restart, complete Home Assistant-to-clock startup, `DIRECTIVE` volume source, APL-T content lifecycle, general brightness API, and restart survival also remain unverified.
The current evidence does not establish safe concurrent sysfs writes, and Hassmic should continue to leave AW21036 frame writes to DisplayD.
For the original 2026-11-29 investigation, no service stops/restarts, settings writes, display commands, animations, brightness changes, reboots, power cycles, or WAN accesses were performed.

## Repeatable read-only checks

These checks only inspect the intended service and relevant system objects, avoiding broad property/log dumps that may expose device identifiers:

```sh
adb shell 'getprop init.svc.displayd; pidof displayd'
adb shell 'p=$(pidof displayd); cat /proc/$p/status | grep -E "^(Name|State|PPid|Uid|Gid|Groups|Cap|NoNewPrivs|Seccomp)"; cat /proc/$p/attr/current'
adb shell 'p=$(pidof displayd); cat /proc/$p/cmdline; ls -l /proc/$p/fd'
adb shell 'aipc-probe com.amazon.displayd; lipc-probe com.amazon.displayd'
adb shell 'service list | grep -iE "display|led|brightness"; getenforce'
adb shell 'logcat -d -v brief -s displayd'
adb exec-out cat /system/bin/displayd | sha256sum
```

Use `-v` probes only with output filtering before saving: `i18nConfigPath` may contain a generated resource identifier.
No full identifier-bearing probe or log output was added to this document.
A small opt-in read-only inventory script could codify these checks and hash comparisons if this investigation becomes recurring work.
