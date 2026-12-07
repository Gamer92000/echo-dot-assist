/* The ESPHome native API this build speaks (proto_esphome.c).  Kept by tools/esphome-version.py, which reads and
 * rewrites these three lines: keep their form.
 *
 * ESPHOME_API_MINOR  what HelloResponse says (major 1).  1.15 is the first with DeviceCapabilitiesRequest, which Home
 *                    Assistant asks on every connect from then on (aioesphomeapi device_capabilities_compat; below it
 *                    the capabilities are made up from DeviceInfoResponse, with no Sendspin in them).  What else changes
 *                    from 1.10: 1.11 takes the media player's feature flags from its ListEntities (MP_FEATURES, the set
 *                    aioesphomeapi assumed before), 1.13 climate's, 1.14 lets object_id be left out (we always send it).
 *                    Claiming a version is claiming its behaviour, so it goes up only with a look at what each step
 *                    brings (ESPHome's commit that raised it, aioesphomeapi's and Home Assistant's gates on it); 1.16
 *                    to 1.19, looked at 2026-12-07 (issue #304) against aioesphomeapi 46.33 and HA's dev branch:
 *                    1.16 (#18312) acknowledges serial and Z-Wave proxy requests, 1.17 (#18955) a serial port's mode,
 *                    1.18 (#19086) answers an IR/RF transmit when it is done and has HA subscribe to serial ports'
 *                    identities: all of them asked only of a device whose DeviceInfoResponse lists serial ports, a
 *                    Z-Wave proxy or IR/RF entities, and we list none.  1.19 (#20355) is SendspinPairingTokenRequest,
 *                    which we answered already (send_sendspin_token; HA asks by the capability flag, not by version).
 * ESPHOME_VERSION    DeviceInfoResponse's esphome_version and the mDNS record's version: the newest ESPHome release
 *                    that speaks ESPHOME_API_MINOR with an api.proto whose every change since was looked at.  Home
 *                    Assistant shows it on the device page as "<hassmic version> (ESPHome <it>)"; nothing of HA
 *                    2026.10 or aioesphomeapi 46 compares it (the ble_firmware_outdated check stops at our project
 *                    name, the update entity is the ESPHome dashboard's, bleak_esphome only logs it), but HA's
 *                    Bluetooth proxy once did (>= 2022.9.0), so it stays a release number, never one ahead of what we
 *                    speak.  Until 2026-12 it was 2025.5.0 (API 1.10), unchanged since the first build: issue #294.
 * ESPHOME_LOOKED     the newest ESPHome release looked at and left where it stopped the walk (another API minor, or
 *                    an api.proto change not taken): the monthly check (.github/workflows/esphome-version.yml) says
 *                    nothing again until a release after it. */
#ifndef ESPHOME_API_H
#define ESPHOME_API_H

#define ESPHOME_API_MINOR 19
#define ESPHOME_VERSION "2026.11.2"
#define ESPHOME_LOOKED "2026.11.2"

#endif
