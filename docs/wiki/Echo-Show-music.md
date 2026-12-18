# Music Assistant on the Echo Show

The Echo Show's music page: what plays, the queue, Music Assistant's library and search, the speakers it plays
together with, and a party's QR code. How the music page comes up by itself, and how to make it the home screen,
is on [Echo Show](Echo-Show.md#music-on-the-screen).

> [!TIP]
> **The short version.** Playing needs nothing to set up. For the queue, library, search and speakers, make a
> long-lived token in Music Assistant (your profile, **Long-lived tokens**, **Create**) and paste it on the Echo's
> settings page: **Music & Bluetooth › Music Assistant › Music Assistant on the screen › Connect…**.

- [The music page](#the-music-page)
- [Speakers](#speakers)
- [Party](#party)
- [Connecting Music Assistant](#connecting-music-assistant)
- [Showing only some speakers](#showing-only-some-speakers)
- [When something goes wrong](#when-something-goes-wrong)

## The music page

The music page has five tabs down its left side (six during a party). The face's button above them goes back to the
face. You open it from the menu at the top of the screen (**Music**), by tapping what plays under the face, or it
comes by itself ([Music on the screen](Echo-Show.md#music-on-the-screen)).

![The Playing tab: the cover on the left; on the right the speaker it plays on, title, artist and album, a position bar, shuffle, previous, pause, next and repeat buttons, and a volume slider. The tabs Playing, Queue, Library, Search and Speakers run down the left side.](img/screen/music-now.png)

| Tab | What it has |
|---|---|
| **Playing** | The cover, title, artist and album; where the track is (drag the bar to move in it); shuffle, previous, play/pause, next, repeat (tap again: one track, then off); the group's volume. At the top, beside a small speaker: where it plays (this Echo, or the group it plays in); tap it for the speakers. |
| **Queue** | What this Echo's queue holds, the current track marked. Tap a track to play from there; long press it to remove it. **Shuffle** and **Clear** (asks first) above. |
| **Library** | Artists, albums, playlists, tracks, radio, podcasts and audiobooks, by name; more load as you scroll. An artist opens its albums, an album or a playlist its tracks, each with **Play**, **Shuffle**, **+** (to the end of the queue) and **Radio** (Music Assistant's radio mode: more like it). Tap the Library tab again to go back to its top. |
| **Search** | Type on the screen's keyboard; Music Assistant searches once you pause (all its providers, not only the library). Results come grouped: artists, albums, songs, playlists, radio. **Done** hides the keyboard. |
| **Speakers** | Every player Music Assistant has (below). |
| **Party** | Only while Music Assistant's Party plugin lets guests in (below). |

**Anywhere in the library or the search results:** tap a song to play it at once. Long press anything for **Play
now**, **Play next**, **Add to queue**, **Start radio**.

Playing, and the face's line of what plays, need nothing to set up. The other tabs need a token from Music
Assistant ([Connecting Music Assistant](#connecting-music-assistant)); until then they say how to connect.

## Speakers

![The Speakers tab: a group volume on top, then each speaker with a tick or an empty circle and its own volume slider.](img/screen/music-speakers.png)

- A tick marks a speaker that plays together with this Echo: tap one to add it or take it out. A speaker without a
  circle cannot play together with this Echo, as Music Assistant says.
- Each speaker's volume is beside it, the whole group's on top.
- Long press a speaker to play what it plays here instead.
- Joined to another speaker's group, the page says so, with **Leave**.
- **In a multi-channel speaker** (Music Assistant 2.11: two Echos as one stereo pair, for example), this Echo has no
  player of its own in Music Assistant: the pair's player is this Echo's then, with its queue and volume. The Echo
  learns which pair it is in from Music Assistant when the pair is made or the Echo connects again.

## Party

The Party tab shows only while Music Assistant's Party plugin lets guests in (its **Guest access** on). It has the
plugin's QR code, big, with the party's name and words and the address beneath it. Guests scan it with a phone's
camera and add songs to the queue, without an app or an account.

- The screen stays on while this tab is in front.
- With the plugin's anti burn-in on, code and words change sides every 10 minutes, as on the plugin's own dashboard.
- Guest access switched off: the tab goes within 10 seconds.
- A new code (the plugin makes one when the last ran out, 8 hours by default) shows within a minute.

## Connecting Music Assistant

**Playing needs nothing to set up**: Music Assistant plays on the Echo over Sendspin and says what plays. The queue,
the library, search and the speakers need Music Assistant's own interface, which wants a token. Until you connect,
those tabs say how.

1. In Music Assistant, open your profile (the person icon), **Long-lived tokens**, **Create**, and copy the token.
2. On the Echo's settings page, **Music & Bluetooth › Music Assistant › Music Assistant on the screen**, press
   **Connect…** and paste it.

The page sends the token sealed for that Echo, which keeps it and never shows it again.

**The address.** Left empty, it is taken from the Music Assistant that plays on the Echo when you save (port 8095),
and kept: the token only ever goes there. A Music Assistant that moves needs **Connect…** again (or its address
given). If nothing has played on the Echo yet, give the address yourself. An IP address is safer than a name: a name
(above all a `.local` one) goes to whoever answers to it on your network.

The row then says how it stands:

| The row says | What it means |
|---|---|
| **Not connected** | no token yet |
| **Waiting for Music Assistant** | the token is saved, not connected yet. Without an address, the Echo learns it once Music Assistant plays on it. |
| **Connected** | all tabs work. "this Echo is not one of its players yet" under it: Music Assistant has not added the Echo as a player. With Music Assistant 2.11 every Echo said this before the release of 2026-12-18: update the Echo |
| **Token refused** | make a new token in Music Assistant and connect again |
| **Not reachable** | the Echo cannot reach that address; the reason is under it |

**Disconnect** forgets the token.

**Behind a proxy that serves HTTPS**, give it as `https://<name>` (or `wss://`; port 443 unless you name one). The
Echo then talks to it encrypted and checks its certificate as for Home Assistant's media (**System › This Echo ›
Check HTTPS certificates**). `http://` and `https://` of one host are two addresses: switching between them takes
the token again.

## Showing only some speakers

The Echo sees what the token's user sees. To show only some speakers on an Echo Show:

1. In Music Assistant, **Settings**, user management: make a user of its own with the role "user" (an admin sees
   every speaker, whatever its filter).
2. Allow it those speakers and the Echo itself.
3. Log in as that user and make the long-lived token there.

Music Assistant then leaves the other speakers out of what that user is told. That hides them from the Echo; it is no
lock on them.

## When something goes wrong

### Queue, Library, Search and Speakers say how to connect

Music Assistant's token is missing. See [Connecting Music Assistant](#connecting-music-assistant). Playing works
without it.

### The music tabs stopped working after Music Assistant moved

The token only ever goes to the address saved with it. Press **Connect…** again, or give the new address. The same
when you switch between `http://` and `https://`.

### "Token refused"

Music Assistant no longer takes the token (deleted, or made for another user). Make a new one and press **Change…**
([Connecting Music Assistant](#connecting-music-assistant)).

### "Not reachable"

The Echo cannot reach the saved address: Music Assistant moved, is down, or the address is wrong. The reason is under
the row. Press **Change…** and give the right address.

### A speaker cannot be added to the group

A speaker without a circle cannot play together with this Echo: Music Assistant says so. Speakers you do not see at
all are hidden from the token's user ([Showing only some speakers](#showing-only-some-speakers)).
