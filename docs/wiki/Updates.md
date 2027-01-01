# Updates

How the Echo's software is kept up to date: online from Home Assistant, or pushed from your PC. Either way every
update is signature-checked, and a broken one cannot leave the Echo stranded. The plugins have
[their own updates](Plugin-index.md#updates-of-a-plugin).

> [!TIP]
> **The short version.** On the [settings page](Settings-page.md), set **System › This Echo › Online updates** to
> **Release**. New versions then show on the Echo's **Firmware** entity in Home Assistant, and you install them there
> like any other update.

- [How an update works](#how-an-update-works)
- [Online updates](#online-updates)
- [Release or beta](#release-or-beta)
- [Pushing an update from your PC](#pushing-an-update-from-your-pc)
- [The self test, and falling back](#the-self-test-and-falling-back)
- [Where software comes from](#where-software-comes-from)
- [When something goes wrong](#when-something-goes-wrong)

## How an update works

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="../img/update-dark.svg">
  <img alt="An update comes from your PC (signed with your key) or from Home Assistant (a GitHub release, signed with the release key). Root checks the signature: a bad one is refused. The new version starts and tests itself within 30 seconds; if it passes it is kept for good, if it fails the Echo falls back to the last copy that worked." src="../img/update-light.svg">
</picture>

1. **An update arrives**, downloaded by the Echo from GitHub (online) or sent from your PC (pushed).
2. **Its signature is checked** before anything is unpacked. A release is signed with the project's release key, a
   push with your own update key. A bad signature: refused, nothing installed.
3. **The new version starts**, and the old one is kept aside.
4. **It tests itself.** If it passes, it is kept for good. If it does not stay up, the Echo goes back to the last
   version that worked.

What changed in each version: [CHANGELOG.md](../../CHANGELOG.md). What online updates trust, and why:
[security](../SECURITY.md#updates).

## Online updates

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="img/settings/card-system--this-echo-dark.png">
  <img alt="The This Echo card of the System page: name, note, Wi-Fi, network address, Online updates with Off, Beta and Release, Check HTTPS certificates, and Move to a stronger access point." src="img/settings/card-system--this-echo-light.png">
</picture>

1. On the settings page, open **System**. Under **This Echo › Online updates**, pick **Release** (or **Beta**, below).
2. In Home Assistant, the Echo's **Firmware** entity now shows when a new version is out.
3. Install it there, as any update in Home Assistant.

Good to know:

- **Off is the default**: nothing is fetched.
- **The channel can only be set on the settings page**, from an approved browser. Home Assistant has no entity for it.
- **Home Assistant installs only over its encrypted connection**, the one with the
  [encryption key](In-Home-Assistant.md#the-encryption-key) it set when it adopted the Echo.
- **The Echo downloads updates itself**, from the project's releases on GitHub, not through your browser or Home
  Assistant. So it needs internet access to github.com: an Echo on a network kept off the internet cannot use this.
- **The page checks first.** When you pick a channel, the Echo first tries to reach GitHub. If it cannot, the setting
  stays Off and the row says "Online updates were not switched on: this Echo cannot reach GitHub."
- **The clock must be right**, or GitHub's certificate looks "not yet valid". The Echo gets its time from Home
  Assistant ([time](In-Home-Assistant.md#time-and-time-zone)).
- **ESPHome only.** With Wyoming ([ESPHome or Wyoming](Advanced.md#esphome-or-wyoming)) there is no Firmware entity:
  push updates from your PC instead.
- A mirror on your network, or a fork's releases on Forgejo or Gitea: [Where software comes from](#where-software-comes-from).

## Release or beta

| Channel | What you get |
|---|---|
| **Off** (default) | Nothing. |
| **Release** | Tested releases only (the project's `release` branch). |
| **Beta** | Every new build of `main` that changes the Echo's software, plus the releases. |

- **Not every change is a beta.** A change that touches no Echo's software (documentation, the project's own
  automation) publishes nothing.
- **Version numbers are dates**: the time of the change in UTC, for example `2026.10.02.091530`. A beta's release on
  GitHub is named `v2026.10.02.091530-beta`, a release `v2026.10.02.091530`.

## Pushing an update from your PC

For an Echo without internet, over Wyoming, or to try the newest code. You need the copy of this repository you
installed the Echo from, with its `secrets/update.key`.

1. Bring your copy up to date: `git pull`.
2. Run `scripts/ota-push.sh <echo-ip>`. It remembers the address for next time.

What the script does:

- It builds the Echo's software, or, without the build tools, takes that version's build from GitHub as the setup
  does.
- It signs it with your `secrets/update.key` and sends it over Wi-Fi to the Echo's update port (TCP 28929).
- The Echo checks the signature against your key's public half, which the install put on it, and installs it like an
  online update: the same self test, the same fallback.
- It works from older versions too: the pushed update brings the new code with it.

`--plugin <file.hmp>` sends a plugin's package along: see
[Pushing a plugin from your PC](Plugin-index.md#pushing-a-plugin-from-your-pc).

## The self test, and falling back

Every new version, pushed or online, tests itself. Within 30 seconds of starting it must:

- start,
- load its wake word engine,
- open its network ports,
- and hear 1 second of microphone audio.

**If it passes**, it is kept for good, without anyone approving it: it is written to the Echo's system partition as
the copy the Echo falls back to from then on. The log says `== factory copy: OK <version> is now the factory copy`.

**If it does not stay up**, the Echo goes back to the last version that worked, so a broken update cannot strand the
Echo:

- it failed to start three times in a row: `== update <version> failed to start 3 times: running the factory copy`;
- or it exits five times, each within 20 seconds of starting: `== update <version> keeps exiting: running the factory copy`.

A version that runs but fails its self test keeps running; it just does not become the copy to fall back to.

**Your wake word plugin counts too.** Where a plugin was your wake word engine and listened before, the self test
waits for it to listen again; it asks every 10 seconds for as long as the version runs.
[When the Echo itself is updated](Plugin-index.md#when-the-echo-itself-is-updated) says what it waits for and what not.
Nothing of the plugins holds an update back, and no plugin is fetched for one.

**Echo Dot 5 (with or without clock), Echo Dot 4 and Echo 4** have one more safety net. After two boots in a row in which nothing on the
network reached the Echo (Home Assistant, the settings page, Music Assistant, a push), it steps back one version, and
never installs the version it stepped away from again. Home Assistant being down counts too, so a long power cut can
step it back. Details: [Echo Dot 5](../../devices/cannoli/README.md#how-the-port-runs). On the Echo 4 this is built in
but not tried yet.

## Where software comes from

The card **System › Where software comes from** says where online updates and plugins come from, and lets you pick
other servers: a mirror on your network for an Echo kept off the internet, or a fork's own releases.

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="img/settings/card-system--where-software-comes-from-dark.png">
  <img alt="The Where software comes from card: Updates, the project's (https://github.com/Gamer92000/echo-dot-assist), and Plugin index, the project's (https://gamer92000.github.io/hassmic-plugins/), each with a Change button." src="img/settings/card-system--where-software-comes-from-light.png">
</picture>

While anything there is not the project's own, every page of the settings says so at the top: **yellow** for a server
of your own, **red** for a signing key of your own or no signature check.

### Another update server

**Updates › Change…** takes a repository as `https://<server>/<owner>/<repository>`:

- on github.com it is GitHub; any other server is taken for Forgejo or Gitea, whose API answers at
  `<server>/api/v1`;
- its releases need the same tags as the project's (`v<version>` and `v<version>-beta`) and the same files
  (`hassmic-<codename>.bundle` and `hassmic-<codename>.bundle.sig`);
- the Release channel uses the newest release that is not a prerelease, so with prereleases only, only Beta finds
  anything;
- many Echos do not know newer certificate authorities (Let's Encrypt among them), so a server on your network may have
  to be plain `http://`. That is fine for the updates, whose signature is what counts.

### Another plugin index

**Plugin index › Change…** takes another site with the same files as the project's (`index.json`, `revoked.json`,
their `.sig` files, and `packages/`), as the index's own tool builds them.

- A change restarts the satellite (a few seconds). Plugins installed stay.
- A change of what is trusted (below) also forgets what the Echo kept of the old index: its list of withdrawn plugins
  and the numbers that tell an old list from a new one. A mirror under the project's keys keeps them, so it cannot
  hand back an older list.
- With a key of your own or no check, the Echos of your network do not pass lists of withdrawn plugins to this one or
  take its own. A mirror under the project's keys still does.

### A server alone changes nothing of what is trusted

A server alone is set at once. Updates are still checked against the project's release key and your update key, and
plugin lists against the project's index key. So:

- a mirror of the project's releases or index needs nothing else;
- an Echo on a fork's builds (which carry the fork's release key) needs only the fork's server.

### Your own key, or no check

For a server of your own there are two more choices. Each takes a **press of the action button** after you save it
(as adb over Wi-Fi does), and turns the warning red.

| Choice | What it does |
|---|---|
| **Your signing key** | Its public half, 64 hex digits (`od -An -tx1 -v <key>.pub \| tr -d ' \n'`), trusted beside the project's. Updates signed with it are installed (the row says "Root has not taken the key yet" for a few seconds until it has). Lists of your index signed with it count, and what that index lists as official is official on this Echo. |
| **No signature check** | Updates: no `.sig` is fetched; the Echo signs what it downloads with a key of its own. Plugin index: its lists are taken without signatures, but each package's own listing is still checked against the project's index key or your own, so from an index built without any key, plugins can be browsed but not installed. |

> [!WARNING]
> With **no signature check**, whoever controls that update server, or on plain `http://` anyone on the network on the
> way to it, can install anything on the Echo, as root. With **your signing key**, so can whoever holds that key.

What stays the same:

- Plugins still run in their sandbox, and each install still takes the action button.
- Pushing an update from your PC still takes your update key only.

Taking a key or no check away, or going back to the project's (**The project's** in the dialog), works at once. These
choices are not exported, not copied to other Echos and not in Home Assistant, and a
[factory reset](Reset-and-undo.md#factory-reset) goes back to the project's. That does not undo what an update
installed under your key or without a check did: it ran as root, and brings its own release key with it (an update of
a fork's carries the fork's). What each choice costs: [security](../SECURITY.md#updates).

## When something goes wrong

### No update shows in Home Assistant

- **Pick a channel first.** **Online updates** is Off by default ([Online updates](#online-updates)). Only an approved
  browser on the settings page can change it.
- **The Echo needs internet access to GitHub**, since it downloads updates itself. The settings page checks that
  before it takes a channel and warns under the row if it cannot reach GitHub.
- **The clock must be set**, or GitHub's certificate looks "not yet valid":
  [time and time zone](In-Home-Assistant.md#time-and-time-zone).
- **ESPHome only.** Over Wyoming, push updates from your PC.
- **Not every change is a beta.** A change to `main` that touches no Echo's software (documentation, the project's own
  automation) publishes nothing.

### The update installs, but the old version comes back

The log says `== update ... installed`, then `hassmic <old version>` and `the self test that passed was another
build's`. A test build from the setup or `scripts/deploy.sh` was left in `/data/local/hassmic/hassmic` and runs in place
of the installed one. Since 2026-11-28 the Echo removes it by itself at the next update. Before that:

```sh
adb shell rm /data/local/hassmic/hassmic
adb shell reboot
```

### An update fails its self test

The new version did not pass [the self test](#the-self-test-and-falling-back) within 30 seconds, so it does not become
the copy to fall back to; one that does not stay up is replaced by the last one that worked. If an update keeps
failing, send the log of its start ([Getting help](Getting-help.md)).

On an **Echo Dot 5 (with or without clock), Dot 4 or Echo 4**, an Echo that stepped back one version after two boots nobody reached it is
[the extra safety net](#the-self-test-and-falling-back), not a fault of the update: a long power cut, or Home Assistant
down, can do it.

### The Online updates row stops saying it is being installed

The update was downloaded, then nothing changed: the Echo refused it. The log says why: `== update rejected: ...`
([Reading the log](Reading-the-log.md)).

### `FAILED busy ...` from `ota-push.sh`

The Echo's update port had its connections from your PC's address, or all its places, taken at that moment. Run it
again. If it stays, another machine on the network keeps the port busy.
