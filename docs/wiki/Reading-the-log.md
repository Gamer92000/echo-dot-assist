# Reading the log

Nearly every question about what an Echo did is answered in its log, `boot.log`. Every bug report needs the part
around the time it happened.

## Where it is

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="img/settings/card-system--when-something-is-wrong-dark.png">
  <img alt="The When something is wrong card on the settings page's System page: Log with a Show log… button, then Debug access, Restart and Factory reset." src="img/settings/card-system--when-something-is-wrong-light.png">
</picture>

- **On the settings page:** the System page, card **When something is wrong**, **Log › Show log…**. It has a filter,
  the older part (`boot.log.1`) when you tick **With the older part**, and **Download** for bug reports. The
  settings page is `http://<echo-ip>:28931/`, or **Visit** on the Echo's device page in Home Assistant.
- **Over adb** (USB, or [over Wi-Fi](Advanced.md#adb-over-wi-fi)):

  ```sh
  adb shell tail -50 /data/local/hassmic/boot.log
  adb shell cat /data/local/hassmic/boot.log > boot.log     # all of it, onto the PC
  ```

**Before you post it:** the log names your Echos, their addresses and when they were spoken to. The settings page
blanks the Sendspin pairing token (a secret) in what it shows and downloads; a copy taken over adb still has it.
Look over the rest before you paste it anywhere.

## The times

Each line starts with the time in UTC once the Echo has the time from Home Assistant, and with `boot+<seconds>`
(seconds since the Echo started) before that. The settings page shows those times in your browser's time zone; the
file itself (the download, or over adb) keeps UTC.

Behind the firewall only Home Assistant sets the clock (on connecting and every 6 hours), unless
**System › Time › Time from the internet** is on. A log that stays at `boot+` means the Echo never got the time: see
[the clock](Home-Assistant-connection.md#the-clock-is-wrong-certificates-are-not-yet-valid).

When you report something, say when it happened in your local time and your time zone, so the lines can be found.

## Lines worth knowing

| Line | Means |
|---|---|
| `wake: ALEXA type=2 ...` | the wake word engine heard the wake word and the Echo took it |
| `wake: ALEXA type=0 ...` | a [near miss](Words-used-here.md): something close, not taken (no sound, no light) |
| `client connected (1, encrypted)` | Home Assistant connected, with its key |
| `voice assistant: subscribed` | Home Assistant's voice assistant is there: requests can start |
| `client disconnected (0 left)` | Home Assistant's link ended; nothing after it means it never came back |
| `wake word: no Home Assistant link, nothing started` | heard, but no Home Assistant to send it to |
| `pipeline: nothing said` | Home Assistant's speech-to-text found no words |
| `wake: the word ends -180 ms from Pryon's end ...` | where the request started after the wake word ([why](Wake-word-end.md)) |
| `arbitration: a0dbbafe heard it, score 1791, +233 ms` | another Echo heard the same wake word, and how late its claim came ([Several Echos](Several-Echos.md#how-long-they-wait)) |
| `net: cannot resolve ...`, `net: cannot connect to ...` | the Echo could not fetch a reply, announcement or media: [No sound from replies](Music-and-volume.md#no-sound-from-replies-announcements-or-media) |
| `... does not check out` | an `https://` certificate was refused: [Home Assistant on HTTPS](Music-and-volume.md#home-assistant-on-https) |
| `encryption: key change refused (plaintext connection ...)` | Home Assistant is too old to give the key: [the encryption key](Home-Assistant-connection.md#home-assistant-could-not-give-this-echo-its-encryption-key) |
| `== update ...` | root at work on an update, `== update rejected: ...` one it refused ([Updates](Updates.md)) |
| `hassmic exited rc=..., restart in 3 s` | hassmic stopped and is being started again: worth reporting with the lines before it |

Many lines of root's scripts (updates, the firewall, Wi-Fi) start with `== `.
