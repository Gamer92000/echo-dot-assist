# Cheesecake (Echo Dot 5 with clock)

Cheesecake is the `C4E8S3` Echo Dot 5 with clock, product `cheesecake`, model `AEOCZ`, and MediaTek `mt8519` platform.
The current profile is pinned to Fire OS 6.5.7.5 / build 8349, package `update-kindle-cheesecake-NS6575_user_8349_0013323246980.bin`, SHA-256 `5d500609b358f49cdaac6b8331a453f80922b398371d7fef86f61189258c5d5f`.
The rooted 8349 system image supplies the ARM32 libraries, mixer/Pryon assets, service configuration, and kernel metadata used by this port.

## Build and installation

`device.conf` selects `INSTALL=cheesecake-ubi` because the system image is immutable SquashFS.
The generic ext4 installer refuses this mode; the normal release workflow builds a signed bundle and a Firebreak layer from it.
The layer places runtime files under `/system/hassmic`, imports `init.hassmic.rc`, and pins the stock base to 8349 from `FIRMWARE_FILE`.
`devices/cheesecake/LEDSegmentConfig.json` is an optional profile asset; when present, the bundle validates its JSON syntax and the overlay installs it at `/system/hassmic/LEDSegmentConfig.json`.
The boot helper mounts the active bundle's file over `/system/etc/LEDSegmentConfig.json` and restarts DisplayD; when the active bundle omits the file, it unmounts the override and stock's map is used.
The optional source file is not generated in this repository, so edit or replace it directly to update the map.

For a device that must start from stock 8349, use Firebreak's restore command first, then unlock with the release's `hassmic-cheesecake-overlay.zip`:

```sh
uv run firebreak stock --device cheesecake 8349
uv run firebreak unlock --device cheesecake --overlay /path/to/hassmic-cheesecake-overlay.zip
```

The Cheesecake `stock` route is implemented but has not yet been run on Cheesecake hardware.
It restores and verifies all non-padding images carried by the selected OTA: `system`, `boot`, and U-Boot on both slots; MCU firmware and SCP on both slots; both TEE volumes; and the four raw `brhgptlk` copies where they differ.
The three `reserve_*` partitions are 4096-byte zero padding in every surveyed OTA and remain untouched.
IDME, persist, misc, cache, and userdata are outside the OTA image restore.
After `unlock`, slot A contains the rooted 8349 system with Hassmic and slot B contains recovery, so the installed device is not literally stock on every partition.
Keep the firmware pin until the port is explicitly checked against a different build.

## Runtime status

A rooted 8349 diagnostic image and Hassmic runtime have booted on the test device.
The operator reports that Cheesecake now supports the features that work on Cannoli, including display controls, and that most audio settings use native LIPC.
The display UI includes clock, adaptive brightness, manual brightness, timeout, and text rendering, while Home Assistant now receives a writable Matrix text entity and keeps the text action for automations.
The Firebreak layer and first release image still need device acceptance.

The current stage is to validate the 8349 Firebreak layer on hardware.
The layer policy follows Cannoli's current permissive root model for this stage; privilege reduction remains a later hardening pass.
The older Cheesecake builder also patched stock init triggers using `hassmic.debug.stock`; Firebreak layers leave those triggers stock.
Check normal startup and `stock-online` mode during first layer acceptance.

## Image update and ring resources

The candidate runtime keeps the immutable `/system/hassmic` image as a fallback and stores signed updates and promotion pointers under `/data/local/hassmic/ota`.
A self-tested update can become the data-backed factory version, and boot/network checks can roll back to the prior reached version or the image copy.
Generated ring animations use a persistent `/data` store mounted over `/system/etc/led-resources`.
Neither the update/rollback lifecycle nor the ring-resource mount has been accepted on the product image, so treat them as candidate behavior.

The Firebreak layer route writes the rooted 8349 `system_a`, stock 8349 `boot_a`, and rooted `uboot_a`; slot B becomes recovery.
Keep Firebreak's per-device backup and recovery preconditions for install and restore.

## Build profile

`board.c`, `device.mk`, `kconfig`, `Module.symvers`, and `probe.md5` record the 8349 audio, Pryon, LED-shim, Wi-Fi motion, and kernel ABI inputs.
The module and animation generator results are build/static checks until exercised in the accepted boot image.

Detailed runtime captures and service interface contracts are maintained in the Cheesecake workspace research archive and [`docs/re-displayd-cheesecake.md`](../../docs/re-displayd-cheesecake.md).
