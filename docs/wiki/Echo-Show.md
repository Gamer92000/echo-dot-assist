# Echo Show

What the Echo Show's screen does as a Home Assistant satellite: the face, the menu you pull down from the top, the
home app, music, the clock, words and timers, brightness, and Music Assistant on the screen. This page is for the
**Echo Show 5 and Echo Show 8, both generations**. Showing a Home Assistant dashboard with Kiosk Satellite has
[a page of its own](Kiosk-Satellite.md); the band of light along the bottom of the screen is on
[Light ring](Light-ring.md#echo-show-the-light-band).

> [!TIP]
> **The short version.** The Echo's own screen is small on purpose: the face, a clock and music. The screen is yours
> to give to any app (a dashboard, [Kiosk Satellite](Kiosk-Satellite.md)). Pull down from the top edge for the menu,
> whatever shows. The settings are on the [settings page](Settings-page.md)'s **Screen** page.

- [The screen and your apps](#the-screen-and-your-apps)
- [The Screen page](#the-screen-page)
- [The face](#the-face)
- [The menu at the top](#the-menu-at-the-top)
- [The home app](#the-home-app)
- [Music on the screen](#music-on-the-screen)
- [Clock when idle](#clock-when-idle)
- [Motion and the screen](#motion-and-the-screen)
- [Brightness](#brightness)
- [Accessibility](#accessibility)
- [Words and timers](#words-and-timers)
- [Music Assistant on the screen](#music-assistant-on-the-screen)
- [When something goes wrong](#when-something-goes-wrong)

## The screen and your apps

The Echo's own screen is kept small, so the screen is free for any app you like: [Kiosk Satellite](Kiosk-Satellite.md),
View Assist, a dashboard browser.

- **Installing an app**: `adb install <app>.apk` from your PC, over USB or [adb over Wi-Fi](Advanced.md#adb-over-wi-fi).
  Amazon's WebView is there for apps that show web pages.
- **The microphone**: only one app can use it at a time, and the Echo's voice satellite has it. An app that runs a
  voice satellite of its own has to run without its microphone, as a display only.
- **Back**: over an app, swipe along the bottom edge of the screen (the light band), left or right.

## The Screen page

The screen's settings are on the settings page's **Screen** page, which only an Echo Show has (connecting Music
Assistant is on the **Music & Bluetooth** page). Its cards:

| Card | What is in it |
|---|---|
| (first card, no title) | **Home app**, **Music on the screen while it plays**, **Light band** |
| **When idle** | **Screen sleeps after**, **Clock when idle**, **Date language**, and the two motion switches |
| **Brightness** (on the Echo Show 8 2nd gen: **Brightness and colour**) | **Adaptive brightness**, **Screen brightness**, **Adaptive brightness adjustment**, and **Adaptive colour** where there is one |
| **Accessibility** | **Android font size**, **Android color correction**, **Android color inversion**, **Android high contrast text** |
| **Words and timers** | **Speech on screen**, **Speech stays for**, **Timers on screen** |

## The face

The face shows on the Echo's own home screen. Its eyes follow the assistant:

![The face on an Echo Show: two rounded eyes, with the time below them.](img/screen/face.png)

| You see | It means |
|---|---|
| eyes wide and cyan | listening |
| eyes glancing up | thinking |
| a mouth moving | the reply plays |
| eyes closed and red | the microphone is off |
| asleep | Do not disturb |
| orange, with a **Stop** button | a timer rings |
| green, with **Answer** and **Decline** | a [Drop In](Drop-In.md) call rings |
| green, with **End** | during a Drop In call |
| orange | the Echo waits to be added to Home Assistant |
| red eyes, "No connection to Home Assistant" | Home Assistant is away, with [that light](Light-ring.md#when-home-assistant-is-away) switched on |

Tap the eyes and they smile.

**Below the eyes**: the clock, in Home Assistant's time zone (12-hour where the Echo's language is US, Canadian or
Australian English), or what Music Assistant plays, with play/pause. Tap it for the music. A request, a ringing timer
or a Drop In bring the face back from the music.

## The menu at the top

Pull down from the top edge of the screen, whatever shows, as on Amazon's own Echo Show.

![The menu pulled down over the face: Home, Music, Do not disturb and Screen off buttons, the track that plays with a pause button, and a volume slider.](img/screen/drawer.png)

In it:

- **Home**: the home app.
- **Face**: shown where the home app is another app, or the music page.
- **Music**: the music page.
- **Do not disturb**.
- **Screen off**: a touch wakes it again.
- **What plays**: tap it for the music.
- **The Echo's volume**.

**Over an app**, start the pull on the thin black strip along the top of the screen: the app never gets that touch,
so it does not scroll or refresh. The menu then shows on a picture of the app; close it (tap below it, or push it
up) and the app is back as it was.

## The home app

**Screen › Home app** picks what the Echo shows at start, and brings back when that app ends or crashes (three times
a minute at most). It does not bring it back while you have the face or the music open. The list shows the apps
installed on the Echo; Android's own (its Music, Downloads, Settings) are left out.

| Choice | What shows |
|---|---|
| Kiosk Satellite (default where it is installed) | the [Kiosk Satellite](Kiosk-Satellite.md) app |
| The face (default otherwise) | [the face](#the-face) |
| The music page | [the music page](Echo-Show-music.md) |
| any app you installed | that app |

A new choice applies at once.

**The music page as home.** The face still comes for a request, a timer or a call (and with its own button on the
page, or the menu's **Face**). The music page comes back, on the tab it was on, once the face has been idle and
untouched for 15 seconds. So the Party tab's QR code stays up through a party. With
[Clock when idle](#clock-when-idle) on, the music page waits as the face does, and the clock takes over after the
same time, until a touch; not on the Party tab, which keeps the screen on.

## Music on the screen

**Screen › Music on the screen while it plays**, off by default. While a track from Music Assistant plays on this
Echo, the Playing tab (the big cover) shows instead, until the music stops.

| Choice | What it covers |
|---|---|
| **Off** (default) | nothing: open the music yourself |
| **In place of the face** | the face only. An app in front (Kiosk Satellite, a dashboard) stays. |
| **In place of the home app too** | also the app chosen as home (or Kiosk Satellite); that app comes back when the music stops. Other apps are left alone. |

- A pause keeps the music page, and so does the gap between two tracks.
- A request, a call or a ringing timer bring the face; the music page comes back when they are over.
- It goes away by itself only while it still shows the Playing tab. Browse the library or search, and it stays, as if
  you had opened it yourself (the menu's **Home** brings the home app back).
- Choosing the face or the home app yourself (the menu's **Face** or **Home**, the face button on the music page), or
  going back to the app, keeps the music page away until the music has stopped. A face chosen that way stays, as it
  always has, until the menu's **Home** brings the home app back.

## Clock when idle

**Screen › When idle › Clock when idle**, off by default. A clock for the nightstand: where the screen would go dark,
it shows the time across the whole screen instead, with the date under it.

The date is in the [language you speak](Wake-words.md#the-language-you-speak). To have it in another one, pick it in
**Screen › When idle › Date language**. That changes the date only, here and in the menu pulled down from the
top (which shows the date while no music does).

![The clock when idle: the time in large white digits, and the date below it.](img/screen/clock.png)

- **When it comes**: after **Screen › When idle › Screen sleeps after** (5 minutes by default, up to 120; 0: never),
  or after 1 minute with the microphone off or in Do not disturb (the clock then says so on a line under it). Until
  then the face shows as always. Timers on the screen keep it on, whatever this says.
- **The time** is in Home Assistant's time zone, 12-hour where the face's clock is.
- **What brings the face back**: a touch on the clock (that touch does nothing else), and anything the Echo does: a
  request, a ringing timer (with its **Stop**), a Drop In, the volume, music starting.
- Music playing shows its bar under the clock.
- With an app or the music page in front, the screen goes dark as before.
- **Brightness** follows the [Brightness](#brightness) card: **Adaptive brightness** dims the clock at night.

## Motion and the screen

**Screen › When idle › Motion keeps the screen on** and **Motion wakes the screen**, both experimental and off by
default. They show only while [Wi-Fi motion](Sensors.md#wi-fi-motion) is on: a presence sensor of sorts for the
screen.

- **Motion keeps the screen on**: motion counts as something happening. The screen goes dark, or shows the clock,
  only once nobody moved for **Screen sleeps after** (plus the sensor's own 30 seconds). Over an app too.
- **Motion wakes the screen**: a dark screen comes on as motion starts, showing whatever it showed, and the clock
  gives way to the face. With only the first switch on, motion under the clock leaves the clock alone.
- **Neither works in Do not disturb**, so the night stays dark.
- A screen put out with **Screen off** in the menu stays dark until it is touched or the Echo wakes it itself (a
  request, a timer). That is forgotten after an update, a restart, or whenever the screen's program starts anew (a
  new **Light band** height, or after it stopped): then motion wakes it again.
- Wi-Fi motion sees movement between the Echo and the router, also in the next room, so expect the screen to come on
  for someone passing there now and then.

## Brightness

**Screen › Brightness** (on the Echo Show 8 2nd gen: **Brightness and colour**) sets the screen as a stock Echo
Show's Display settings do. Home Assistant has the same three settings as entities.

| Setting | What it does | Default |
|---|---|---|
| **Adaptive brightness** | Follows the room's light, on Amazon's own curve | off |
| **Screen brightness** | One fixed level, with adaptive brightness off | 47 % (what the Echo ran at before) |
| **Adaptive brightness adjustment** | With adaptive on: Amazon's curve brighter (up to +100) or dimmer (down to −100), as the stock slider does. At +100 a dark room's near-black screen is about as bright as 55 % without adaptive. | 0 |

Amazon's curve is dark: under about 5 lux the screen is barely lit, and it is near full brightness only from about
100 lux. If that is too dim, raise **Adaptive brightness adjustment**.

**With Kiosk Satellite installed**, the Echo switches off the app's own adaptive brightness (stopping the app for a
moment), so these settings set the screen. Switched on again in the app, it goes off again within seconds.

### Adaptive colour

**Echo Show 8 2nd gen only.** **Screen › Brightness and colour › Adaptive colour** is Amazon's "Adaptive Color": it
warms the screen's white with the room's light, which can turn a dashboard yellow at night. **Off by default.**

- Switch it on to follow the room's light again; your choice survives a restart.
- The switch shows the device's confirmed state, so a change can take a few seconds to appear.
- It is hidden while the display service is unavailable.
- Amazon switches it off by itself while a video plays, and back on after.
- Going back to stock Alexa restores the original setting.

## Accessibility

**Screen › Accessibility** controls Android's display accessibility settings on Echo Shows, applying live within a few
seconds. Home Assistant has the same four settings as configuration entities. Going back to stock Alexa restores
whatever Android had before the first change.

| Setting | What it does | Default |
|---|---|---|
| **Android font size** | Android's text size across apps and WebView dashboards (`Small` 85 %, `Default` 100 %, `Large` 115 %, `Largest` 130 %) | Default |
| **Android color correction** | Screen-wide colour correction for colour blindness: `Off`, `Grayscale`, `Protanomaly (red-green)`, `Deuteranomaly (red-green)`, `Tritanomaly (blue-yellow)` | Off |
| **Android color inversion** | Inverts every colour on the screen (including images and dark themes) | off |
| **Android high contrast text** | Draws Android's text with a contrasting outline (web pages that render their own text keep theirs) | off |

## Words and timers

**Screen › Words and timers**, both off by default. They show over whatever the screen shows: the face, the music or
an app (Kiosk Satellite too). Not over the menu at the top, which hides them while it is out.

### Speech on screen

What you said and the assistant's reply, in large letters: your words smaller and grey above the reply in white
(beside a cyan bar), as large as they fit, over a darkened screen. A very long reply is cut off at the bottom of the
screen.

![Speech on screen: the question "What's the weather like tomorrow?" small and grey, the reply below it in large white letters.](img/screen/words.png)

- They come as speech-to-text and the reply do, stay while the Echo answers and for **Speech stays for** after it
  (8 seconds by default, up to 120; 0 keeps them until the next request or a ringing timer), then fade. The next
  request takes them away at once.
- With Wyoming only your words show: Wyoming does not pass on the reply's text.
- Off by default, so what people say shows only where someone wants it to.

### Timers on screen

The timers set on this Echo, each with its name (or its length) over its time left in large digits with its unit
("4:59 min", "1:02:05 h", "45 s"), and a bar of what is left. The one that ends first is on top; a paused one is grey.

![Timers on screen: three timers, Pizza at 4:59 min, a 2-hour one at 1:02:05 h, and a paused Kuchen at 20:00 min in grey, each with a bar.](img/screen/timers.png)

- A ringing timer shows in orange and pulses until it is stopped, with a **Stop** button.
- The screen stays on while timers show.
- Your words and the reply go before the timers while they show.

### Touching them

While words or timers show, they take the screen's touches, over the face, the music or an app alike:

- a tap on the words takes them away;
- a tap on the timers hides them until a timer starts, changes or ends;
- **Stop** stops a ringing timer.

Nothing under them reacts, and the app has its touches back once they are gone. The menu still pulls down from the
top.

## Music Assistant on the screen

Music Assistant plays on the Echo by itself, and the screen shows what plays. With a token from Music Assistant the
screen also has the queue, the library, search, the speakers and a party's QR code: all of it is on
[Music Assistant on the Echo Show](Echo-Show-music.md).

## When something goes wrong

### The screen is too dim

With **Adaptive brightness** on, Amazon's curve barely lights the screen under about 5 lux. Raise **Adaptive
brightness adjustment**, or switch adaptive off and set **Screen brightness** ([Brightness](#brightness)).

### The screen turns yellow at night (Echo Show 8 2nd gen)

That is **Adaptive colour**: switch it off ([Adaptive colour](#adaptive-colour)).

### The screen comes on when nobody is in the room

**Motion wakes the screen** uses Wi-Fi motion, which also sees someone between the Echo and the router in the next
room ([Motion and the screen](#motion-and-the-screen)).

### Pulling down the menu scrolls or refreshes the app

Start the pull on the thin black strip along the very top of the screen: the app never gets that touch
([The menu at the top](#the-menu-at-the-top)).

### An app's own voice assistant does not hear anything

Only one app can use the microphone, and the Echo's voice satellite has it. Run the app as a display only
([The screen and your apps](#the-screen-and-your-apps)).

### Kiosk Satellite

See [Kiosk Satellite](Kiosk-Satellite.md#when-something-goes-wrong).
