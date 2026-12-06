/* The ESPHome native API this build speaks (proto_esphome.c).  Kept by tools/esphome-version.py, which reads and
 * rewrites these three lines: keep their form.
 *
 * ESPHOME_API_MINOR  what HelloResponse says (major 1).  1.15 is the first with DeviceCapabilitiesRequest, which Home
 *                    Assistant asks on every connect from then on (aioesphomeapi device_capabilities_compat; below it
 *                    the capabilities are made up from DeviceInfoResponse, with no Sendspin in them).  What else changes
 *                    from 1.10: 1.11 takes the media player's feature flags from its ListEntities (MP_FEATURES, the set
 *                    aioesphomeapi assumed before), 1.13 climate's, 1.14 lets object_id be left out (we always send it).
 *                    1.16 (ESPHome 2026.9) acknowledges serial and Z-Wave proxy requests, 1.18 (2026.10) reports when
 *                    an IR/RF transmit is done: neither is a feature we have, but claiming a version is claiming its
 *                    behaviour, so it goes up only with a look at what each step brings.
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

#define ESPHOME_API_MINOR 15
#define ESPHOME_VERSION "2026.8.2"
#define ESPHOME_LOOKED "2026.8.2"

#endif
