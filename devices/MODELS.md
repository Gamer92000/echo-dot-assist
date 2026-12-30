# All Echos

Every Echo on Fire OS or Vega OS, and where each stands. The [README](../README.md#supported-echos) lists the supported
ones with the way into each; [`README.md`](README.md) here says how to add a model.

| | Echo | Model | Codename | Released | Notes |
|---|---|---|---|---|---|
| ✅ | Echo Dot 2nd gen | RS03QR | [`biscuit`](biscuit/README.md) | 2016-10-20 | added in [`2f7ff59`](https://github.com/Gamer92000/echo-dot-assist/commit/2f7ff59) |
| ❌ | Echo Show 1st gen | MW46WB | `knight` | 2017-06-28 | *no known exploit yet* |
| ✅ | Echo 2nd gen | XC56PY | [`radar`](radar/README.md) | 2017-10-31 | added in [`2f413ba`](https://github.com/Gamer92000/echo-dot-assist/commit/2f413ba) |
| ❌ | Echo Plus 1st gen | ZE39KL | `sonar` | 2017-10-31 | *no known exploit yet* |
| 🚧 | Echo Spot 1st gen | VN94DQ | `rook` | 2017-12-19 | tracked in [#69](https://github.com/Gamer92000/echo-dot-assist/issues/69) |
| ✅ | Echo Dot 3rd gen | D9N29T | [`donut`](donut/README.md) | 2018-10-11 | added in [`6d5667b`](https://github.com/Gamer92000/echo-dot-assist/commit/6d5667b) |
| ❌ | Echo Plus 2nd gen | L9D29R | `lidar` | 2018-10-11 | *no known exploit yet* |
| ❌ | Echo Show 2nd gen | DW84JL | `bishop` | 2018-10-11 | *no known exploit yet* |
| ✅ | Echo Input | C1125P | [`cupcake`](cupcake/README.md) | 2018-12-13 | added in [`8a993e8`](https://github.com/Gamer92000/echo-dot-assist/commit/8a993e8) |
| ✅ | Echo Show 5 1st gen | H23K37 | [`checkers`](checkers/README.md) | 2019-06-26 | added in [`7745dca`](https://github.com/Gamer92000/echo-dot-assist/commit/7745dca) |
| ❌ | Echo Dot 3rd gen refresh | C78MP8 | `crumpet` | 2019-10-16 | *no known exploit yet* |
| ❌ | Echo Dot 3rd gen with clock | 36EBT3 | `doebrite` | 2019-10-16 | *no known exploit yet*; thought to be `crumpet` hardware |
| ❌ | Echo 3rd gen | R9P2A5 | `pascal` | 2019-10-16 | *no known exploit yet*; `crumpet`'s boot chain ([#178](https://github.com/Gamer92000/echo-dot-assist/issues/178)) |
| ❌ | Echo Studio (rev1) | O2T2V3 | `octave` | 2019-11-07 | *no known exploit yet* |
| ❌ | Echo Flex | C77A68 | `croissant` | 2019-11-14 | *no known exploit yet*; `crumpet`'s boot chain ([#83](https://github.com/Gamer92000/echo-dot-assist/issues/83)) |
| ✅ | Echo Show 8 1st gen | C7H6N3 | [`crown`](crown/README.md) | 2019-11-21 | added in [`7745dca`](https://github.com/Gamer92000/echo-dot-assist/commit/7745dca) |
| ❌ | Echo Input Portable | RA73E6 | `cupcake` | 2019-12-18 | the Echo Input's codename, never tried |
| ✅ | Echo 4th gen | L4S3RE | [`laser`](laser/README.md) | 2020-10-22 | works: the port runs on one unit (mixer + Pryon; rooted on 2026-11-26 by gamer-firebreak's preloader route as it was, U-Boot's FIT check falls to CVE-2026-46728, and again on 2026-12-17 by that route as it is now: TWRP in slot B's boot image, the rooted image made on the PC); this port's layer (`firebreak unlock --device laser --overlay`) went onto that unit on 2026-12-17, and after its old copies were moved aside the port ran from it for one boot, to Home Assistant; setup from a phone, Home Assistant, the voice pipeline, the buttons, Wi-Fi motion, push updates, the live light ring and the volume curve all work; phone calls (built from the firmware) and the rollback not tried yet; the guided setup put it on two more Echo 4s on 2026-12-29, the second without help, and voice, sound and the buttons work from the layer |
| ✅ | Echo Dot 4th gen | B7W64E | [`brownie`](brownie/README.md) | 2020-10-22 | builds, worked out from the firmware (8349): the Echo 4's platform (MT8512) with the Echo Dot 5's storage and boot chain, so gamer-firebreak's route and this port's layer (`--overlay`), as on the Dot 5; the port runs on three Echo Dot 4s, two put on by the guided setup, the first by gamer-firebreak's whole route from stock (`stock` run too): set up from a phone and taken on by Home Assistant; the basic functions tried and working, voice included |
| 🚧 | Echo Dot Kids Edition 4th gen | B7W64E | [`brownie`](brownie/README.md) | 2020-10-22 | the Echo Dot 4's hardware and firmware |
| ❌ | Echo Dot 4th gen with clock | B7W644 | `ganache` | 2020-10-22 | *no known exploit yet* |
| ❌ | Echo Show 10 3rd gen | T4E4AT | `theia` | 2021-02-25 | *no known exploit yet* |
| ✅ | Echo Show 5 2nd gen | C76N8S | [`cronos`](cronos/README.md) | 2021-06-09 | added in [`7745dca`](https://github.com/Gamer92000/echo-dot-assist/commit/7745dca) |
| ✅ | Echo Show 8 2nd gen | A8H3N2 | [`athena`](athena/README.md) | 2021-06-09 | added in [`7745dca`](https://github.com/Gamer92000/echo-dot-assist/commit/7745dca) |
| ❌ | Echo Show 15 1st gen | H6Y2A5 | `hoya` | 2021-12-09 | *no known exploit yet* |
| 🚧 | Echo Dot 5th gen | C2N6L4 | [`cannoli`](cannoli/README.md) | 2022-10-20 | works, by hand: the port runs on two units (mixer + Pryon, UBI install; unlock by preloader upload, U-Boot's FIT check falls to CVE-2026-46728); a guided setup, not yet run on a Dot; gamer-firebreak roots a Dot with nothing to build and bakes this port in from the release's layer (`--overlay`), which ran on one Dot from end to end (2026-12-01) |
| 🚧 | Echo Dot 5th gen with clock | C4E8S3 | [`cheesecake`](cheesecake/README.md) | 2022-10-20 | works, by hand: the port runs on three units (cannoli's platform, firmware and install: gamer-firebreak and the layer) with the LED time display mapped dot by dot and drawn by the daemon -- the time, timers, the `clock_show` action, each reached from Home Assistant; a guided setup, not yet run on a Dot |
| ❌ | Echo Studio (rev2) | O2T2V3 | `octave` | 2022-10-20 | *no known exploit yet* |
| 🚧 | Fire TV Cube 3rd gen | GA5Z9L | `gazelle` | 2022-10-25 | tracked in [#68](https://github.com/Gamer92000/echo-dot-assist/issues/68) |
| ❌ | Echo Pop | C2H4R9 | `churro` | 2023-05-31 | *no known exploit yet* |
| ❌ | Echo Show 5 3rd gen | H97N6S | `hypnos` | 2023-05-31 | *no known exploit yet* |
| ❌ | Echo Show 8 3rd gen | R85SD6 | `rhodes` | 2023-10-25 | *no known exploit yet* |
| ❌ | Echo Hub | G6A87E | `galileo` | 2024-02-21 | *no known exploit yet* |
| ❌ | Echo Spot 2nd gen | BV84J9 | `baklava` | 2024-07-08 | *no known exploit yet* |
| 🚧 | Echo Show 15 2nd gen | CP38RE | [`cypress`](cypress/README.md) | 2024-11-20 | builds (firmware and stub builds byte-identical); experimental manual port (`devices/cypress/`): rooted through a U-Boot fastboot bug and the raw `/product` partition (root hook in the companion `echo-show-15-cypress-root` repository), SELinux permissive by `ghost_grant.ko` + patched stock policy; running `hassmic` (adopted in Home Assistant, self test, OpenSL ES capture, Pryon wake word, screen UI) and Kiosk Satellite on one Echo; no guided setup/installer yet, voice round-trip not yet tried; Bluetooth and speaker gain open |
| ❌ | Echo Show 21 1st gen | SY7323 | `sycamore` | 2024-11-20 | *no known exploit yet* |
| ❌ | Echo Dot Max | MA49CA | `macaroon` | 2025-10-29 | *no known exploit yet* |
| ❌ | Echo Studio 2nd gen | P8Z7MN | `persimmon` | 2025-10-29 | *no known exploit yet* |
| ❌ | Echo Show 8 4th gen | MD6NE4 | `madeleine` | 2025-11-12 | *no known exploit yet* |
| ❌ | Echo Show 11 1st gen | E78T24 | `electra` | 2025-11-12 | *no known exploit yet* |

✅ works, tried on one Echo of that model · 🚧 being worked on · ❌ not supported

A port starts with an unlock. Only ✅ and 🚧 have a public one that the wiki or this project knows of, so work on the
others cannot start yet. Vega OS is Amazon's newer system, not Android, and has not been looked at here.

Names, model numbers, codenames and dates come from the
[Amazon device codenames](https://bitbyte.miraheze.org/wiki/Amazon_device_codenames) wiki as of 2026-11-01, which has no
Echo Buds, Frames or Loop. It has no Echo 3rd gen either: model and codename from
[#178](https://github.com/Gamer92000/echo-dot-assist/issues/178), released 2019-10-16, the refreshed Dot 3's day.
