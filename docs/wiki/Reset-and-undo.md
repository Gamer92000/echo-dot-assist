# Reset and undo

How to start over with an Echo while keeping the install (a factory reset), and how to take the install off again,
for now or for good.

> [!TIP]
> **The short version.** To start over, hold the action button for 10 seconds. To get back to a stock Echo for now,
> delete `hassmic.conf` and reboot. Going back to Alexa for good means letting Amazon update the Echo.

- [Factory reset](#factory-reset)
- [Undo the install](#undo-the-install)
- [When something goes wrong](#when-something-goes-wrong)

## Factory reset

Start over, but keep the install. Three ways:

| Where | How |
|---|---|
| **On the Echo** | Hold the action button (the one with the dot) for 10 seconds. At 5 seconds the ring warns you: let go then and nothing happens. Not if you [switched it off](Buttons.md#no-factory-reset-by-the-button). |
| **In Home Assistant** | The "Factory reset" button on the Echo's device page (among its configuration entities). |
| **On the settings page** | **System › When something is wrong › Factory reset…** |

> [!WARNING]
> **Do not hold the button past 20 seconds.** Amazon's own button handler still runs on the Echo, and it has a
> factory reset of its own at 21 seconds. It is stopped only once you [switch the reset by the
> button off](Buttons.md#no-factory-reset-by-the-button), until the Echo restarts.

The Echo Shows have no action button to hold (holding both volume keys pairs Echos there instead): reset them from
Home Assistant or the settings page.

**What is forgotten:**

- Everything the Echo's software keeps in `/data/local/hassmic/state/`: your settings, Home Assistant's encryption
  key, the approved browsers, Bluetooth pairings, Music Assistant's pairing, the key of your [Echo
  network](Several-Echos.md), the note, the plugins and what they kept, your own sounds and light ring designs,
  microWakeWord models, a sign-in to Amazon, and the choices under **Where software comes from**.
- Every saved Wi-Fi network, and a fixed address.
- On the Echo 4, its Thread network.

**What is kept:**

- The install itself and `hassmic.conf`.
- Amazon's extra models (wake words, whisper and sound detection).
- The Echo's name: it is made from the model and the Wi-Fi address, so it never changes.

**What happens next:** the Echo starts as after the install, with the orange spinner on its ring.

1. Set it up again from your phone: [Setting up from a phone](Setting-up-from-a-phone.md).
2. In Home Assistant, delete the Echo's device and add it again.
3. With several Echos, it joins your Echo network again by itself once Home Assistant has added it
   ([Several Echos](Several-Echos.md)).

## Undo the install

| How far | How | What you get |
|---|---|---|
| **For now** | `adb shell rm /data/local/hassmic/hassmic.conf`, then reboot | A stock, unregistered Echo, which updates itself if it gets internet. |
| **For good** | `scripts/install-system.sh --uninstall` | The install taken off the system partition. On the Echo Shows this also wipes the Echo's data, which Amazon's apps need to start again: it starts at Amazon's setup. |
| **All of it** | Reflash the stock firmware from TWRP: step 1 of the model's page | The Echo as it came. The Echo Dot 5 has its own way: [Going back to stock](../../devices/cannoli/README.md#going-back-to-stock), and so has [the one with clock](../../devices/cheesecake/README.md#going-back-to-stock). |

> [!NOTE]
> Going back to Alexa means letting Amazon update the Echo, and an update may close the hole its unlock used. You
> may not be able to install this project on it again.

## When something goes wrong

### Home Assistant shows the Echo unavailable after a reset

The reset forgot Home Assistant's encryption key. Delete the Echo's device in Home Assistant, then add it again once
the Echo is back on your network.

### Holding the action button does not reset the Echo

The reset by the button may be [switched off](Buttons.md#no-factory-reset-by-the-button) on the settings page. Use the
"Factory reset" button in Home Assistant, or switch it on again.

### An Echo Show does not reset when I hold a button

The Echo Shows have no action button to hold. Use the "Factory reset" button in Home Assistant, or **System › When
something is wrong › Factory reset…** on the settings page.
