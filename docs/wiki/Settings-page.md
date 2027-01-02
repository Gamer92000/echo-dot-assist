# Settings page

Every Echo has a settings page of its own, a web page served by the Echo itself. This page shows how to open it and
log in, what each of its pages holds, and how to compare and copy settings and models between your Echos.

> [!TIP]
> **The short version.** Open `http://<the Echo's address>:28931/`, or press **Visit** on the Echo's device page in
> Home Assistant. Press **Ask the Echo**, wait until the page says "Waiting… press the action button", then press the
> action button on top of the Echo (the one with the dot). You do this once per browser.

- [Opening the page](#opening-the-page)
- [Logging in](#logging-in)
- [A tour of the pages](#a-tour-of-the-pages)
- [Your Echos](#your-echos)
- [Compare and copy](#compare-and-copy)
- [Models](#models)
- [Export and import](#export-and-import)
- [The System page](#the-system-page)
- [What travels unencrypted](#what-travels-unencrypted)
- [When something goes wrong](#when-something-goes-wrong)

## Opening the page

- **The address** is `http://<the Echo's address>:28931/`. Home Assistant shows it on the Echo's device page as
  "Web UI address", and **Visit** there opens it.
- **It works with either way of talking to Home Assistant**, ESPHome (the default) or Wyoming
  ([ESPHome or Wyoming](Advanced.md#esphome-or-wyoming)).
- **A menu down the side** lists the pages (on a phone, it is behind the button at the top left). Every page has an
  address of its own, so the browser's back button and bookmarks work: `#/voice` is the Voice page, and
  `#/voice/mic_level` takes you straight to one setting on it.
- **Search settings** at the top of the menu (or press the `/` key) finds any setting, and things that are not
  settings (Log, Wi-Fi, Factory reset), on any page, and takes you there.
- **Every setting** shows its name, one line on what it is for, and its control. The ⓘ beside the name has the full
  explanation.
- **Light or dark**: the page follows your system's colours, or choose Light or Dark at the foot of the menu.

## Logging in

There is no password. Someone at the Echo approves your browser by pressing its action button.

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="img/settings/login-dark.png">
  <img alt="The login page: 'Log in to Echo Dot 3 5695c4', two steps (press Ask the Echo, then within a minute press the action button on top of the Echo), and the Ask the Echo button." src="img/settings/login-light.png">
</picture>

1. Press **Ask the Echo**.
2. **Wait until the page says "Waiting… press the action button on the Echo now"**. That is the Echo's word that
   the press is for your login. The light ring shows that a login waits.
3. Press the action button within a minute. Without a press, the Echo gives up after the minute, also when you
   closed the page.

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="img/settings/login-waiting-dark.png">
  <img alt="The login page while it waits: the Ask the Echo button greyed out and the words 'Waiting… press the action button on the Echo now. Its ring shows that a login waits: the press lets this browser in.'" src="img/settings/login-waiting-light.png">
</picture>

- **On an Echo Show**, which has no action button, press both volume keys together, briefly. (Held for 2 seconds,
  they pair the Echo with your other Echos instead.)
- **You do this once per browser and Echo.** The browsers you approved are listed under **System › Approved
  browsers**: **Log out** takes this browser out, **Revoke** another one.
- **Your other Echos let you in without their button.** Echos in one Echo network (see
  [Several Echos](Several-Echos.md)) trust each other: logged in on one, the login page of another offers
  "Log in through <another Echo>". Debug access still takes that Echo's own button.

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="img/settings/card-system--approved-browsers-dark.png">
  <img alt="The Approved browsers card: one browser, 'Linux x86_64' with the start of its key, marked This browser, and a Log out button." src="img/settings/card-system--approved-browsers-light.png">
</picture>

> [!WARNING]
> **The ring for a login looks the same whoever asked.** Any device on your network can ask to log in while nothing
> else waits for the button, and a press then lets it in. Press only while your own page says "Waiting… press the
> action button".

### One thing waits for the button at a time

The action button answers one question at a time. These things wait for it:

- a login,
- Debug access ([adb over Wi-Fi](Advanced.md#adb-over-wi-fi)),
- a plugin's install, or a withdrawn plugin you want to run anyway ([Plugins](Plugins.md)),
- the note of a copied plugin (you hold the button for a second for that one: [Copying plugins](Copying-plugins.md)),
- your own signing key under **System › Where software comes from** ([Updates](Updates.md#where-software-comes-from)).

How the Echo shares the button:

- **Whatever asked first keeps it**, until you press, until a minute has passed, or until you cancel on the page.
  Nobody else's request takes its place.
- **After that, no other browser can log in for half a minute.** A late or second press lets nobody in and starts the
  half minute again. So two browsers logging in one after the other wait half a minute between them; the second page
  waits by itself.
- **A restart of the Echo's software** (an update) does not reset this. Right after one, a browser may have to wait up
  to a minute and a half.
- **A phone setting up Wi-Fi over Bluetooth** goes first: while it waits, a press is the phone's
  ([Setting up from a phone](Setting-up-from-a-phone.md)). A login that was waiting ends, and its page asks again.
- **A ringing timer or a call** goes first too: the press ends the ring, or answers or ends the call, and lets no
  browser in. A login that was waiting ends, and its page asks again. Press once more for the login when the page says
  it waits.
- **Closing Debug access** ("Close now") in one browser does not cancel another browser's request to open it.

When the button is not yours, the login page says so and keeps asking by itself for up to five minutes: leave it
open. What each message means: [When something goes wrong](#when-something-goes-wrong).

## A tour of the pages

The menu has three parts: **This Echo**, **All your Echos** and **This Echo's system**. A page shows only where the
Echo has its settings: the Screen page only on an Echo Show, Thread & Zigbee only on the Echo 4.

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="img/settings/page-overview-dark.png">
  <img alt="The Overview page: the menu on the left, a warning that only the Alexa wake word is installed, tiles for Home Assistant, the wake word engine, Wi-Fi, firmware and CPU, then Quick controls (volume, mute, do not disturb, wake sound), Your Echos with an Identify button, and Features with their switches." src="img/settings/page-overview-light.png">
</picture>

| Page | What is on it | Explained on |
|---|---|---|
| **Overview** | How the Echo is doing and what does not work and why (models missing, for instance). Quick controls: volume, mute, do not disturb, the wake sound. Your Echos, each with how it stands against this one. Every feature with its switch. | this page |
| **Voice** | The microphone, mute, the wake sound, how requests start and end, calls, the action button, timers, sounds | [Talking to your Echo](Talking-to-your-Echo.md), [Timers](Timers.md), [Sounds](Sounds.md), [Buttons](Buttons.md), [Drop In](Drop-In.md) |
| **Wake word** | Which engine listens for the wake word, the language you speak, learning your voice, clips of false wakes | [Wake words](Wake-words.md) |
| **Sound** | Volume, the equalizer, the speaker | [Music and volume](Music-and-volume.md) (also for **Speaker gain**) |
| **Lights** | The light ring's brightness and position, its animations, the ring live from Home Assistant | [Light ring](Light-ring.md) |
| **Screen** (Echo Show) | What the screen shows, the light band, words and timers on the screen | [Echo Show](Echo-Show.md) |
| **Music & Bluetooth** | Music Assistant, phones over Bluetooth, a Bluetooth speaker | [Music and volume](Music-and-volume.md), [Bluetooth speaker](Bluetooth-speaker.md) |
| **Features** | Optional extras, each adding entities to Home Assistant while it is on | [Sensors](Sensors.md), [In Home Assistant](In-Home-Assistant.md) |
| **Thread & Zigbee** (Echo 4) | The Echo's Thread and Zigbee radio | [Thread and Zigbee](Thread-and-Zigbee.md) |
| **Plugins** | Programs by others that run beside the Echo's software, each in a sandbox | [Plugins](Plugins.md) |
| **Echos** | Every Echo this one knows, and the Echo network | [below](#your-echos), [Several Echos](Several-Echos.md) |
| **Compare & copy** | Your Echos' settings side by side | [below](#compare-and-copy) |
| **Models** | Extra wake words and models: download, copy, keep on file | [below](#models) |
| **System** | Name, network, updates, time, backup, the log, restart and reset | [below](#the-system-page) |

That Home Assistant is not connected shows on every page.

## Your Echos

### The Echos page

The Echos page lists every Echo this one hears, and any you add by address ("One missing?" at the bottom: Echos on
another subnet do not show up by themselves). It shows which are in the Echo network, and for those outside it, why
and what to do. What the Echo network is: [Several Echos](Several-Echos.md).

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="img/settings/card-echos--your-echos-dark.png">
  <img alt="The Your Echos card: this Echo with its address and an Identify button, a line saying no other Echo was found yet, and a field to add an Echo by its IP address." src="img/settings/card-echos--your-echos-light.png">
</picture>

The page talks to your other Echos directly, at their own addresses on port 28931, even when you opened it through a
reverse proxy. That works over plain HTTP only: a page that came through an HTTPS proxy may not call them (the
browser blocks it). Open `http://<echo-ip>:28931` for those, and also to log in to another Echo when you opened the
page under an internet name of your own: an Echo takes a login only from its own page or from one at a home network
address or name (such as `echo.lan`).

### Jumping to another Echo

Click the Echo's name at the top of the menu (or press the down arrow key on it) for a list of your other Echos with
their notes and addresses. Pick one, and its settings page opens on the page you are on: Voice here, Voice there.
The list has the Echos the Echos page knows; one that does not answer comes last.

### Identify

**Identify**, at the foot of the menu and beside each Echo in the lists, shows a rainbow on the ring for 10 seconds
and plays Amazon's setup sound, so you can tell which Echo is which. Home Assistant has the same as a button,
"Identify".

### A note

A few words of your own under the Echo's name at the top of the menu, such as where it stands ("kitchen, by the
window"). Click **Add a note** there, or **Edit…** on the Note row of **System › This Echo**. Save it empty to remove
it.

- It shows in the browser tab's title, on your other Echos' pages (Overview, Echos, the list of Echos) and on the
  login page, so you know which Echo's button to press.
- Other Echos use it in "Log in through…" buttons, arbitration and pairing warnings, and [Drop In](Drop-In.md)
  labels, including the caller on an Echo Show. With no note, they use the fixed name when available.
- If you open the page under a name of your own (a proxy, your router's name for the Echo) or at a VPN's address (such
  as Tailscale's 100.x.x.x), it shows another Echo's note only once you are logged in to that Echo.
- You can also use it as the [Bluetooth discovery name](Music-from-a-phone.md#pairing-a-phone). This is off by default.
- Music Assistant (and anything else that speaks Sendspin on your network) shows this Echo under the note, and
  Home Assistant's music player follows it. With no note they show the fixed model and MAC name. Setting or clearing
  the note changes it by itself, without a restart; the Echo's node name in Home Assistant and Drop In stay fixed.
- Up to 80 bytes, one line.
- Anyone on your network can read it, as they can read the name.
- It stays with that Echo: it is not in the settings file, and a factory reset removes it.

## Compare and copy

The **Compare & copy** page puts your Echos side by side: a table with a row per setting and a column per Echo. The
values that stand out are tinted.

No Echo is "the source". You pick, row by row, the value you want:

1. **Click the value you want.** It goes to the other Echos in that row, from whichever Echo has it.
2. **Changed your mind?** Click another value in the row and the copy turns around. Click the same one again and the
   row is left as it was.
3. **Press Apply.** Nothing changes before that.

More ways to pick:

- **Use all** under an Echo's name takes that Echo's value in every row with a difference: "make them all like this
  one".
- **The cross on a cell** leaves that Echo out of the row (only with three Echos or more). **The lock** under an
  Echo's name leaves it out altogether.
- **Group identical Echos** folds Echos with the same settings into one column; picking in that column picks for
  all of them. A setting one of them does not have (another model) does not count as a difference. With more than
  six Echos it starts switched on, until you choose.
- **Only differences** (on by default) hides the rows where all Echos agree. The box beside it filters the rows by
  name.

What to expect:

- A setting an Echo does not have shows a dash, and that Echo is left out of the row.
- Copying a light ring animation takes the design it shows along, where the other Echo does not have it, and applies
  it there.
- Changing the wake word engine to or from "Home Assistant" restarts the Echo's software on that Echo (a few
  seconds); Apply waits for it.

## Models

The **Models** page holds everything that is added to an Echo beyond its firmware: Amazon's extra wake words and
models, microWakeWord's models, your light ring designs.

### Download from Amazon

More wake words (Echo, Computer, …), whisper detection and the newer sound detection model, fetched by the Echo
itself from Amazon.

1. Under **Your Amazon**, pick the Amazon site you shop on. Every Amazon site with Alexa is offered; any site in
   your account's region works.
2. Press **Get a sign-in code**. The page shows a code.
3. Enter the code on that site's `/code` page (for example `amazon.de/code`), signed in to your Amazon account. The
   settings page carries on by itself.
4. Tick what you want.

While it is signed in, the Echo shows up in your Alexa app, as Echos do, until you sign it out on this card.

The Echo signs in with its own attestation key, Amazon's proof that it is a real Echo. If it is refused ("This Echo
cannot sign in to Amazon itself"), download on another Echo and copy the models over with
[Copy models](#copy-models). The last way out is `scripts/artifacts.sh` from your PC, then copy.

### Copy models

Wake words, microWakeWord models, whisper and sound detection models, and your light ring designs and theme packs,
between any of your Echos. It is a table like [Compare and copy](#compare-and-copy):

- **Click the Echo a model should come from**, or press **Fill in what is missing**.
- **Group identical Echos** works here too; a model an Echo does not have counts as a difference.
- A wake word set is tried on the receiving Echo's wake word engine before it is installed.
- Each Echo that got something restarts its software once (a few seconds), so it picks the new models up.

### Models on file

Keep your models on your computer, and put them back later.

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="img/settings/card-models--models-on-file-dark.png">
  <img alt="The Models on file card: 'Keep your models on your computer, put them back later', with the buttons Load… and Save all." src="img/settings/card-models--models-on-file-light.png">
</picture>

- **Save all**, or **Choose…** to tick some, puts them into one `.tar` file on your computer. Inside, each model has
  a folder of its own, and `hassmic-models.json` lists them.
- **Load…** reads such a file and installs what you tick on this Echo, checked as a copy is. Models already there, in
  the same version, are left out.
- **Keep one.** With it you have your Amazon models even if Amazon stops handing them out.

> [!WARNING]
> Load only files you saved yourself, or got from someone you trust: a model runs inside the Echo.

## Export and import

**System › Backup › Settings file** saves all settings as a text file, `hassmic-settings.conf`, one `name=value` line
each.

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="img/settings/card-system--backup-dark.png">
  <img alt="The Backup card: the Settings file row with the buttons Export and Import…" src="img/settings/card-system--backup-light.png">
</picture>

- **Export** downloads the file. It leaves out what belongs to this one Echo: its name, keys and pairings, and the
  note. **Speaker gain** is left out too, since a level that is safe on one speaker may not be on another
  ([Music and volume](Music-and-volume.md)).
- **Import…** applies such a file to this Echo, or to another one.
- **For the next install**, give it to the guided setup: `scripts/setup.sh --preset hassmic-settings.conf`. The new
  Echo starts with these settings.
- **An old file**: from before the sounds had their own switches (a version older than 2026.11.02 in its first line),
  with the wake sound off, it also turns off the sounds of the action button, the microphone and the volume, as that
  one switch did then.

## The System page

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="img/settings/card-system--this-echo-dark.png">
  <img alt="The This Echo card on the System page: Name (Echo Dot 3 5695c4, echo-dot-3-5695c4), Note, Wi-Fi with Switch network…, Network address with Change…, Online updates (Off, Beta, Release), Check HTTPS certificates, and Move to a stronger access point." src="img/settings/card-system--this-echo-light.png">
</picture>

| Card › row | What it is | More |
|---|---|---|
| This Echo › **Name** | The Echo's own name | [below](#the-name) |
| This Echo › **Note** | Your few words | [A note](#a-note) |
| This Echo › **Wi-Fi**, **Network address**, **Move to a stronger access point** | The network | [Network and Wi-Fi](Network-and-Wi-Fi.md) |
| This Echo › **Online updates** | Off, Beta or Release | [Updates](Updates.md) |
| This Echo › **Check HTTPS certificates** | For a Home Assistant on HTTPS | [Home Assistant on HTTPS](Music-and-volume.md#home-assistant-on-https) |
| **Time** | Who sets the clock | [Time and time zone](In-Home-Assistant.md#time-and-time-zone) |
| **Home Assistant media** | A certificate authority of your own, for Home Assistant on HTTPS | [Home Assistant on HTTPS](Music-and-volume.md#home-assistant-on-https) |
| **Where software comes from** | Update server and plugin index | [Updates](Updates.md#where-software-comes-from) |
| When something is wrong › **Log** | What the Echo did | [below](#the-log) |
| When something is wrong › **Debug access** | adb over Wi-Fi for 30 minutes | [adb over Wi-Fi](Advanced.md#adb-over-wi-fi) |
| When something is wrong › **Restart** | Reboots the Echo | [below](#restart) |
| When something is wrong › **Factory reset** | Forgets everything | [Factory reset](Reset-and-undo.md#factory-reset) |
| **What the log keeps** | What was said, and each part's detail, in the log | [The log](#the-log) |
| **Backup** | The settings file | [Export and import](#export-and-import) |
| **Approved browsers** | Who may change settings; **Log out** takes one back | [Logging in](#logging-in) |

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="img/settings/card-system--when-something-is-wrong-dark.png">
  <img alt="The When something is wrong card: Log with Show log…, Debug access (Closed) with Open, Restart with Restart…, and Factory reset with Factory reset…" src="img/settings/card-system--when-something-is-wrong-light.png">
</picture>

### The name

The Echo names itself, as Home Assistant's Voice Preview Edition does: its model and the last six characters of its
Wi-Fi address (its MAC address), for example "Echo Dot 3 5695c4". The same in lower case with dashes,
`echo-dot-3-5695c4`, is its device name in ESPHome, its host name on the network (`echo-dot-3-5695c4.local`) and
the start of its entity ids.

The name never changes, not even with a factory reset, and the settings page cannot change it. To call it "Kitchen
Echo", rename it in Home Assistant; to tell Echos apart on the settings page, give each [a note](#a-note).

### The log

**Show log…** opens the Echo's log (`boot.log`) with a filter, its older part, and a download for bug reports.
The Sendspin token is blanked out in it; the rest travels unencrypted, as the whole page does. How to read it:
[Reading the log](Reading-the-log.md).

**What the log keeps**: the log is slim by default and leaves out what was said. **Words and names in the log**
keeps it; the other switches add each part's detail for troubleshooting and go off again a day later. See
[What the log keeps](Reading-the-log.md#what-the-log-keeps).

### Restart

**Restart…** reboots the Echo, as pulling the plug does. Nothing is forgotten. It is for an Echo that is stuck while
its settings page still answers; it is back in about a minute. Home Assistant has the same as its "Restart" button.

## What travels unencrypted

The page is plain HTTP, so it never shows keys or tokens.

- Every request and answer is signed with your browser's key, so nobody on your network can change a setting in
  your name.
- Passwords (the Wi-Fi's, Music Assistant's token) are sealed before they travel.
- The rest of what the page shows (settings, the log) travels unencrypted on your network.

The whole security model: [docs/SECURITY.md](../SECURITY.md#settings-page).

## When something goes wrong

### The page does not load

- **The address changed?** "Web UI address" on the Echo's device page in Home Assistant has the current one.
- **The Echo's software is down?** Then Home Assistant shows the Echo unavailable too:
  [Home Assistant connection](Home-Assistant-connection.md).
- **From another network or VLAN:** the page answers on TCP port 28931. Your router must route between the two
  networks and let that port through.

### "Something else waits for the action button, or did a moment ago"

Debug access, a plugin's install or another browser's login has the button, or had it a moment ago. **Do not press
for this login.** The page keeps asking by itself and says "Waiting… press the action button" once the Echo has
taken your login: leave it open.

### "Another browser asked to log in at the same time"

Two unknown browsers asked at once, and the Echo cannot tell which one is yours, so it lets neither in. The ring goes
dark, and a press is an ordinary press. **Do not press.**

- No login is taken until half a minute after the minute of the browser that asked first, and not while the two
  keep asking against each other. Your page keeps asking by itself.
- **If the other browser is not yours and it keeps happening**, something on your network keeps asking. It can delay
  your login this way for as long as it keeps at it, but it cannot get in with your press. Log in through another
  Echo of the network, which takes no button, and look in the log for `a second browser asked to log in`.

### "… waits for the action button first"

You asked for Debug access or a plugin's install while a login has the button. A press now serves that login, so the
page asks nothing of you. It asks again by itself when the login is over (within its minute), and the Echo takes no
other login in between.

### "Too many requests to log in came to this Echo"

More than 40 requests in ten seconds came from one address, or more than 120 from all. The page waits and asks
again. If devices on your network keep asking that fast, they keep every new login out while they do: log in through
another of your Echos then.

### "The button was not pressed within a minute"

The login ran out. Press **Ask the Echo** again, wait for "Waiting… press the action button", then press.

### "The Echo takes a login only from its own page"

The Echo could not tell that the page is its own, so it did not ask for the button. This keeps web sites from asking
for a login. Open `http://<echo-ip>:28931` and log in there. If you use a reverse proxy over plain HTTP, set it to pass
the `Host` header on (nginx: `proxy_set_header Host $host;`).

### The second browser has to wait

That is on purpose: half a minute after any wait for the button, up to a minute and a half right after an update. The
page waits by itself. Why: [One thing waits for the button at a time](#one-thing-waits-for-the-button-at-a-time).

### Other Echos are missing from the lists, or their pages do not open

- **The page came through an HTTPS reverse proxy:** the browser does not let it call other Echos over plain HTTP.
  Open `http://<echo-ip>:28931` directly.
- **An Echo on another subnet** does not show up by itself: add it by address on the Echos page.

### Download from Amazon says this Echo cannot sign in

"This Echo cannot sign in to Amazon itself: its attestation key would not answer." Download on another Echo and
bring the models over with [Copy models](#copy-models).
