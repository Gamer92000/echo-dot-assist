# Plugins

A plugin is a program by someone else that runs beside the Echo's own software and adds a feature its author keeps
working: another wake word engine, a music player, a way to tell who is speaking. This page is for deciding what to
install and doing it safely. What each permission a plugin asks for means is on
[What a plugin may do](Plugin-permissions.md).

> [!TIP]
> **The short version.** Plugins are **experimental** and off by default. Switch them on under **Plugins › Plugins**,
> pick one in **Browse plugins**, read the lines the page shows of what it may do, and press the action button on the
> Echo to accept them. Nothing installs without that press, and a plugin gets only what you accepted. Leave
> **Community plugins** off unless you know the author.

> [!NOTE]
> Plugins are new and have seen little use on real Echos yet: in November 2026 the sandbox was checked on an Echo
> Dot 2, an Echo Dot 3 and an Echo Show 5, and a wake word plugin ran on the Echo Dot 2. The project's own plugin is
> microWakeWord, which is also built in, deprecated there: the [Wake words](Wake-words.md) page has the one button
> that moves your models over to the plugin. Others' plugins (an AirPlay 2 receiver, a Lyrion player, a phone line,
> speaker recognition, as of December 2026) are listed as community plugins.

- [Switching plugins on](#switching-plugins-on)
- [Official, community and from a file](#official-community-and-from-a-file)
- [Installing a plugin](#installing-a-plugin)
- [Browsing the plugin index](#browsing-the-plugin-index)
- [A plugin's card](#a-plugins-card)
- [Updates of a plugin](#updates-of-a-plugin)
- [A plugin as the wake word engine](#a-plugin-as-the-wake-word-engine)
- [Running, crashing and waiting](#running-crashing-and-waiting)
- [Plugins on your other Echos](#plugins-on-your-other-echos)
- [In Home Assistant](#in-home-assistant)
- [The sandbox](#the-sandbox)
- [Writing a plugin](#writing-a-plugin)
- [When something goes wrong](#when-something-goes-wrong)

More pages: [What a plugin may do](Plugin-permissions.md) (every permission),
[The plugin index, updates and withdrawals](Plugin-index.md), [Copying plugins](Copying-plugins.md).

## Switching plugins on

On the [settings page](Settings-page.md), the **Plugins** page, switch on **Plugins**. Off (the default), no plugin
runs.

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="img/settings/card-plugins--plugins-dark.png">
  <img alt="The top card of the Plugins page: the Plugins and Community plugins switches (both off), the sandbox row (complete), the Withdrawn plugins row, and the Browse plugins and Install from file buttons." src="img/settings/card-plugins--plugins-light.png">
</picture>

Below the switch you find:

- a summary of each plugin installed on this Echo, marked **Update** where the plugin index has a newer version
  this Echo can run. One that is switched on and does not run says why, and one that
  found a server on your network says so;
- **Browse plugins**, the list of what the [plugin index](#browsing-the-plugin-index) offers;
- **Install from file…**, for a package (`.hmp`) you downloaded.

The switch travels with your other settings: it is exported, and copied by Compare & copy, "make like this Echo",
an import or a preset ([Export and import](Settings-page.md#export-and-import)).

- On another Echo it only runs the plugins installed there. Every install there still takes that Echo's own action
  button.
- A settings file that switches on plugins and community plugins and picks a plugin as the wake word engine works in
  that order, whatever order its lines are in.

To start the Echo's software with no plugin support at all, put `PLUGINS=0` into
[`hassmic.conf`](Advanced.md#hassmicconf).

## Official, community and from a file

Every plugin is one of three kinds, and the install dialog and its card say which:

| Kind | What it means |
|---|---|
| **Official** | Made by this project, reviewed, and listed as official by the plugin index, whose key every Echo carries. |
| **Community, not reviewed** | Listed by the plugin index without a review. Built by its author's own GitHub CI from the commit the index names, which the index checked (an attestation from GitHub). That shows which public commit it was built from, not that the code is good. |
| **From a file, not reviewed** | Installed from a file the plugin index does not vouch for. Nobody but its author has looked at it. |

For a plugin from a file the install dialog shows the fingerprint of the key it is signed with (four groups of four
characters). Compare it with the one its author publishes.

### The Community plugins switch

**Plugins › Community plugins**, off by default. It covers everything that is not official: the index's community
listings and every package from a file.

- **Off**: the Echo installs none of them, whichever way they come (a file, the index, a copy from another Echo, a
  push from a PC), and stops the ones it has. Those stay installed with their settings, their cards say why, and they
  run again when you switch this on. Official plugins are not affected.
- **On**: switching on asks first, then it is an ordinary setting: no press of the action button, because every
  community plugin still asks for the button when it is installed, and gets only what you accept then.
- It is exported and copied between Echos like your other settings. On another Echo it lets nothing in by itself:
  each plugin there takes that Echo's button.
- Home Assistant cannot switch it.
- A community wake word engine stops with the switch (no wake word is heard; the page says why and what to do), and
  cannot be chosen while it is off.

Where this Echo's [sandbox](#the-sandbox) is not complete, the page says in full what it is missing: in the question
before you switch community plugins on, and in the install dialog of every community plugin. An import, a preset or
a copy from another Echo switches the setting without that question, but never skips the install dialog.

## Installing a plugin

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="../img/plugin-install-dark.svg">
  <img alt="Installing a plugin: from Browse plugins or Install from file, the Echo checks the package (who signed it, that the program is the one named, that the sandbox can hold it), the page lists what it may do, and you press the action button on the Echo within a minute. Pressed: installed, with only what was listed. Not pressed or cancelled: nothing installed. A failed check: refused, the page says why. An update that asks for no more than you accepted installs without a press." src="../img/plugin-install-light.svg">
</picture>

1. **Pick it.** In **Browse plugins**, press **Install** on its row: the Echo downloads the package itself. Or press
   **Install from file…** and choose a `.hmp` package.
2. **The Echo checks it**: who signed it, that the program is the one its description names, that it is a program the
   sandbox can hold. For a download also its size and checksum against the index's signed list, and the index's
   listing inside it.
3. **Read the list.** The page lists what the plugin may do, one line each. [What a plugin may do](Plugin-permissions.md)
   explains every line.
4. **Press the action button on the Echo.** That accepts the list.

While the Echo waits for your press, the light ring shows **three light-blue LEDs going round**, not the blue
breathing of a login: so you can see at the Echo which of the two your press accepts. On an Echo Show the light band
shows it, and the face says "Plugins: the settings page says how to use both volume keys".

- The wait ends with your press, with **Cancel** on the page, or by itself after a minute without a press. Then
  nothing is installed. Nothing else ends it.
- While it waits, no browser that is not approved can ask for the button, so the press is the plugin's for as long
  as that ring shows.
- If a login had the button when you clicked Install, the page says so instead of sending you to the Echo.
- Its animation can be replaced like the others: "Plugin install" among the light ring designs
  ([Light ring](Light-ring.md)).

Some plugins need **two presses**: one that hears every request and can also send what it hears somewhere. The page
shows a screen of its own before the second press. Details:
[A copy of each request](Plugin-permissions.md#a-copy-of-each-request).

## Browsing the plugin index

The [plugin index](https://github.com/Gamer92000/hassmic-plugins) is the project's list of plugins. **Browse plugins**
(a page of its own under Plugins) shows one row for each plugin:

- its name, **Official** or **Community**, its author and what it says of itself;
- the version this Echo would install, and **Install**, **Update** or **Installed**;
- for a community plugin, the broad things it may do, as the index flags them ("Broad: it connects to the
  internet…": any device of your network, the internet, calls, every request heard or read), and whether the Echo
  will ask for its button twice.

For a plugin the index does not list, you install it from a file.

On top of the list:

- **A search** by name, author, description, and what a plugin may do ("network", "microphone", "wake word"…).
- **Only what runs on this Echo**, on by default. Off, the list also shows plugins that need a newer version of the
  Echo's software, each with why: "Needs a newer hassmic: it speaks net.lan 2, which this one does not yet".
- **The kind**: official or community.
- **Look again** and the time of the last look, at the foot of the search card.

What is left out: withdrawn versions, and community plugins while they are switched off (the page says how many it
leaves out and where to switch them on). A plugin installed under a newer version of the Echo's software than it runs
now shows "Installed, version N: needs a newer hassmic" where the index has nothing newer for this one.

How and when the Echo asks the index, what it says when a list is not taken, and how plugins you have are moved to a
newer listing: [The plugin index, updates and withdrawals](Plugin-index.md).

## A plugin's card

Choose a plugin on the **Plugins** page to open its own page. The switch on the right turns the plugin on or off.

You can also press the arrow beside **Plugins** in the menu and choose a name. On a phone, open the menu at the
top left first. Each plugin has its own page, so you can bookmark the ones you use often.

Each card groups things you can do or see. On a phone the cards sit one below the other.

- **Activity** shows the readings the plugin shares with this page. **Actions** has a button for each action
  the plugin lets you run here.
- For a plugin with **Voice profiles**, choose **Edit** beside a name and press Enter to save it. The buttons to
  enroll and forget that voice are on the same row. Speaker ID 0.4.0 has no enrolling: its names are
  under **Settings**, its buttons under **Actions**, and **Activity** shows who spoke last.

- **Its settings and files**: rows like the page's own, but in a frame that says whose words they are. A wake word
  plugin's models are uploaded there (**Add files**), or fetched by your browser from the list the plugin names. The
  plugin looks at each upload and refuses what it cannot use, with its reason.
- **What it uses**: Its data, Reads the log, Its server, Plays music, Keeps time (PTP), its entities in Home
  Assistant: see [What a plugin may do](Plugin-permissions.md).
- **Permissions** lists what you agreed to when you installed the plugin. The page also tells you at the top
  if a plugin hears your requests or listens for the wake word.
- Open **Plugin details** for the description, **Remove** and **Development flag**. An available **Update**
  appears at the top of the page.
- **Development flag**, off: for people writing plugins. A system call the sandbox does not allow then stops the
  plugin and the log names the call, instead of failing quietly. The plugin starts again at once for it. Where the
  Echo's plugin launcher is an older one, the card says the flag is not available.

What you type into a plugin's setting belongs to that setting:

- When an update takes the setting away, its value is deleted from the Echo (a secret too), and a later setting of
  the same name starts empty.
- Clearing a server's name puts back the plugin's default where the row has one. The row of a server the plugin
  connects to has none: cleared, it is unset.

## Updates of a plugin

**Update** shows on a plugin's card where the index has a newer version this Echo can run.

- An update that asks for **what you accepted or less** installs without the action button.
- One that asks for **more** lists what is new, more or changed, and waits for your press. The version installed keeps
  running meanwhile.
- A plugin keeps running under every later version of the Echo's software.
- The index can **withdraw** a plugin: it is stopped and kept, and you choose to remove it or run it anyway.

All of it, and how a plugin is pushed from your PC to an Echo without internet:
[The plugin index, updates and withdrawals](Plugin-index.md).

## A plugin as the wake word engine

Choose it on the **Wake word** page, under **Engine** ("Plugin: …"). Home Assistant's "Wake word" selects then list its
wake words. More about engines: [Wake words](Wake-words.md).

When it does not listen, every page of the settings says so, and Home Assistant's problem sensor "Wake word engine" is
on:

| What happened | What listens |
|---|---|
| **The plugin is missing** (removed, or plugins switched off) | Amazon's wake word, until the plugin is back. |
| **The plugin is installed but down** (crashed, its model does not load) | No wake word. The action button works, and the plugin is started again by itself after 1, 5 and 30 seconds, then every 5 minutes. |
| **The plugin is withdrawn** | No wake word, never Amazon's in its place: choose another engine, or run it anyway. |

A wake word plugin hears the microphone all the time, as the wake word engine does, so it may have nothing besides the
files you give it and its own data: no way to send anything anywhere.

## Running, crashing and waiting

**Up to eight plugins run at once**, as long as the memory they may use adds up to no more than 128 MB (each counts
the "Up to … MB of memory" on its card; an Echo with less than 512 MB gets a quarter of its memory).

- One that finds no place **waits for one**: its card says **Waits for a place** and why, and it starts by itself as
  soon as another stops (the one that waited longest first).
- The wake word engine's plugin always has a place: if there is none when it is to start, the one started last is
  stopped for it, and that one waits for a place in turn.

**A plugin that keeps crashing** is switched off after five crashes in ten minutes (not the wake word engine's). Its
card says why, and its switch starts it again. These count as crashes too, and end the plugin:

- it answers three checks in a row with nothing;
- it does not read what the Echo sends it for 5 seconds;
- it uses more than a whole processor core for a minute (not the wake word engine's).

**When the Echo's software crashes over a plugin:**

- If it crashes **while it reads a plugin's message**, the next start counts it and holds that plugin back for that
  run (its switch, off and on, starts it). The wake word engine's plugin is not left off: it waits five minutes and is
  started again by itself, and its card says why meanwhile.
- After **three such crashes within a day**, no plugin starts but the wake word engine's. The Plugins page says so,
  with **Switch plugins on again**.
- If it crashes **over what a plugin reported** three times within ten minutes, that plugin waits before it starts
  again, and its card says so: 30 seconds after the third crash, five minutes after the fourth, and after the fifth it
  is switched off. The wake word engine's plugin is never switched off: it waits five minutes each time. Its switch, a
  new version of it, or **Switch plugins on again** start it at once.
- A crash no plugin had a part in counts for nothing, and neither does a restart, an update or a power cut.

## Plugins on your other Echos

**Copy plugins**, at the foot of the Plugins page, copies a plugin with its settings and files to your other Echos. An
official plugin you accepted on one Echo goes to the others of its network without their button, and each of them
shows a note until you hold its action button for a second: [Copying plugins](Copying-plugins.md).

## In Home Assistant

While **Plugins** is on, the event entity **Plugin** fires:

| Event | When |
|---|---|
| `installed` | a plugin came |
| `updated` | a plugin got a newer version |
| `removed` | a plugin went |
| `synced` | one was installed without this Echo's button, copied from another Echo (held until Home Assistant is connected) |

The event says what happened, not which plugin: the Echo's log and its Plugins page do. Use it for a notification when
something is installed on an Echo. A plugin's own entities and actions are on
[What a plugin may do](Plugin-permissions.md#entities-and-actions-in-home-assistant).

## The sandbox

Every plugin runs in a sandbox: as a user of its own, with limits, inside a filter that leaves it no files and no
sockets of its own making. What it does beyond that, it asks the Echo for, which checks each request against what you
accepted.

How strong the sandbox is depends on how old the Echo's system install is. The top of the Plugins page says which:

| The page says | What it means |
|---|---|
| **Sandbox: complete** | Each plugin runs in the plugins' own SELinux area. A system install from 2026-11-22 on. Not yet tried on an Echo. |
| **Sandbox: without its SELinux wall** | Plugins run in the Echo software's own SELinux area. A system install from 2026-11-12 on. |
| **Sandbox: without SELinux at all** | Older system installs. The Echo's software itself also runs without its SELinux area there, and the page says so, plugins or not. |

An update never changes this: only running the system install again does.

- Most models: run `scripts/install-system.sh` again.
- Echo Shows: the same, which flashes the boot image again, from fastboot as at the first install.
- Echo Dot 5 (with or without clock): build and flash again from its firmware ZIP.
- Echo 4: again from its firmware bundle, by gamer-firebreak.

Each model's steps: its page under `devices/` ([Install and setup](Install-and-setup.md)). What each level does and
does not protect against: [security](../SECURITY.md#plugins).

## Writing a plugin

Start from the template repository [hassmic-plugin-template](https://github.com/Gamer92000/hassmic-plugin-template),
with an example in C and in Rust. Its release workflow builds your package on GitHub from a tag, signs and attests
it, and the plugin index lists it as a community plugin once your entry is merged. Until then, yours installs from a
file.

How plugins work, the permissions, the package, the plugin protocol and how the index lists a plugin: the design
document, [docs/plugins.md](../plugins.md) (the index: [5.3](../plugins.md#53-index)), and the template's README.

## When something goes wrong

### The page says no plugin can run on this Echo

"No plugin can run on this Echo now: hassmic was started without the plugins' launcher." The Echo's software was
started without plugin support, usually because of `PLUGINS=0` in [`hassmic.conf`](Advanced.md#hassmicconf).
Remove that line and restart the Echo. If it is not there, ask for help with the log
([Getting help](Getting-help.md)).

### The Echo refuses a package

The page gives the reason. Common ones:

- **"needs a newer hassmic: net.lan 2"**: the plugin needs a later version of the Echo's software.
  [Update](Updates.md) the Echo, or install the older version Browse plugins offers.
- **A community plugin or one from a file, with community plugins off**: switch on
  [Community plugins](#the-community-plugins-switch) if you trust the author.
- **The whole log asked for by a plugin that is not official**: only official plugins may have it.
- **A package whose description (its manifest) is not written the way the Echo reads it**: a number as text, a key
  twice, `"wake": 0` instead of `true`, and the like. That is for the plugin's author to fix: the rules are in
  [docs/plugins.md](../plugins.md#42-manifest).

### A plugin is stopped and its card says why

- **"the plugin index withdrew this version: …"**: see [Withdrawn plugins](Plugin-index.md#withdrawn-plugins).
- **Community plugins are off**: it is a community plugin or one from a file. It runs again when you switch them on.
  For one the Echo counts as a file only because it cannot read its listing, the Echo looks at the index by itself
  ([Taking the index's word](Plugin-index.md#taking-the-indexs-word-on-what-you-have)).
- **Needs a newer hassmic**: the Echo fell back to an older version. It starts again once the Echo runs one that has
  what it needs.
- **Waits for a place**: eight plugins or 128 MB are taken ([Running, crashing and waiting](#running-crashing-and-waiting)).
- **Switched off after five crashes**, or **held back after a crash of the Echo's software**: see
  [Running, crashing and waiting](#running-crashing-and-waiting). Tell the plugin's author, with the log.
- **A listener beside a wake word engine from a file or the community**: see
  [A copy of each request](Plugin-permissions.md#a-copy-of-each-request).

### A plugin this version cannot read

A plugin installed by an earlier version that read its description more kindly keeps its card. It does not run, and
the card says what is wrong with it and the version its listing names, where it has one. **Remove** or a newer version
of it are the ways out (Browse plugins offers an update only where the index has a newer one than that).

### No wake word, or Amazon's wake word listens

The wake word engine is a plugin that is missing, down or withdrawn: see
[A plugin as the wake word engine](#a-plugin-as-the-wake-word-engine).

### Browse plugins shows nothing, the list of withdrawn plugins is old, or an update waits

See [The plugin index, updates and withdrawals](Plugin-index.md#when-something-goes-wrong).

### Copying to another Echo asks for its button, or its note will not go

See [Copying plugins](Copying-plugins.md#when-something-goes-wrong).

### "Does not answer LOG …" on a plugin's card

The plugin was built with an older kit and gets no more of the log. Its author has to rebuild it.

### The plugin's settings in Home Assistant do nothing

Home Assistant has not given the Echo its [encryption key](In-Home-Assistant.md#the-encryption-key) yet: the card says
so. It does as it adopts the Echo.

### The development flag is not available

The card says so where the Echo's plugin launcher is an older one, which has no such flag. It only matters to people
writing plugins.
