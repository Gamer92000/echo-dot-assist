# Copying plugins to your other Echos

Install a plugin on one Echo and copy it, with its settings and files, to your other Echos from the settings page.
An official plugin you accepted on one Echo can then go to the others without pressing each one's action button.
The basics of plugins are on [Plugins](Plugins.md).

> [!TIP]
> **The short version.** Log this browser in to both Echos, open **Plugins › Copy plugins**, click the Echo each row
> should come from and press **Copy**. An Echo that got a plugin this way shows a note until you hold its action
> button for a second.

- [How to copy](#how-to-copy)
- [Without the other Echo's button](#without-the-other-echos-button)
- [What is copied](#what-is-copied)
- [The note it leaves](#the-note-it-leaves)
- [When something goes wrong](#when-something-goes-wrong)

## How to copy

**Copy plugins**, the card at the foot of the Plugins page, needs another Echo this browser is logged in to. It is a
table like [Compare & copy](Settings-page.md#compare-and-copy): a row for each plugin, its settings and each file you
gave it, a column per Echo.

1. Click the Echo a row should come from.
2. Press **Copy**. The page installs the plugin first, then its settings, then its files, Echo by Echo, and says what
   came of each.

## Without the other Echo's button

An official plugin you accepted on one Echo with its action button is installed on the others without theirs, when:

- both Echos are in one network (Echos page: "In the network"),
- neither is in Kiosk Satellite mode,
- plugins are switched on on the Echo that gets it,
- and this browser is logged in to both.

In every other case the Echo that gets it shows the usual dialog, with the reason, and waits for its own button: a
plugin from a file, an Echo outside the network, plugins switched off there, a version the Echo cannot compare with
the one it has, or a version older than one it has seen in the plugin index or that was installed on it before (also
when the plugin was removed since). An update that is what that Echo accepted already needs neither.

## What is copied

- Secrets never: the row says "Not set here" on the Echo that got the plugin.
- A file both Echos have is not sent again.
- Whether a plugin is switched on is not copied.
- **What it keeps** (its data) only if you pick it: see
  [Its data](Plugin-permissions.md#its-data).
- A plugin that hears every request asks for its second press on the Echo it goes to.

## The note it leaves

The Echo that got a plugin without its button checks the package as it checks any, and says so afterwards:

- a note at the top of every page of its settings, and of your other Echos' pages while they show their neighbours and
  this browser is logged in to it ("… was installed on … without its action button … The voucher that stood in for the
  press named …; the browser … brought the package");
- a line in its log;
- the `synced` event of Home Assistant's "Plugin" entity (sent once Home Assistant is connected, if it was not).

The Echo the note names is the one the voucher named. Any Echo of your network can make such a voucher, so it is not
proof of where the plugin came from. The note names the browser that brought the plugin with the first digits of its
key, which **System › Approved browsers** shows too: a browser's name is whatever it called itself.

**Dismissing the note.** The browser that copied the plugin cannot dismiss it with a click. **Dismiss with the action
button** asks you to **hold that Echo's action button for a second** and let go (on an Echo Show: both volume keys
together for a second, let go before two).

- A short press does not dismiss. It does what it always does (answers a call, pauses music, starts the assistant), so
  nothing that makes you press takes the note off. Home Assistant's "Button" entity hears no hold for it.
- Only another browser, one you let in with that very Echo's button, sees a plain **Dismiss**. To get one, log a
  browser out there and in again with that Echo's button once. After the update of 2026-11-20 no browser is one yet,
  and one that came in through another Echo never is.
- An Echo waits for that hold three times an hour at most, whichever notes and whoever asks (the page says when the
  next is due), so no browser can keep the ring asking.
- A dismissal takes off the notes that showed when you asked, not one that came meanwhile.
- Sixteen such notes can stand on an Echo. With sixteen standing, read or not, it takes no further plugin without its
  button.
- An Echo that once saw a wrongly high version of a plugin in the plugin index asks for its button for every copy of
  that plugin from then on. Only a [factory reset](Reset-and-undo.md#factory-reset) forgets it.

## When something goes wrong

### The other Echo asks for its own button

One of the conditions in [Without the other Echo's button](#without-the-other-echos-button) does not hold, and the
dialog on that Echo says which. Press that Echo's action button to accept the plugin there, or put both Echos into one
network ([Several Echos](Several-Echos.md)).

### The note cannot be dismissed with a click

That is on purpose: the browser that brought the plugin cannot take off the note it caused. Hold that Echo's action
button for a second, or dismiss it from another browser you let in with that Echo's own button
([The note it leaves](#the-note-it-leaves)).

### Every copy asks for the button now

Sixteen notes stand on that Echo, or it once saw a wrongly high version of that plugin in the plugin index. Dismiss the
notes; the second only a factory reset forgets ([The note it leaves](#the-note-it-leaves)).

### A secret setting is empty on the other Echo

Secrets are never copied: the row says "Not set here". Type it on that Echo's card.
