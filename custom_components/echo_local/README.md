# Echo Local

A Home Assistant integration for Echos running hassmic. Copy `custom_components/echo_local` into Home Assistant's
`config/custom_components/` (or add this repository to HACS as an integration) and restart Home Assistant.

**Adding an Echo.** Echos announce themselves: Settings › Devices & services lists each one as "Echo Local" under
Discovered. Press **Add**, then the Echo's action button (on an Echo Show: both volume keys together) within a minute,
then **Submit**. That is the only press. Echo Local then sets up, each once:

- **ESPHome**: the Echo in Home Assistant's ESPHome integration (voice satellite, media player, every entity). Home
  Assistant hands Music Assistant the Echo's pairing token, and Music Assistant pairs with it by itself.
- **Drop In by voice**: hassmic's blueprint (`blueprints/automation/hassmic/drop_in.yaml`) and an automation of it,
  "Echo Drop In by voice", in `automations.yaml`. Delete the automation to do without it; Echo Local does not add it
  back unless you press **Set up again**.
- **Kiosk Satellite** (an Echo Show where `scripts/kiosk-install.sh` installed it): the app's remote admin switched on
  with a password Echo Local keeps (the Echo's root does that: the app takes a password from outside only through the
  adb shell), then, through the app's own API on port 2324, Home Assistant's address, a login of a Home Assistant user
  made for this Echo ("<Echo> kiosk", local only, not an administrator unless the options say so; removed with the
  entry), and the app's voice assistant off: the Echo is the voice satellite. The options (Configure) say which
  dashboard it starts on, or switch this off.

**The panel.** The sidebar's **Echo Local** (administrators) lists the Echos and shows each one's own settings page,
with what was set up above it and **Set up again**. A browser that opens the page there is let in by Echo Local, so
no browser waits for the Echo's button. The page comes through Home Assistant (`/api/echo_local/ui/<session>/`, as an
add-on's ingress), so it shows over HTTPS, from outside your network and in the Home Assistant app too: a session is
an administrator's, for one Echo, and ends after 12 hours unused or when Home Assistant restarts. The frame is
sandboxed in an origin of its own: the Echo's page reaches nothing of Home Assistant's, and makes a new browser key
at each load, which the panel lets in. Kiosk Satellite's own admin on an Echo Show's Screen page comes through Home
Assistant too (`/api/echo_local/ks/<session>/`): Home Assistant logs in to it for the page, with the password it set,
and keeps that login itself. Calls from the page
to your other Echos still go to them directly (plain HTTP: not from a page opened over HTTPS). **Open in a tab** opens
the Echo's own address.

**Drop In from a dashboard.** The card "Echo Drop In" (`type: custom:echo-local-call-card`, `echo: echo-show-5-5695c4`,
the Echo's node as the panel lists it) calls the Echo through Home Assistant: its sound here, your microphone there,
muted until you press Unmute (which needs Home Assistant over HTTPS or the app). It rings or connects as the Echo's
"Drop In answers" setting says, and ends from either side. Administrators only, unless the Echo's options have
"Anyone in Home Assistant may drop in on this Echo" on; the users Echo Local makes for Echo screens get no call.

**The Echo's key.** Echo Local keeps the Echo's own key from the moment its button let Home Assistant in, and talks to
no device that answers with another: a device announcing itself as that Echo does not move the entry. After a factory
reset (a new key) the entry asks for the button again.

**What travels how.** Echo Local talks to the Echo's settings page API as an approved browser does: every request and
answer signed, Kiosk Satellite's password sealed, a call's sound sealed both ways under keys of that call's. Kiosk Satellite's own API is plain HTTP (its "Use HTTPS" is off by
default): its login token and the Home Assistant token Echo Local gives it cross your network as they would from
the app's own admin page.

Tests: `tests/ha_real_echo_local.py` (a real Home Assistant, build/ha-venv; `make DEVICE=checkers build/hassmic-host`
copied to `build/hassmic-host-checkers` for the Kiosk Satellite part).
