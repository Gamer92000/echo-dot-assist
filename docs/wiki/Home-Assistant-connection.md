# Home Assistant connection

What to do when Home Assistant does not find the Echo, loses it, or the Echo does nothing when you talk to it. What
the Echo looks like in Home Assistant once it works is on [In Home Assistant](In-Home-Assistant.md).

> [!TIP]
> **The short version.** Use Home Assistant 2026.8 or later, and check that Assist works in the Home Assistant app
> first. If Home Assistant does not find the Echo by itself, add it by hand: ESPHome, the Echo's IP address, port
> 26053. Then pick an Assist pipeline on the Echo's device page.

- [What the Echo needs](#what-the-echo-needs)
- [When something goes wrong](#when-something-goes-wrong)

## What the Echo needs

- **Home Assistant 2026.8 or later**, with a working Assist pipeline. Try it in the Home Assistant app first: if it
  does not work there, it will not work on the Echo either.
- **The ESPHome integration.** To Home Assistant, the Echo is an ESPHome device on port 26053, unless you set it to
  Wyoming ([ESPHome or Wyoming](Advanced.md#esphome-or-wyoming)).
- **The network both ways**: Home Assistant reaches the Echo on TCP port 26053, and the Echo reaches Home Assistant
  on port 8123.
- **An Assist pipeline picked** on the Echo's device page in Home Assistant.

## When something goes wrong

### Home Assistant does not find the Echo

Home Assistant finds the Echo by the announcement the Echo sends on your network (mDNS). Such announcements do not
cross subnets or VLANs. Add the Echo by hand:

1. In Home Assistant, **Settings › Devices & services › Add integration › ESPHome**.
2. Enter the Echo's IP address and port **26053**.

**Finding the Echo's address:** the setup shows it at the end; your router lists it among its devices; or run
`adb shell ifconfig wlan0` with the Echo on USB.

The Echo names itself after its model and the end of its Wi-Fi MAC address, for example "Echo Dot 3 5695c4". Give it
your own name in Home Assistant.

### The wake word and the button do nothing

Most likely the Echo has no connection to Home Assistant. The ring then shows a short error animation. (It can
also show this by itself: [When Home Assistant is away](Light-ring.md#when-home-assistant-is-away).) Look in the
log ([Reading the log](Reading-the-log.md)) for these lines. The first two are detail: switch on **Requests and
wake words in detail** and **Network and links in detail** (System page, **What the log keeps**) and try again.

| Log line | Means |
|---|---|
| `wake: ALEXA type=2` | The Echo heard you. |
| `client connected`, then `voice assistant: subscribed` | Home Assistant is there and listening. |
| `wake word: no Home Assistant link, nothing started` | No connection to Home Assistant. |
| `wake word: a client is linked, no voice assistant running, nothing started` | Something is connected, but Home Assistant's voice assistant is not: no Assist pipeline picked, or the connection is another program's (ESPHome's dashboard reading the log). After Wi-Fi trouble it can also be Home Assistant itself: its connection came up, but setting up the voice assistant on it timed out. Reloading the Echo in Home Assistant brings it back: **Settings › Devices & services › ESPHome**, the ⋮ menu of the Echo's entry, **Reload**. |
| `esphome: a client took nothing for 15 s, link closed`, or `esphome: a client takes too little (1 MB waits for it), link closed` | Home Assistant stopped taking what the Echo sent, or took it too slowly, mostly because of Wi-Fi. It connects again by itself. |
| nothing after the last `client disconnected` (detail: Network) | No connection to Home Assistant. |

What to check:

1. **The Echo's address** in Home Assistant is still right.
2. **Home Assistant reaches the Echo** on TCP port 26053, and **the Echo reaches Home Assistant** on port 8123.
3. **Exactly one Wi-Fi network** is saved on the Echo.
4. **An Assist pipeline is picked** on the Echo's device page.

### Invalid encryption key

This happens after a factory reset of the Echo, or when something else set a key on it first. Remove the Echo's
key, over USB or after `scripts/adb-wifi.sh <echo-ip>` ([adb over Wi-Fi](Advanced.md#adb-over-wi-fi)):

```sh
adb shell rm /data/local/hassmic/state/api_key
adb shell reboot
```

Then delete the device in Home Assistant and add it again.

### "Home Assistant could not give this Echo its encryption key"

Home Assistant gives the Echo its encryption key the first time it connects. Versions before 2026.8 send it over
the unencrypted connection, where anyone on your network could read it, so the Echo refuses it. The log says
`encryption: key change refused`.

Voice works all the same, but:

- the connection stays unencrypted;
- the Echo's clock is not set ([next problem](#the-clock-is-wrong-certificates-are-not-yet-valid));
- plugins' switches and the Sendspin pairing token wait for the key.

**Update Home Assistant**: it gives the key the next time it connects. Or set a key yourself:
[The encryption key](In-Home-Assistant.md#the-encryption-key).

### The clock is wrong, certificates are "not yet valid"

An Echo Dot has no battery for its clock: after a power cut the clock starts at 1970. Only Home Assistant sets it,
over the encrypted connection, once it has given the Echo its key (unless you switch on Time from the internet,
below).

Until then every certificate looks "not yet valid", and these fail:

- online updates and the plugin index;
- "Download from Amazon";
- `https://` media, and Music Assistant over `https://` or `wss://`.

The log stamps its lines with `boot+` seconds instead of the time. Two minutes after a start without the time, every
page of the settings page shows a red warning.

What to do:

- **Fix the encryption key** ([above](#home-assistant-could-not-give-this-echo-its-encryption-key)). The clock
  follows the next time Home Assistant connects.
- **Over Wyoming, or where Home Assistant cannot give a key**: switch on **System › Time › Time from the internet**,
  which asks a time server ([Time from the internet](In-Home-Assistant.md#time-from-the-internet)).

### Unavailable after a new address

When your router gives the Echo another address (or you switch it to another Wi-Fi network), Home Assistant finds it
again by itself, within about two minutes.

Why it takes that long: Home Assistant ignores the Echo's announcement while it still holds the old connection, for
90 seconds. So the Echo announces itself again after 100 seconds without Home Assistant, then less and less often,
at most every 30 minutes.

To keep the address the same, give the Echo a reservation in your router, or a
[fixed address](Network-and-Wi-Fi.md#a-fixed-address).

### Unavailable after a restart, with an IPv6 address as host

Before 2026-12-18 an Echo could come back from a restart as unavailable, with Home Assistant showing a long address
with colons (an IPv6 address such as `fdde:…:fefd:1725`) as its host in **Settings › Devices & services › ESPHome**.
The Echo announced itself on the network before it had its usual address, and Home Assistant kept the only other one
it saw. The Echo does not answer there.

Updates since then announce only the usual address. An Echo that is stuck like this gets its usual address back in
Home Assistant by itself, within a few minutes of the update. To fix it at once, restart the Echo once more.

### The orange spinner does not stop

The orange spinner means "not set up yet": the Echo waits for Home Assistant to add it. It stops as soon as Home
Assistant's voice assistant has connected to the Echo.

- On the network: add the Echo in Home Assistant ([above](#home-assistant-does-not-find-the-echo)).
- Not on the network: set it up from a phone, see [Setting up from a phone](Setting-up-from-a-phone.md).

### "Allow the device to perform Home Assistant actions"

An option in the Echo's ESPHome settings in Home Assistant: **Settings › Devices & services › ESPHome**, the Echo,
**Configure**. It is off by default and not needed for voice. A few features use it:

- the spoken "Connected to <phone>" when a phone connects over Bluetooth (without it you hear only the chime;
  [Music from a phone](Music-from-a-phone.md));
- handing the Echos' shared key to a new Echo when Home Assistant's Tags integration is missing
  ([Several Echos](Several-Echos.md#when-something-goes-wrong)).
