# Thread and Zigbee

The **Echo 4** has a Thread and Zigbee radio (a Qorvo GP712). With this project it can be a Thread border router, a
Zigbee coordinator, a router for either network, or just the radio for a host of your own. This page says what each
choice does and what you set up in Home Assistant. Only the Echo 4 has this radio.

> [!TIP]
> **The short version.** On the settings page's **Thread & Zigbee** page, pick Thread or Zigbee and a role.
> - **Zigbee coordinator**: ZHA finds the Echo by itself (Settings › Devices & services).
> - **Thread border router**: add the **OpenThread Border Router** integration with the address the page shows,
>   `http://<echo>:28933`.
>
> The Zigbee stack is new: try a device or two before you move a whole network.

- [What the radio can be](#what-the-radio-can-be)
- [Thread](#thread)
- [Zigbee](#zigbee)
- [The radio program](#the-radio-program)
- [Who may connect](#who-may-connect)
- [What it cannot do yet](#what-it-cannot-do-yet)
- [When something goes wrong](#when-something-goes-wrong)

## What the radio can be

Amazon's own Thread border router, its Thread service and its Zigbee hub are stopped on every Echo 4 with this
project, whatever you choose here. The radio does one thing at a time (it has one channel): **Thread & Zigbee ›
Radio › Thread and Zigbee radio** picks Off, Thread or Zigbee, then **Thread role** or **Zigbee role** picks what
the Echo is on that network.

| Choice | What runs on the Echo | What you set up in Home Assistant |
|---|---|---|
| **Off** (default) | nothing | nothing |
| Thread, **Border router** (default for Thread) | a Thread border router of its own (OpenThread's, built for the Echo). It runs a Thread network, or joins yours, and routes it onto your Wi-Fi. | the **OpenThread Border Router** integration ([below](#thread-border-router)) |
| Thread, **Router** | one more router of a Thread network another border router runs: it extends that network's reach near the Echo | nothing: give the Echo that network's dataset on the page |
| Thread, **Remote radio** | only the radio, for a border router of your own on another machine | nothing in Home Assistant itself: your border router takes the radio ([below](#the-radio-program)) |
| Zigbee, **Coordinator** (default for Zigbee) | a Zigbee network of its own, run by a Zigbee stack written for the Echo, which answers as a ConBee II does | **ZHA** finds it by itself; or **Zigbee2MQTT** ([below](#zigbee-coordinator)) |
| Zigbee, **Router** | one more router for a Zigbee network another coordinator runs (ZHA's, Zigbee2MQTT's, a Hue bridge's) | open joining on that network ([below](#zigbee-router)) |
| Zigbee, **Remote radio** | only the radio, for Zigbee2MQTT's experimental zoh adapter | Zigbee2MQTT 2.1.3 or later: `serial: port: tcp://<echo>:28934`, `adapter: zoh` |

The page has three cards: **Radio** (the settings), **On the Echo** (what runs now, with its buttons) and **How to
use it** (the addresses to enter in Home Assistant).

## Thread

### Thread border router

1. Choose **Thread** and **Border router** on the **Thread & Zigbee** page.
2. In Home Assistant: **Settings › Devices & services › Add integration › OpenThread Border Router**, with the URL
   the page shows: `http://<echo>:28933`.
3. The Echo then appears in the Thread integration, and Matter devices on Thread commission through it.

A border router added to Home Assistant with no network yet gets Home Assistant's preferred network, or makes a new
one, from the integration itself.

### The Thread network on the page

With Thread, **On the Echo** shows the network the Echo is on (its name, channel, how many routers), and these
buttons:

| Button | What it does |
|---|---|
| **New network…** | a Thread network of its own, with a random key |
| **Join a network…** | paste a network's dataset. In Home Assistant: **Settings › Devices & services › Thread › Configure**, the network's ⋮ menu. It goes to the Echo sealed, as a Wi-Fi password does, and the Echo never shows it again. |
| **Leave…** | leaves the network |
| **Share…** (row **Share the network**, border router only) | shows a 9-digit code for 2 minutes that a phone's Thread app (Google Home, Apple Home) can use to take the network, so the devices it adds join it. The network's key itself stays on the Echo. |

### What the border router does

It has the features of Thread 1.4:

- it routes between Thread and your home network;
- it registers the devices' services for Home Assistant;
- it carries Thread over the Wi-Fi to other border routers (TREL);
- it carries Thread's multicast across your network (Matter groups).

Three more are off until you switch them on, in the **Radio** card:

| Setting | What it does |
|---|---|
| **Thread devices reach IPv4 (NAT64)** | Thread devices can reach IPv4 addresses, the internet included, through the Echo. Matter devices need none of it to work with Home Assistant. Border router only. |
| **Thread network's prefix from your router** | Where your router hands out IPv6 prefixes, the Thread network gets one of them instead of a private one, so its devices are addressed like the rest of your home. Border router only. |
| **Sleepy devices on a schedule (CSL)** (experimental) | Sleepy devices that wake at moments of their own can use the Echo as their parent ([below](#sleepy-devices-on-a-schedule)). Border router or router, with our radio program. |

### Thread address prefix (OMR)

Leave this on **Automatic** for a single border router. With several, if the router supplying the prefix
goes away, the Thread network can pick a new one. Devices and controllers can keep using the old addresses
for a while. Sharing one off-mesh-routable (OMR) prefix can help keep those addresses reachable.

1. In **Radio**, choose **Thread** and **Border router**. Leave **Thread network's prefix from your router**
   off. That switch asks the LAN router to delegate a prefix over DHCPv6. To keep the private prefix already
   in use, look in the separate **On the Echo** card under **Thread address prefix (OMR)**.
2. Choose **Use current network prefix**. Check the Thread network name, extended PAN ID and private
   `/64` in the confirmation, then choose **Save prefix**. **Cancel** leaves the setting alone.
   The Echo reads the prefix from Thread. This works without a specific brand of border router.
3. Check for **applied** and compare with **network uses**. After a restart the Echo can show **applied**
   first. Allow about 30 seconds for the network prefix to appear. Repeat with the same
   prefix on each border router that supports it. This setting affects this Echo alone. Thread can still
   favour a different prefix. Check that devices answer through each router before relying on failover.

The button appears once the Echo has joined and reports a private prefix that it hasn't already saved
for this network. If the network or reported prefix changes during confirmation, review the new value
and try again. To choose a different prefix, select **Enter manually…** or **Change…**. Use an IPv6
network starting with `fd` and ending in `/64`, with all host bits zero. Keep it separate from the LAN,
other Thread networks and the mesh-local prefix. **Changing it can interrupt access until devices
register their new addresses.**

The Echo remembers one prefix for the network's extended PAN ID. On startup it checks the ID and applies
the matching prefix before resuming Thread. Another network uses automatic selection. Prefix delegation
takes priority while enabled. Choose **Change… → Use automatic** to forget the saved prefix, including if the Echo
is stuck waiting for the border router. No need to leave the network, edit the dataset or pair devices again.

### Sleepy devices on a schedule

Some Thread 1.2 and later sensors sleep and wake for a moment at known times of their own (this is called CSL), so
their parent must send to them at exactly those moments. The Echo's radio chip cannot do that as Amazon set it up.

With **Sleepy devices on a schedule (CSL)** on, the Echo loads a kernel module of its own. It gives the radio
program the chip's own clock and makes the chip answer those devices with the acknowledgements they expect, and the
border router sends at their moments.

- The row **Sleepy devices (CSL)** in **On the Echo** says whether it is on, or why not (the module could not hook
  the radio driver, a firmware this build does not know).
- Tried with one sleepy device (an nRF52840 board on Nordic's OpenThread, waking every 500 ms): every message
  reached it, in about a quarter of a second each on average (it hears only at its moments).
- Off, those devices pick another parent, as before. Routers and ordinary sleepy devices are not affected either way.

## Zigbee

### Zigbee coordinator

The Echo runs a Zigbee network of its own, with a Zigbee stack written for it (not Amazon's;
[zigbee.md](../zigbee.md) has how it works). It answers as a ConBee II does.

- **ZHA** finds it by itself: **Settings › Devices & services** shows it as discovered.
- **ZHA by hand**: ZHA, "Enter manually", radio type **deCONZ**, serial port `socket://<echo>:28935`.
- **Zigbee2MQTT**:

  ```yaml
  serial:
    port: tcp://<echo>:28935
    adapter: deconz
  ```

### Zigbee router

The Echo joins a Zigbee network another coordinator runs (ZHA's, Zigbee2MQTT's, a Hue bridge's) and relays for the
devices near it.

1. Choose **Zigbee** and **Router** on the **Thread & Zigbee** page.
2. Within a minute, open joining on that network ("Add device" in ZHA).
3. It shows up as "hassmic Echo 4 Zigbee router".

It joins the network you pick on the page from those it heard, or else the first that lets it. **Join this one**
keeps it to that network (it leaves another it is on).

**Green Power switches**: battery-less switches (Friends of Hue, Hue Tap) in the Echo's range reach ZHA through it.
To add one: "Add device" in ZHA, then press the switch near the Echo.

### The Zigbee network on the page

With Zigbee, **On the Echo** shows:

- the network: channel, PAN ID, and how many devices and children;
- for a coordinator, whether a host (ZHA or Zigbee2MQTT) is connected;
- for a router, whether the trust center gave the Echo a key of its own, and the networks it heard;
- **Allow joining (3 min)**: opens the network for new devices for 3 minutes;
- for a router, **Leave the network…**, to leave and look for another.

### A new network key

The coordinator's **New network key…** gives the network a new key: every device gets it, and the network switches
20 seconds later.

> [!WARNING]
> Make a new backup in ZHA afterwards: **Settings › Devices & services › Zigbee › Configure › Create backup**. Until
> then a restart of Home Assistant reports changed radio settings: keep the radio's settings, never restore the older
> backup.

### ZHA backups

ZHA's backup restores onto the Echo's coordinator (tried with the Echo's own backup). A backup of another
coordinator (a ConBee, a SkyConnect) has not been tried yet.

## The radio program

Under Thread and Zigbee runs the **radio program**, chosen with **Radio › Radio program**:

| Choice | What it is |
|---|---|
| **Ours (Thread 1.4)** (default) | OpenThread's radio program, on Qorvo's own library for the chip. It has the transmit security and timing that Thread 1.2 and later ask of a radio. |
| **Amazon's** | the one in the Echo's firmware, which lacks both. |

Where ours keeps failing, the Echo switches to Amazon's by itself until it restarts, and the page says so (the
**Radio program** row in **On the Echo**).

**A border router of your own** (Thread remote radio):

- Home Assistant's OpenThread Border Router add-on refuses a radio without transmit security and timing, so it
  needs our program. Whether it takes the Echo's radio with it has not been tried yet.
- A border router on the Echo itself is the better way anyway: the radio's timing stays on the Echo, where Wi-Fi's
  delays do not reach it.
- For otbr-agent of your own, on that machine:

  ```sh
  socat pty,link=/dev/ttyEcho,raw tcp:<echo>:28934
  ```

  and the radio URL `spinel+hdlc+uart:///dev/ttyEcho` (add `?skip-rcp-compatibility-check` with Amazon's program).

## Who may connect

The border router's interface (port 28933), the radio (28934) and the Zigbee coordinator (28935) let in only:

- the address Home Assistant's ESPHome connection to this Echo comes from, and
- one more address you can name on the page, **Also let in**: Zigbee2MQTT or a border router on another machine.

Whoever reaches the border router's interface can read the network's key; whoever reaches the coordinator runs the
Zigbee network.

## What it cannot do yet

- **Sleepy devices on a schedule**: as Amazon set it up, the Echo 4's radio chip cannot answer Thread 1.2's newer
  frames with the acknowledgements they need (enhanced acks). A device that sleeps on a schedule of its own (CSL, a
  few Thread 1.2+ sensors) then picks another parent, unless
  [Sleepy devices on a schedule (CSL)](#sleepy-devices-on-a-schedule) is on. Routers and ordinary sleepy devices are
  not affected.
- **The Zigbee stack is new.** It has been tested with Home Assistant's own ZHA libraries and Zigbee2MQTT's, against
  Zigbee2MQTT's own Zigbee stack, and on the Echo's radio, but not yet with Zigbee devices of other manufacturers
  joining it. Try it with a device or two before you move a whole network. What it leaves out (Green Power switches
  that need an answer from the proxy, among a few others) is in [zigbee.md](../zigbee.md).
- **The radio over the network is sensitive to timing**: a remote radio on a Wi-Fi with long delays loses frames,
  and a host that loses its connection sends nothing until it reconnects.
- **A factory reset** forgets the Thread network along with everything else.

## When something goes wrong

### Home Assistant's OpenThread Border Router add-on refuses the Echo's radio

With **Amazon's** radio program it lacks the transmit security and timing the add-on asks for: choose **Ours** in
**Radio › Radio program**. Better still, let the Echo be the border router itself
([The radio program](#the-radio-program)).

### The page says Amazon's radio program runs, though ours is chosen

Ours kept failing, so the Echo switched to Amazon's until it restarts. Restart the Echo to try ours again, and look
in the log ([Reading the log](Reading-the-log.md)) for why it failed.

### A sleepy Thread sensor picks another parent

It sleeps on a schedule of its own (CSL). Switch on
[Sleepy devices on a schedule (CSL)](#sleepy-devices-on-a-schedule), and check the **Sleepy devices (CSL)** row says
it is on.

### ZHA reports changed radio settings after a restart

You gave the network a new key and have not made a new backup since. Keep the radio's settings, never restore the
older backup, and make a new one ([A new network key](#a-new-network-key)).

### ZHA or Zigbee2MQTT cannot connect

Only Home Assistant's address and the one under **Also let in** may connect ([Who may connect](#who-may-connect)).
Zigbee2MQTT on another machine needs its address there.

### A remote radio loses frames

The radio over Wi-Fi is sensitive to timing. Use the Echo as border router or coordinator itself, or a better Wi-Fi
connection.

### The Thread network is gone after a factory reset

A factory reset forgets it. Join it again with its dataset (**Join a network…**), or make a new one.
