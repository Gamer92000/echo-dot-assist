# The plugin index, updates and withdrawals

How the Echo talks to the plugin index, how your plugins are updated, and what happens when the index withdraws one.
The basics (what a plugin is, how to install one) are on [Plugins](Plugins.md).

> [!TIP]
> **The short version.** The Echo asks the plugin index only when you browse or install, and once a day for the list
> of withdrawn plugins. An update of a plugin that asks for no more than you accepted installs without the action
> button; anything more waits for your press, and the old version keeps running meanwhile.

- [When the Echo asks the index](#when-the-echo-asks-the-index)
- [When the list is not taken](#when-the-list-is-not-taken)
- [Taking the index's word on what you have](#taking-the-indexs-word-on-what-you-have)
- [Updates of a plugin](#updates-of-a-plugin)
- [Withdrawn plugins](#withdrawn-plugins)
- [When the Echo itself is updated](#when-the-echo-itself-is-updated)
- [When something goes wrong](#when-something-goes-wrong)

## When the Echo asks the index

The Echo fetches the list itself from GitHub Pages, which sees the Echo's address, which files it asks for, and
"hassmic" as what asks: no version, nothing else. It asks:

- when **Browse plugins** is opened, or the Plugins page while plugins are switched on (not again within an hour);
- when you press **Look again**, **Install** or **Update** (an Install or Update right after the index published looks
  once more by itself);
- for the list of [withdrawn plugins](#withdrawn-plugins), once a day by itself;
- to take the index's listing of plugins you have (below): about a minute after it starts, when its network comes
  back (at most once in five minutes), and every hour while that did not work.

## When the list is not taken

The page says why:

| Message | What it means |
|---|---|
| cannot reach the plugin index | The Echo has no internet. Download the `.hmp` on a computer from the index's page and use **Install from file…**. |
| a signature that does not hold | The list is not the index's. Nothing of it is taken. |
| an older list than this Echo has seen, or than this hassmic takes | Someone serves an old copy of the index. Nothing of it is taken. |
| made with a newer revocation list | The site's files are from two different moments. Wait a minute and look again. |
| a list dated more than a day ahead | The Echo's clock is behind (see [time](In-Home-Assistant.md#time-and-time-zone)). |

Beside a list that was taken it may say that the index's list of withdrawn plugins is older than the one the Echo
has (another Echo handed a newer one over first): the Echo keeps its own.

## Taking the index's word on what you have

Every package the index lists carries the index's signed word on it: its **listing**, which says whether it is
official or community. Now and then the index signs that word anew for a version you already have: with a new key,
or because a community plugin became official. The Echo then takes the new listing by itself.

- It is the same version, so nothing is installed and no button is needed; settings and files stay.
- The plugin's row says "Taking the index's listing of it…". Where that fails, it says why, with **Take its listing**
  to try again; a failure of the moment is also tried again at the next look.
- A plugin whose listing the Echo cannot read (made with another key of the index) counts as installed from a file
  until then. With community plugins off it does not run meanwhile, and its card says so. The Echo looks by itself,
  so you need not open the Plugins page.
- A listing that only uses the index's old key, while a new key is being brought in, is taken by the daily look.
- A version the index no longer lists, or lists with nothing this Echo can take, cannot be moved this way. It stays a
  file's (with community plugins off: stopped) until you install a version the index lists, or switch community
  plugins on. The daily look still asks, so a version listed again is moved within a day.

## Updates of a plugin

An update installs **without the button** only when it asks for what you accepted or less: everything it may do and
every setting row as before, or a capability or a row gone, a smaller quota, fewer or smaller files.

Anything else waits for the button, and until then the version installed keeps running. The dialog lists each change
as "New: …", "More: …" or "Changed: …":

- another capability, a larger quota, another row of any kind;
- a row renamed, or with another explanation, preset or range;
- other files in a file list;
- another name, another description of itself, or another address behind "Source and issues" (shown as they would
  be);
- a change this version of the Echo's software does not understand;
- where it comes from: a version installed from the index as official is replaced by a community one, or by one from
  a file, only with the button ("Changed: Comes from …"); the same for one whose listing is from an index older than
  this Echo takes (it counts as a file's).

Shown, but without a press:

- more memory or threads ("Its limits change");
- the label beside the version's number, and the licence's name.

Never an update: another author's key, or a lower or the same version number.

**A plugin that stops being a wake word plugin** (it no longer "hears the microphone all the time") is a new
install: it waits for the action button and says that the files you gave it and the data it kept will be deleted.
Once it runs, they are, after its old version has stopped and before the new one starts. Its settings stay.

### What a plugin needs of the Echo's software

Each plugin says what it needs of the Echo's software: the basics every plugin uses, and each thing it asks for, each
at a version. A later version of the Echo's software only ever adds to each, so **a plugin keeps running under every
later update**.

- A plugin that needs a version this Echo does not have yet is refused at install with "needs a newer hassmic" and
  what it needs ("needs a newer hassmic: net.lan 2"). Browse plugins offers the newest version this Echo runs
  instead; the row says what each version speaks.
- An update that needs a later version of something it already had installs without the button when that version
  only says more of the same. The dialog lists it ("It speaks a later version of the plugin protocol").
- One that comes to need a version that lets a plugin do more than you accepted asks for the button, as a new
  capability does ("More: Speaks net.lan 2, was 1, which lets a plugin do more"). An update that skips versions has a
  line for each one between.
- The install dialog, an update that asks anew, and the card say under each thing what every later version it needs
  adds ("From net.lan 2: ...").

### Pushing a plugin from your PC

For an Echo without internet: `scripts/ota-push.sh --plugin <file.hmp> [host]` sends a listed plugin's package (as the
index's site has it, `packages/<id>-<version>.hmp`) after the [update of the Echo](Updates.md#pushing-an-update-from-your-pc).

- The Echo takes it only as an update of a plugin you accepted there before, under the rule above: listed, the same
  author, nothing new to accept.
- Anything else it refuses, the script prints why, and the settings page is where you install it.
- It needs `secrets/update.key`, as the push itself.

## Withdrawn plugins

The plugin index can withdraw any plugin, official ones included, and one installed from a file (by its name or its
author's key), with a reason.

- Such a plugin is stopped and kept. Its card says "the plugin index withdrew this version: …", and that version
  cannot be installed again.
- **Removing it is your choice**, and so is **Run it anyway…** on its card: the Echo waits for its action button,
  and the plugin then runs with what you accepted for it, until the index publishes another list that names it again
  (then it stops again and you are asked anew).
- A list that no longer names it starts it again by itself.
- A withdrawn wake word engine stops like any other: no wake word is heard (never Amazon's in its place), and the
  page says to choose another engine or run it anyway.

**How the Echo learns of withdrawals**, by itself, while plugins are on and one is installed:

- It asks the index for that list once a day at a random time: that file and its signature only, a request to GitHub
  Pages that names no plugin and no version.
- It takes the list from the other Echos of your network and hands its own on, so an Echo kept off the internet
  learns of it too. Only Echos of your network can ask for it, but the hourly word each Echo sends shows anyone on the
  network that it has plugins.
- Every look at the index brings it as well. It never goes back to an older list.

The **Withdrawn plugins** row on the Plugins page shows the list's date and when the Echo last had word that it is
the newest: the index's answer, or a newer list from another Echo (counted from the day that list was made; the same
list from another Echo is no word).

> [!WARNING]
> After **seven days without such word**, while plugins run, the Plugins page and the Overview warn. Also when the
> Echo does not know when it last had word, or after an update that wants a newer list than the one it has (what that
> one withdraws stays withdrawn meanwhile). An Echo of your network that misbehaves can hold a newer list back from
> the others for as long as it keeps at it, so an Echo kept off the internet relies on its neighbours, and this
> warning is what tells you. With plugins off, none of this is asked or told.

## When the Echo itself is updated

An [update of the Echo's software](Updates.md) never needs new builds of your plugins, so nothing of the plugins holds
an update back, and nothing is fetched for one.

- **The self test waits for the wake word plugin** where it ran before. A wake word plugin that listened before and does
  not under the update (its launcher, its sandbox, a program that is not the one you accepted) makes the update a bad
  one: it does not become the copy the Echo falls back to. Nothing goes back for that: the update keeps running, and
  only the fallback copy stays the one before.
- It does not wait for a plugin you switched off (or plugins off), one the index withdrew, or one that needs a newer
  version (after the Echo fell back).
- Nor for one that ran as listed by the index and whose listing the update cannot read (a new index key) while
  community plugins are off: that update moves the listing itself at its first look, and becomes the fallback as soon
  as the plugin listens again (the Echo asks every 10 seconds).
- **Your other plugins wait for the self test** at every start (a few seconds, usually) and start once it passed. With
  no microphone sound within its 30 seconds, they do not start in that run.
- A plugin that ran as a file's or by a community listing (community plugins on then) and stops once they are off is
  your choice, as with any file.
- After the Echo fell back to an older version (an update that did not stay), a plugin installed under the newer one
  is kept, with its settings and files, and does not start. Its card says why, and it runs again once the Echo runs a
  version that has what it needs. If it is the wake word engine, Amazon's wake word listens meanwhile.

## When something goes wrong

### Browse plugins shows nothing, or an error

See [When the list is not taken](#when-the-list-is-not-taken). An Echo with no internet: download the package on a
computer and use **Install from file…**, or [push it from your PC](#pushing-a-plugin-from-your-pc).

### The plugins warn that the list of withdrawn plugins is old

Seven days without word from the index or a newer list from another Echo. Give the Echo internet access, or check that
your other Echos have it. See [Withdrawn plugins](#withdrawn-plugins).

### An update of a plugin waits for the button

It asks for more than you accepted: the dialog lists what, as "New: …", "More: …" or "Changed: …". The version
installed keeps running until you press. See [Updates of a plugin](#updates-of-a-plugin).

### A plugin stopped after the Echo went back to an older version

It needs a newer version of the Echo's software than now runs. It starts again once the Echo runs one that has what it
needs. See [When the Echo itself is updated](#when-the-echo-itself-is-updated).
