# Kiosk Satellite

On an Echo Show (the Echo Show 5 and Echo Show 8, both generations), the Android app
[Kiosk Satellite](https://kiosksatellite.com/) can show a Home Assistant dashboard on the screen while the Echo stays
the voice satellite. This page covers installing it, what the Echo does for it, its four switches on the settings
page, and removing it. The Echo's own screen is on [Echo Show](Echo-Show.md).

> [!TIP]
> **The short version.** It is optional. The guided setup offers it; on an Echo already installed, run
> `scripts/kiosk-install.sh [echo-ip]` on your PC. Then set the app up from your PC at `http://<echo-ip>:2324`, and
> set its remote admin password. Turn the app's own voice assistant off.

- [Installing it](#installing-it)
- [What the Echo does for it](#what-the-echo-does-for-it)
- [Its switches on the settings page](#its-switches-on-the-settings-page)
- [Removing it](#removing-it)
- [Trust it like adb](#trust-it-like-adb)
- [Tablets with Kiosk Satellite beside your Echos](#tablets-with-kiosk-satellite-beside-your-echos)
- [When something goes wrong](#when-something-goes-wrong)

## Installing it

1. **Install the app.** The guided setup offers it ([Install and setup](Install-and-setup.md)). On an Echo that is
   already installed, run `scripts/kiosk-install.sh [echo-ip]` from the project's folder on your PC: with the Echo
   on USB, leave out the address; with its address, the script opens adb over Wi-Fi for 30 minutes by itself, with
   the key the installer made ([adb over Wi-Fi](Advanced.md#adb-over-wi-fi)). It installs the newest Kiosk Satellite
   and Simple Keyboard (an open-source keyboard: the Echo has none, and the app's setup has text fields).
2. **Set it up from your PC** at `http://<echo-ip>:2324`.
3. **Set its remote admin password** there: that page is open to your network.
4. **Turn the app's own voice assistant off.** The Echo is the voice satellite, and only one app can use the
   microphone.

Do not make Kiosk Satellite Android's home app (its launcher).

## What the Echo does for it

- **It opens the app** within seconds of the install, and again whenever it ends: after a crash, after its own
  update, after a boot. Allow up to a minute.
- **It is the home app** of the Echo's screen: the screen's [home app](Echo-Show.md#the-home-app) setting can pick
  another. The menu you pull down from the top edge leaves the app for the face or the music, and its **Home**
  brings the app back.
- **It gets its permissions without asking** (storage, location, overlay, settings, usage stats, device admin),
  since nobody is there to answer.
- **Its web page (port 2324) and its Home Assistant interface (port 6053)** are reachable from private addresses on
  your network.
- **Its updates install by themselves.**
- **Its own adaptive brightness is switched off**, so the Echo's brightness settings set the screen
  ([Brightness](Echo-Show.md#brightness)).

## Its switches on the settings page

Once the app is installed, four rows appear on the settings page under **System › This Echo**:

| Setting | Default | What it does |
|---|---|---|
| **Kiosk Satellite internet access** | on | Only that app gets out to the internet, for its updates and outside pages. Off: your network only. |
| **Kiosk Satellite microphone** | off | For an app plugin that talks, such as a doorbell. In the plugin pick "Voice communication": "Automatic" and the other sources give silence. The wake word keeps working during such a call. Tried on the Echo Show 8 (2nd gen); on the other Shows it is new and untried. |
| **Kiosk Satellite camera** | off | Needed to scan a QR code on the Echo. The Home Assistant token can also be pasted from a PC at `http://<echo-ip>:2324`. |
| **Kiosk Satellite DLNA renderer** | off | Phones and media servers on your network find the app's DLNA renderer and play on the Echo. |

Turning the microphone or the camera off closes the app for a moment.

**The DLNA renderer**, in more detail:

- Switch the renderer on in the app too: it is off there by default.
- The Echo's firewall then admits the port the app names under Settings › DLNA Renderer › Server port, from private
  addresses only, and only while the app listens there. It closes it when the renderer stops. A port you type in the
  app works too.
- DLNA has no password: anyone on your network can play on the Echo while this is on.

## Removing it

Run `scripts/kiosk-install.sh --uninstall [echo-ip]` on your PC.

- A plain `adb uninstall` fails, because the Echo made the app a device admin; the script takes that off first.
- Simple Keyboard stays installed.
- The Echo's own screen shows again, and ports 2324 and 6053 close.
- The app's own setup goes with it, the Home Assistant login included: installed again, it starts from the beginning.

## Trust it like adb

The Echo's update helper runs the app's own code as Android's shell user. The switches above set Android's
permissions, but an app that wanted to could get past them. Install only an app you trust;
[SECURITY.md](../SECURITY.md) has the detail.

## Tablets with Kiosk Satellite beside your Echos

Kiosk Satellite on tablets elsewhere in the house is another matter: to have Echos and tablets that listen for the same
wake word answer only once between them, see
[Several Echos](Several-Echos.md#together-with-kiosk-satellite-tablets).

## When something goes wrong

### The app does not open

The Echo opens it within seconds of the install, and again after a crash, an update or a boot. Allow up to a
minute.

### `adb uninstall` fails

The app is a device admin. Remove it with `scripts/kiosk-install.sh --uninstall [echo-ip]` ([Removing it](#removing-it)).

### A doorbell plugin's microphone gives silence

Switch on **System › This Echo › Kiosk Satellite microphone**, and in the plugin pick "Voice communication".

### The QR code scanner does not work

Switch on **System › This Echo › Kiosk Satellite camera**, or paste the Home Assistant token from your PC at
`http://<echo-ip>:2324`.

### The app cannot update itself or load outside pages

**System › This Echo › Kiosk Satellite internet access** is off.

### Phones do not find the Echo as a DLNA renderer

Both switches must be on: **Kiosk Satellite DLNA renderer** on the settings page, and the renderer in the app itself.
