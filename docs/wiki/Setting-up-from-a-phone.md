# Setting up from a phone

An Echo without a network can get onto your Wi-Fi from the Home Assistant app on your phone, over Bluetooth. It uses
Improv Wi-Fi, the same way ESPHome devices and Home Assistant's Voice Preview Edition are set up.

> [!TIP]
> **The short version.** In the Home Assistant app: **Settings › Devices & services › Add device**, pick the Echo,
> pick your Wi-Fi and type its password. On an Echo that was set up before and lost its network, the app asks you to
> press the action button: press it then, and only then.

- [When the Echo offers it](#when-the-echo-offers-it)
- [A new or reset Echo](#a-new-or-reset-echo)
- [An Echo that lost its network](#an-echo-that-lost-its-network)
- [When the connection ends by itself](#when-the-connection-ends-by-itself)
- [What it cannot do](#what-it-cannot-do)
- [When something goes wrong](#when-something-goes-wrong)

## When the Echo offers it

An Echo that is **not set up** yet shows the orange spinner on its ring until Home Assistant has added it. Not set up
means: just installed, or after a [factory reset](Reset-and-undo.md#factory-reset).

| The Echo | Offers setup over Bluetooth | Needs the action button |
|---|---|---|
| **Not set up**, no network | after 20 seconds without a network | no |
| **Set up**, lost its network (a new router, you moved house) | after 10 minutes without a network | yes, a press |
| **On its network** | no | |

An Echo installed with `scripts/setup.sh` is on your Wi-Fi already. The phone is for a reset, a new network, or an
install by hand. The guided setup of the Echo Dot 5 (with or without clock), the Dot 4 and the Echo 4 lets you choose: type the Wi-Fi on the PC, or give it
from your phone.

## A new or reset Echo

1. In the Home Assistant app: **Settings › Devices & services › Add device**. The Echo shows up by its name.
   Home Assistant also finds it by itself, as "Improv via BLE", when one of its Bluetooth adapters or proxies is in
   range.
2. Pick your Wi-Fi network and type its password. A wrong password is reported back, and nothing is saved.
3. Once the Echo is on the network, Home Assistant discovers it as an ESPHome device: add it. The orange spinner
   stops.

## An Echo that lost its network

An Echo that was set up takes a new network only after a press of its action button. That way nobody passing by can
move your Echo to their network.

1. **Connect with the app first**, as above. The ring then shows that a phone waits for the button.
2. **Press the action button while the ring shows that**, and only when your own app has asked for the button.
3. Pick the network and type its password. One press is good for **one change of network within a minute**; for
   another, press again.

Until you press, the phone gets the Echo's name and can make it identify itself (once a minute), nothing else: not
even the list of networks.

With no phone connected, the action button does what it always does (the music, the assistant). On an Echo Show,
which has no action button, press both volume keys together, briefly.

> [!WARNING]
> **The ring does not tell whose phone waits.** A press while it shows lets whatever is connected over Bluetooth
> change the Wi-Fi once, within that minute. **Press only when your own app has asked for the button.** If your app
> cannot find the Echo, or cannot connect to it, while the ring shows the wait, something else is connected: do not
> press.
>
> Only one device can be connected to the setup at a time. A device in Bluetooth range can stay connected, with the
> ring asking, for as long as the Echo is without its network. More in
> [docs/SECURITY.md](../SECURITY.md#bluetooth).

## When the connection ends by itself

| What happened | What the Echo does |
|---|---|
| **You did not press within a minute and a half** | Home Assistant ends its own connection. The ring stops asking, and asks again when Home Assistant connects again to ask once more. A press while the ring is dark is not for the setup: the Echo starts listening, as on any press. Press when the ring shows the wait. |
| **The phone went quiet** (nothing from it for two minutes, nobody pressed) | The Echo ends the connection and offers the setup again. The phone can connect again at once; Home Assistant does so by itself at its next step. |
| **The change of network worked** | The connection ends a minute later. |
| **The change of network failed** (a wrong password, a network that gives no address) | The Echo goes on offering the setup. Try again from the app. |
| **The network came back by itself** | Once the Echo has been on its network for a minute in all, it ends the connection, however often the phone connects again or the network comes and goes. |
| **Home Assistant added the Echo during the setup** | The connection ends at once, or a minute after the change of network if one was just made over this setup. |

Why the Echo ends the connection when its network is back: otherwise the ring would go on asking for the button, and
the settings page would keep new browsers waiting ([Logging in](Settings-page.md#logging-in)).

The details, for when you watch closely:

- **"A minute on its network"** waits for a change of network that is under way. On an Echo that was set up, a press
  of the button, or asking for the list of networks within the button's minute, starts that minute again.
- **In the minute after Home Assistant added the Echo**, the phone still gets the result of the change, the settings
  page's address, the Echo's name and version, and the identify sound and rainbow once. It gets no list of networks
  and cannot give another one.
- **After that, the Echo counts as set up**: it offers the setup again only after ten minutes without its network,
  and then with the button.
- **Once the Echo is back on its network** and no longer offers the setup, a phone that still connects is turned
  away.

## What it cannot do

- **The password travels unencrypted over Bluetooth.** That is the Improv protocol, the same for every Improv device.
- **No fixed address.** Set one on the settings page afterwards: [A fixed address](Network-and-Wi-Fi.md#a-fixed-address).
- **Not without Bluetooth**: with `-B` in `ARGS` of [hassmic.conf](Advanced.md#hassmicconf), the Echo does not
  offer it.

## When something goes wrong

### The app does not find the Echo

- **Has it been without its network long enough?** 20 seconds for an Echo that is not set up, 10 minutes for one that
  was.
- **Is another device connected to it?** Only one can be at a time. If the ring shows that a phone waits and it is
  not yours, do not press.
- **Bluetooth off?** With `-B` in `hassmic.conf` there is no setup over Bluetooth.

### The ring stopped asking for the button

Home Assistant ended its connection after a minute and a half without a press. Go on in the app: it connects again,
and the ring asks again.

### Pressing the button started the assistant

The ring was dark, so the press was an ordinary one. Wait until the ring shows that a phone waits, then press.

### The Echo does not take the network

A wrong password is reported back in the app, and nothing is saved. A network that gives the Echo no address fails
too. The Echo goes on offering the setup: try again. Which networks it can join:
[Network and Wi-Fi](Network-and-Wi-Fi.md#what-the-echo-can-join).
