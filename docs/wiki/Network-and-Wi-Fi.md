# Network and Wi-Fi

Which Wi-Fi networks the Echo can join, how to move it to another network, how to give it a fixed address, and how it
moves between the access points of a mesh. Setting up Wi-Fi from a phone has
[a page of its own](Setting-up-from-a-phone.md).

> [!TIP]
> **The short version.** WPA2 with a password, or an open network. To move the Echo to another network, use
> **System › This Echo › Wi-Fi › Switch network…** on the [settings page](Settings-page.md): the Echo tries the new
> network first and comes back if it does not work.

- [What the Echo can join](#what-the-echo-can-join)
- [Switching networks](#switching-networks)
- [A fixed address](#a-fixed-address)
- [Moving to a stronger access point](#moving-to-a-stronger-access-point)
- [Does the Echo talk to Amazon?](#does-the-echo-talk-to-amazon)
- [When something goes wrong](#when-something-goes-wrong)

## What the Echo can join

- **WPA2 with a password, or an open network.** A mixed WPA2/WPA3 network joins as WPA2 (tried on an Echo 2). No
  WPA3-only network, no company login (802.1X), no sign-in page (captive portal).
- **No network that requires fast roaming (802.11r)** on the Echo Dot 2 and Dot 3: their Wi-Fi drivers refuse to join
  with it. The Echo 2 probably does the same (not tried). The Echo Dot 5's driver takes it; other models are untried.
- **It must reach Home Assistant, and Home Assistant must reach it**:
  [Home Assistant connection](Home-Assistant-connection.md).
- **Keep exactly one Wi-Fi network saved on the Echo.** Switching networks on the settings page forgets the old ones
  once the new one works.

## Switching networks

Three ways, depending on whether the Echo still has its network:

| The Echo is | How |
|---|---|
| **On its network** (you are moving it, or changing the password) | The settings page, below |
| **Without its network** (a new router, you moved house) | A phone, after 10 minutes without a network: [Setting up from a phone](Setting-up-from-a-phone.md) |
| **To start over** | A [factory reset](Reset-and-undo.md#factory-reset) forgets every network; the Echo then starts as after the install |

### From the settings page

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="img/settings/card-system--this-echo-dark.png">
  <img alt="The This Echo card on the System page: Name, Note, Wi-Fi with a Switch network… button, Network address with Change…, Online updates, Check HTTPS certificates, and the Move to a stronger access point switch." src="img/settings/card-system--this-echo-light.png">
</picture>

1. Go to **System › This Echo › Wi-Fi** and press **Switch network…**.
2. Pick one of the networks the Echo sees, or type a name (for a hidden network).
3. Type the password, before or after picking. Leave it empty for an open network.
4. The Echo tries the new network **without saving it**. It keeps it only once it has an address there and the
   router answers. Otherwise it goes back to the old network within a minute or two, and the page says why.
5. Once the new network works, the Echo forgets the old ones.

**Expect a new address.** Home Assistant finds the Echo again within a few minutes if it can reach that network, and
shows the new address as "Web UI address" on the Echo's device page. Opened at the new address, the settings page asks
you to approve your browser there once more.

## A fixed address

**System › This Echo › Network address**, then **Change…**.

| Choice | What it does |
|---|---|
| **Automatic** (default) | Your router hands the Echo its address (DHCP), as it does for most devices. A reservation in the router keeps it the same, without touching the Echo. |
| **Fixed** | The Echo takes the address you give it: the address, the subnet mask, the router, and one or two DNS servers. They are filled in from what the Echo has now. |

**Pick an address outside the range your router hands out** (its DHCP pool), or two devices can end up with the same
address.

The Echo tries a new address before it keeps it:

1. If another device already answers at that address, it refuses at once.
2. Otherwise it takes the address and waits up to 30 seconds for the router to answer there.
3. Then it waits up to two minutes for something to reach it there: the settings page, which asks at the new address
   by itself, or Home Assistant, which finds it again by its announcement on the network.
4. Only then is the address kept. Otherwise the Echo goes back to what it had (the fixed address before, or
   Automatic), and the page says why.

Going back to **Automatic** works the same way. The router may then hand out another address; the page finds the
Echo through your other Echos when it can. It cannot if you opened it under a name of your own (a proxy, your router's
name for the Echo) or at a VPN's address: look in Home Assistant then, under **Web UI address**.

What else to know:

- **A fixed address belongs to its Wi-Fi network.** Switching to another network goes back to Automatic (a switch
  that fails comes back to the fixed address). A factory reset forgets it.
- **On the Echo Dots and the Echo 2** the Echo uses Amazon's own static address mode of its firmware in place of
  asking the router. After a restart it takes an address from the router for a few seconds before its fixed one is
  back.
- **On the Echo Shows and the Echo Input** it uses Android's own IP settings for that network, which Android keeps
  by itself.
- **The guided setup** (`scripts/setup.sh`) asks for a fixed address just before the install, and sets it the same
  way once the Echo runs. Your PC is what reaches the Echo at the new address then, so it should be on the Echo's
  network.
- **Setup from a phone cannot carry an address.** Set one on the settings page afterwards.

## Moving to a stronger access point

Where your Wi-Fi has several access points under one name (a mesh, or a router with repeaters), the Echo moves to a
stronger one when its signal stays weak.

**System › This Echo › Move to a stronger access point**, on by default. On the Echo Dots, the Echo 2 and the Echo 4:
there Amazon's Wi-Fi service is stopped, and the Wi-Fi client that is left does not look around while it is
connected. Without this setting such an Echo stays on the access point it joined, however weak, until the link
breaks. The Echo Shows and the Echo Input move by themselves (Android's Wi-Fi service does it).

How it decides:

1. **The signal stays under -70 dBm for 30 seconds.**
2. **It asks the access point where to go**, if the access point takes such questions (802.11v, often called
   "BSS transition" in a router's settings).
3. **It looks for itself.** The first time it scans every channel, which takes it off its own channel for 3 to 6
   seconds. After that it scans only the channels your network was seen on (half a second). It does so once a
   minute while the signal stays weak, then less often (up to every 5 minutes) while it finds nothing stronger, as
   with a single router far away.
4. **It moves only to an access point at least 8 dB stronger, and no weaker than -67 dBm.** The move takes about a
   quarter of a second, and the Echo keeps its address.
5. **If the new access point does not take it within 5 seconds**, the Echo goes straight back to the one it came
   from. That access point is then left alone for 10 minutes, twice as long each time it refuses again. Each access
   point counts on its own: a repeater's two bands are two.

The **Wi-Fi** row on the System page shows the access point the Echo is on (its band and signal) and its last move.
The log says `Wi-Fi moved to ...` for each one.

Fast roaming (802.11r) is not used for these moves.

**Watching the signal in Home Assistant:** switch on **Features › Wi-Fi signal**. It adds the signal as a sensor:
around -50 dBm is excellent, -70 fair, under -80 poor.

## Does the Echo talk to Amazon?

Not by itself. The Echo's firewall lets Amazon's programs reach only your local network, and Amazon's firmware updates
never get out.

- The Echo's own software (hassmic) may reach any address: it fetches replies and media from wherever Home Assistant
  and Music Assistant point it, and online updates from GitHub.
- It talks to Amazon only when you ask it to: **Models › Download from Amazon** on the settings page signs in to your
  Amazon account and fetches wake words and models ([Models](Settings-page.md#models)). While it is signed in, the
  Echo shows up in your Alexa app.
- DNS lookups go to the servers your router hands out.
- The Echo Shows and the Echo Input no longer look up Amazon's captive portal check, since 2026-11-17
  ([issue #189](https://github.com/Gamer92000/echo-dot-assist/issues/189)).

The whole security model: [docs/SECURITY.md](../SECURITY.md).

## When something goes wrong

### The Echo does not join the new network

The switch came back to the old network, and the page says why. Check:

- **The kind of network**: WPA2 or open only. No WPA3-only, no company login, no sign-in page. On the Echo Dot 2
  and Dot 3 (probably the Echo 2 too), no network that requires fast roaming (802.11r).
- **The password**: typed again, exactly.
- **The address**: the Echo keeps a network only once the router hands it an address and answers.

### The address changed and the page is gone

After a switch the Echo usually gets a new address. Home Assistant shows it as "Web UI address" on the Echo's device
page within a few minutes. To keep one address for good, use [a fixed address](#a-fixed-address) or a reservation in
your router.

### The fixed address was not kept

The page says why. The usual reasons:

- **Another device already answers at that address.** Pick one outside your router's DHCP pool that nothing uses.
- **Nothing reached the Echo there within two minutes.** Keep the settings page open while it tries (it asks at the
  new address by itself), and check that the subnet mask and router fit your network.

### The Echo stays on a weak access point

- **Is Move to a stronger access point on?** (System page, on by default.)
- **An Echo Show or the Echo Input** moves by itself through Android, not by this setting.
- **It moves only to an access point at least 8 dB stronger and no weaker than -67 dBm.**
- **It keeps going back** to where it was: the new access point did not take it within 5 seconds. That access
  point is then left alone for 10 minutes, twice as long each time it refuses again.

### Unreachable for hours, though the router lists it as connected

Some access points (seen on an eero mesh) stop passing anything to one Echo while it stays connected: nothing
reaches it, not even a ping, and Home Assistant shows it as unavailable. Only a restart used to end it.

The Echo Dots, the Echo 2 and the Echo 4 now notice this by themselves. Once Home Assistant has not been connected for 5
minutes, the Echo pings your router, the address Home Assistant last came from, and devices it has other
connections with (Music Assistant, for example). One that ignores pings is asked in a way that every device
answers (ARP). If none answers, it leaves the Wi-Fi and joins it again at once,
which takes 2 to 4 seconds and keeps its address. If any answers, the Wi-Fi works and the Echo leaves it alone:
Home Assistant is restarting or away.

While Home Assistant stays away it looks again after 10, 20 and 40 minutes, then every hour. The log says what it
did, in lines that start with `netwatch: no Home Assistant for a while`.

### Off the Wi-Fi until it is restarted

An Echo that loses its Wi-Fi joins again by itself as soon as it can. If it has not after a minute, the Echo Dots, the
Echo 2 and the Echo 4 start Amazon's Wi-Fi service again to help. The log then says
`netwatch: off the network for 60 s, its address kept (wpa_state ...)`, or `netwatch: no address for 60 s`.

If it still stays away with the router in reach, unplug it for 10 seconds, and please report it with these lines of the
log: it is kept across the restart.

### adb over Wi-Fi does not connect

See [adb over Wi-Fi](Advanced.md#adb-over-wi-fi).
