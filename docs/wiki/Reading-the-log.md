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

## What the log keeps

By default the log is slim: the start, errors, what changed, and a line for each request. Each part of the Echo
can add its detail, for looking into trouble: the System page, card **What the log keeps**.

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="img/settings/card-system--what-the-log-keeps-dark.png">
  <img alt="The What the log keeps card on the settings page's System page: Log detail, then Words and names in the log and a switch for each part's detail." src="img/settings/card-system--what-the-log-keeps-light.png">
</picture>

- **Words and names in the log** (off by default): what was said to the Echo and what it answered, and names
  people gave (timers, Wi-Fi networks, Bluetooth devices, the addresses of what it plays). Off, such a line says
  only how long the text was, for example `transcript: (23 characters, not logged)`: you still see when the Echo
  was spoken to, not what was said. The log stays on the Echo for days, across restarts. A plugin that hears
  requests or takes calls has its lines written the same way: its name stays, the rest is lengths.
- **Requests and wake words**, **Arbitration and Drop In**, **Music and volume**, **Bluetooth**, **Network and
  links**, **Plugins**, **Lights, screen and sensors** (all off): every step of that part. Switch on the one you
  are looking into, make the trouble happen again, then open the log. All of them go off again by themselves a day
  after the last one was switched on; the card says how long is left. After a restart the Echo counts that day by
  the clock, once it has the time again, and never keeps them on for more than a day of running.

For a bug report, switch on the part it is about before you make it happen again.

## The times

Each line starts with the time in UTC once the Echo has the time from Home Assistant, and with `boot+<seconds>`
(seconds since the Echo started) before that. The settings page shows those times in your browser's time zone; the
file itself (the download, or over adb) keeps UTC.

Behind the firewall only Home Assistant sets the clock (on connecting and every 6 hours), unless
**System › Time › Time from the internet** is on. A log that stays at `boot+` means the Echo never got the time: see
[the clock](Home-Assistant-connection.md#the-clock-is-wrong-certificates-are-not-yet-valid).

When you report something, say when it happened in your local time and your time zone, so the lines can be found.

## Lines worth knowing

Lines marked *(detail)* are written only while that part's detail is on (above).

| Line | Means |
|---|---|
| `transcript: ...`, `reply: ...` | what Home Assistant heard and answered (only the length while **Words and names in the log** is off) |
| `wake: ALEXA type=2 ...` *(detail: Requests)* | the wake word engine heard the wake word and the Echo took it |
| `wake: ALEXA type=0 ...` *(detail: Requests)* | a [near miss](Words-used-here.md): something close, not taken (no sound, no light) |
| `client connected (1, encrypted)` *(detail: Network)* | Home Assistant connected, with its key |
| `voice assistant: subscribed` *(detail: Network)* | Home Assistant's voice assistant is there: requests can start |
| `client disconnected (0 left)` *(detail: Network)* | Home Assistant's link ended; nothing after it means it never came back |
| `wake word: no Home Assistant link, nothing started` | heard, but no Home Assistant to send it to |
| `pipeline: nothing said` | Home Assistant's speech-to-text found no words |
| `wake: the word ends -180 ms from Pryon's end ...` *(detail: Requests)* | where the request started after the wake word ([why](Wake-word-end.md)) |
| `wake word in the request: the pause after it shortened by 670 ms` *(detail: Requests)* | you paused after the wake word; Home Assistant got that pause shorter, so it did not take it for the end of your request ([why](Wake-word-end.md#wake-word-in-the-request)) |
| `arbitration: a0dbbafe heard it, score 1791, +233 ms` *(detail: Arbitration)* | another Echo heard the same wake word, and how late its claim came ([Several Echos](Several-Echos.md#how-long-they-wait)) |
| `net: cannot resolve ...`, `net: cannot connect to ...`, `... IPv4, public: connect: ...` | the Echo could not fetch a reply, announcement or media: [No sound from replies](Music-and-volume.md#no-sound-from-replies-announcements-or-media) |
| `media: ...: an address of ... bytes, longer than the 8191 this Echo takes: not fetched` | Home Assistant sent an address too long to fetch: [No sound from replies](Music-and-volume.md#no-sound-from-replies-announcements-or-media) |
| `media: ... nothing came for 15 s` | a reply, announcement or media stopped coming in the middle: [A reply plays twice](Music-and-volume.md#a-reply-plays-twice-or-starts-over) |
| `... does not check out` | an `https://` certificate was refused: [Home Assistant on HTTPS](Music-and-volume.md#home-assistant-on-https) |
| `encryption: key change refused (plaintext connection ...)` | Home Assistant is too old to give the key: [the encryption key](Home-Assistant-connection.md#home-assistant-could-not-give-this-echo-its-encryption-key) |
| `== update ...` | root at work on an update, `== update rejected: ...` one it refused ([Updates](Updates.md)) |
| `another hassmic is running already (pid ...)`, `another hassmic is running, started by hand? pid ...` | a second hassmic was started, by hand or by a script, while one runs. Only one can have the microphone. The second line names the one that runs: restart the Echo, and remove whatever starts it. `hassmic --version` prints the version; `-V` does not, it starts a satellite |
| `hassmic ... ended but is stuck in the kernel ...` | an earlier hassmic did not end properly: unplug the Echo for 10 seconds |
| `hassmic exited rc=..., restart in 3 s` | hassmic stopped and is being started again: worth reporting with the lines before it |

Many lines of root's scripts (updates, the firewall, Wi-Fi) start with `== `.
