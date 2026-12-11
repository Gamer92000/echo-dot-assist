# Echo Dot 3rd gen refresh (`crumpet`, C78MP8): experimental stock Fire OS root

This page records a **rooted stock Fire OS/Alexa** experiment. It does not
make `crumpet` a supported `hassmic` model, install Home Assistant's voice
satellite, or provide a one-command unlock. The tested unit ran Fire OS
**6575.1 (NS65751/8888)** on slot **`_b`**, with a Toshiba/Kioxia
`TC58NVG2S0HTA00` NAND (`98 DC 90 26 76 16`). Its installed preloader was
`20231103_072325` before the experiment. Other NAND vendors, firmware
builds, boot slots and board revisions have not been tested with these images.

On 2026-12-10, one physical C78MP8 booted **twice after complete power cuts,
with no Action press and no RAM upload**. Both boots reached
`sys.boot_completed=1` on stock Fire OS with ADB `uid=0(root)` in
`u:r:su:s0`, `ro.boot.unlocked_kernel=true` and `fos_flags=23`. The installed
`tee1` read back with SHA-256
`c1ae80bd7741a1f4ae7cc2d98972d88aaac19224dc3a105a3a882fd3365221fb`.
`puffin`, `puffinmrmd` and `puffin_pinner` reported `running`; Alexa reported
`READY` and `INITIALIZE=COMPLETE`. This establishes **power-cycle
persistence on that unit**, not survival of an Amazon OTA or compatibility
with another Echo. The owner additionally confirmed that Alexa responded.

The route is distinct from the original Echo Dot 3 `donut` (D9N29T), which
uses eMMC. Crumpet uses raw NAND, a bad-block table, ECC and four preloader
copies. Never use a Donut image or an eMMC-only recovery on Crumpet.

## Board access and observed pins

Use the Echo's own **12 V power adapter**. The host USB cable connects only
data and ground. Disconnect and insulate its red **5 V** conductor; do not
feed 5 V into the test pads. Verify pad labels, continuity and signal levels
on the particular board before connecting anything.

| Pad | C78MP8 observation | Connection | Confidence |
|---|---|---|---|
| `TM3` | Ground | Host USB ground and passive UART ground | Reported on multiple C78MP8 boards |
| `TM4` | USB **D−** | Host USB D− (usually white) | [C78MP8 report](https://github.com/Gamer92000/echo-dot-assist/issues/135); check on your board |
| `TM5` | USB **D+** | Host USB D+ (usually green) | Same C78MP8 report; check on your board |
| `TM45` | UART **TX** from Echo, approximately **1.8 V** | RX of a 1.8 V-compatible, listen-only adapter | Captured on C78MP8 and reported in [#135](https://github.com/Gamer92000/echo-dot-assist/issues/135) |
| `TM44` | UART RX **reported by another owner** | Leave disconnected for passive logs | [Confirmed in #135](https://github.com/Gamer92000/echo-dot-assist/issues/135); not measured during this root experiment |

The [older `no-alexa` wiki](https://github.com/jvandewiel/no-alexa/wiki/Interfacing)
labels `TM4`/`TM5` and `TM44`/`TM45` in the opposite directions. The direct
C78MP8 observations above take precedence for this guide; the reason for the
disagreement has not been established. Do not assume the same pad numbering
on an unexamined revision.

For serial logs, connect **Echo TM45 → adapter RX**, and TM3 → adapter GND.
Leave adapter TX and VCC disconnected. Use **921600 baud, 8N1, no flow
control** for preloader/LK logs; the very early BootROM banner may use 115200.
For example:

```sh
picocom -b 921600 --databits 8 --parity n --stopbits 1 --flow n /dev/ttyUSB0
```

Holding **Action** at power-on gave BROM USB `0e8d:0003` on the tested unit;
normal boot briefly gave preloader USB `0e8d:2000`. In community reports,
some later units do not expose BROM by Action despite sharing a preloader
build, so USB reachability is a separate prerequisite. Fastboot appears as
`0bb4:0c01` when Action is held at the appropriate later stage.

## Why the two-stage image works on the tested unit

The installed preloader's **copy 0** (`brhgptpl_0`, `mtd0`) was replaced with
code from the **official signed 2022** preloader build
`2c5287d-20220323_062523`. The script preserves the unit's own bytes at
offsets `0x0000–0x7fff` and `0x2d000–0x3ffff`, replacing only
`0x8000–0x2cfff`. Copies 1–3 remain 2023. A cold boot with stock `tee1`
confirmed that BROM accepted this preloader and that stock Fire OS still
booted, but ADB was then non-root.

The next stage changes only eraseblocks **4 and 0** of `tee1` (`mtd12`). The
first TEE subimage remains authenticated. The second header makes the 2022
reader take an unintended destination path before signature verification;
the short payload resumes the stock 2022 boot-parameter setup, loads the
stock fallback `tee2`, and edits the already verified **LK copy in RAM**.
The LK edits select the device's stock root-ADB/unlocked-kernel path. `lk_a`,
`lk_b`, `boot_b` and the system partition remain byte-for-byte stock on NAND.
The UART markers `@E`, `@P`, `@R` on both cold boots identify payload entry,
return from stock parameter setup, and the LK edit respectively. The
mechanism was also described independently in [issue #135](https://github.com/Gamer92000/echo-dot-assist/issues/135).

The committed [`tee1-root-delta.json`](tee1-root-delta.json) stores only the
changed byte runs against an **exactly SHA-pinned stock `tee1`**. The script
reconstructs the candidate locally; it does not distribute a complete Amazon
partition image. It refuses a stock `tee1` with a different SHA-256.

The two files in [`asm/`](asm/) document the candidate payload and SRAM
bootstrap for review. The byte deltas and their SHA-256 checks are the exact
artifacts used by the scripts; editing the assembly alone does not change an
image, and rebuilding it requires independently verifying the resulting
bytes against the pinned hashes.

## Prerequisites and private inputs

1. A native Linux host with Python 3 and `adb`, reliable USB wiring, optional
   1.8 V-compatible UART receiver, and enough space for **private NAND
   backups**. The script's work directory must be **outside this Git repo**.
2. A verified, recoverable raw NAND backup including spare/OOB and bad-block
   information for **that** unit, plus a working RAM recovery path. The
   local proof used two raw passes, BCH/ECC reconciliation and readback after
   every NAND write. A logical MTD backup alone is not a full recovery plan.
3. A **temporary ADB root shell** from the RAM-only 2022 path. The included
   [`ram_root.py`](ram_root.py) reconstructs the exact tested SRAM image
   from the official 2022 preloader and [`ram-root-delta.json`](ram-root-delta.json),
   checks its SHA-256, and can upload it with a local `mtkclient` checkout.
   It was run successfully on **one unit**; it is not a generic BROM unlock
   or a flash image. Do not run `root_trial.py write` until `adb shell id`
   is root and the full capture and image preparation pass.
4. An official Crumpet 2022 OTA archive, obtained by its owner. Extract its
   `brhgptpl_0` partition with this repo's `tools/payload_dump.py`. The
   extracted image must be **184,320 bytes**, SHA-256
   `990cfcfa861c96e4bec53da32347b14b9cf44847f84f188c226cea820532083d`.
   [FTVDB's Crumpet index](https://github.com/FTVDB/FTVDB/blob/main/database/firmware/com.amazon.crumpet.android.os.json)
   identifies historical official OTAs. The script verifies the extracted
   image hash before using it.
5. Before any NAND write, independently confirm the NAND ID, board revision,
   anti-rollback/fuse level and serial. On the tested unit the NAND READID was
   `98dc902676160800` (the first six bytes identify the Toshiba chip).
   [Other C78MP8 reports](https://github.com/Gamer92000/echo-dot-assist/issues/135)
   show `fastboot getvar antirback_pl_version` as `0x0001`; that value was
   not recorded in the two-cold-boot report for this unit. The present
   script checks the exact stock partition contents and MTD geometry; it
   **does not independently read the fuse or NAND READID**. An unknown value
   means stop. A preloader with an anti-rollback version above the fuse can
   change the device state irreversibly.

The only profile accepted by `root_trial.py` is the recorded
NS65751/8888 `slot _b` with exact tested `lk_a`, `lk_b`, `tee1`, `tee2`,
`boot_b` hashes and the exact 2023 preloader code region. It deliberately
refuses other Fire OS revisions, including the NS6564 profile reported in
#135. Passing its checks is **not** evidence that a different physical unit
will boot the candidate.

## Staged procedure

First extract the owner's official 2022 OTA **outside this repository** and
verify the preloader hash. `tools/payload_dump.py` extracts the OTA's
partitions into the named private directory:

```sh
python3 tools/payload_dump.py /path/to/official-2022-crumpet-OTA.bin "$HOME/crumpet-private/ota-2022"
sha256sum "$HOME/crumpet-private/ota-2022/brhgptpl_0.img"
python3 devices/crumpet/ram_root.py \
  --official-preloader "$HOME/crumpet-private/ota-2022/brhgptpl_0.img"
```

The last command checks the RAM image entirely offline. To try the volatile
boot, use the same local `mtkclient` checkout and pinned generic stage-1
payload used in the original experiment. The script refuses a different
stage-1 SHA. The tested local `mtkclient` checkout was at commit
`f591dcffa90684ea6e6973c373dd06a8a0a5c640`; that commit is a
reproducibility reference, while the stage-1 payload hash is the enforced
check. Connect USB on the measured C78MP8 pads, hold Action during
power-on to enter BROM, and release Action after RAM transfer. No NAND write
occurs in this RAM trial:

```sh
python3 devices/crumpet/ram_root.py \
  --official-preloader "$HOME/crumpet-private/ota-2022/brhgptpl_0.img" \
  --mtkclient-dir /path/to/mtkclient \
  --private-dir "$HOME/crumpet-private/ram-hwparams" --run
```

`PRELOADER_USB_DETECTED` proves only that the RAM preloader enumerated. Wait
for Fire OS to finish, then check `adb devices` and `adb shell id`; proceed
only if ADB reports `device` and `uid=0(root)`. `unauthorized` or a missing
ADB device is not root. A power cut clears this temporary RAM state.

Set `SERIAL` from `adb devices` and choose a new private work directory
outside the clone:

```sh
SERIAL='<your-ADB-serial>'
WORKDIR="$HOME/crumpet-private/$SERIAL"
python3 devices/crumpet/root_trial.py capture --serial "$SERIAL" --workdir "$WORKDIR"
```

`capture` **only reads** nine MTD partitions and records the firmware and
geometry. Private dumps may include device-specific data; keep this folder
private and never attach it to an issue or PR. If the read is incomplete,
discard the directory and repeat with a **new** path. Do not commit any
`mtd*.bin`, serial, MEID, `idme_nand`, `persist`, credentials, UART dump or
raw NAND image.

Prepare the persistent candidates **on the PC**:

```sh
python3 devices/crumpet/root_trial.py prepare \
  --workdir "$WORKDIR" \
  --official-preloader "$HOME/crumpet-private/ota-2022/brhgptpl_0.img"
```

The output includes `candidates.json`, a per-device 256 KiB preloader
candidate and a 5 MiB `tee1` candidate. Inspect the JSON and keep the
original backups before proceeding. No Echo I/O occurs in `prepare`.

The two NAND stages below are **separate**. Each requires ADB root from the
RAM procedure, an exact serial-bound `--confirm`, an exact live MTD match,
byte-for-byte staging, erase/write of only the named blocks, and full
readback. `write` never power-cycles the unit. Do not combine the stages in
one run. On an error after erase, it attempts same-session rollback; if
rollback cannot be verified, **leave power on** and use the saved report and
private backups for recovery.

```sh
python3 devices/crumpet/root_trial.py write --serial "$SERIAL" --workdir "$WORKDIR" \
  --stage install-preloader --confirm "$SERIAL:install-preloader"
```

After the preloader readback passes, cold boot **without Action or RAM
injection** and verify stock Fire OS still starts. It should report the 2022
preloader, but **not** root yet. If it does not boot, stop and restore the
stock preloader under the known RAM recovery path. To proceed, run
`ram_root.py --run` again with the same verified inputs, confirm ADB root,
then:

```sh
python3 devices/crumpet/root_trial.py write --serial "$SERIAL" --workdir "$WORKDIR" \
  --stage install-tee1 --confirm "$SERIAL:install-tee1"
```

Cold boot again without Action or injection. Check at least:

```sh
adb shell 'id; getprop sys.boot_completed; getprop ro.build.version.name; getprop ro.boot.pl_build_desc; getprop ro.boot.unlocked_kernel; getprop ro.boot.slot_suffix; cat /proc/idme/fos_flags; echo'
adb shell 'getprop init.svc.puffin; getprop init.svc.puffinmrmd; getprop com.amazon.puffin.ALEXA_STS'
```

Expected for the tested profile: `uid=0(root)`, boot complete `1`, Fire OS
6575.1, 2022 preloader tag, `unlocked_kernel=true`, slot `_b`,
`fos_flags=23`, both services `running`, and Alexa `READY`. Test voice
response separately. Repeat with a **second complete power cut** and record
distinct boot IDs (`adb shell cat /proc/sys/kernel/random/boot_id`).
Do not report persistent root from a single RAM-rooted boot or from a
Fastboot marker alone.

If deliberately restoring stock, obtain ADB root and reverse the stages:

```sh
python3 devices/crumpet/root_trial.py write --serial "$SERIAL" --workdir "$WORKDIR" \
  --stage restore-tee1 --confirm "$SERIAL:restore-tee1"
python3 devices/crumpet/root_trial.py write --serial "$SERIAL" --workdir "$WORKDIR" \
  --stage restore-preloader --confirm "$SERIAL:restore-preloader"
```

This restore path is a **procedure**, not a guarantee of unbricking after
power loss, bad-block remapping or a failed write. The tested unit's first
preloader and TEE1 writes were followed by two exact full readbacks. No
write procedure here has been tested on a second Echo.

## Evidence and limits

| Observation on one C78MP8 | Result |
|---|---|
| Official 2022 code in `brhgptpl_0` | 256 KiB MTD readback twice; stock boot afterwards |
| `tee1` candidate | 5 MiB MTD readback twice; only blocks 4 and 0 differ |
| First cold boot without RAM | Fire OS complete, root ADB, UART `@E/@P/@R` |
| Second cold boot without RAM | Distinct boot ID, same root/Fire OS state and installed TEE1 SHA |
| Alexa | `puffin`/`puffinmrmd` running, ready/complete properties, owner-reported voice response |
| OTA survival | **Not established**; an Amazon update can replace boot components |
| Generic unlock, TWRP, `hassmic` port | **Not supplied or established by this contribution** |

Credits: [R0rt1z2](https://github.com/R0rt1z2) and
[bengris32](https://github.com/bengris32) for the MediaTek/amonet groundwork;
[@NotNBR's public 2022 TEE-loader explanation](https://github.com/Gamer92000/echo-dot-assist/issues/135)
for the independent route; [jvandewiel/no-alexa](https://github.com/jvandewiel/no-alexa)
and the C78MP8 testers in #135 for hardware and UART observations. This
specific NS65751/8888 candidate and the two cold-boot validation runs were
prepared and tested by David with AI assistance. The complete private NAND
backups and device identifiers are intentionally absent from the repository.
