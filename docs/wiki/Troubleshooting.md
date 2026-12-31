# Troubleshooting

Find what you see, follow the link. Every topic page also ends with its own **When something goes wrong** section.
Almost every answer starts with the log: [Reading the log](Reading-the-log.md).

## Installing

| What you see | Where it is answered |
|---|---|
| The unlock gets stuck, the Echo stays in the boot loader | [Install and setup](Install-and-setup.md#the-unlock-gets-stuck) |
| The unlock went through, but the setup does not see the Echo | [Install and setup](Install-and-setup.md#the-unlock-went-through-and-the-setup-does-not-see-it) |
| A step of the setup failed | [Install and setup](Install-and-setup.md#a-step-failed) |
| The setup stopped, or you closed the window | [Install and setup](Install-and-setup.md#the-setup-stopped-or-you-closed-the-window) |
| Setting up from Windows went wrong | [Install and setup](Install-and-setup.md#setting-up-from-windows-went-wrong) |
| The setup waits for the firmware file | [Install and setup](Install-and-setup.md#the-setup-waits-for-the-firmware-file) |
| A model's own problems: the Echo Show 5 lands in fastboot, the Echo Dot 5's layer is refused | [Install and setup](Install-and-setup.md#what-each-models-page-covers) |

## Home Assistant

| What you see | Where it is answered |
|---|---|
| Home Assistant does not find the Echo | [Home Assistant connection](Home-Assistant-connection.md#home-assistant-does-not-find-the-echo) |
| The wake word and the button do nothing | [Home Assistant connection](Home-Assistant-connection.md#the-wake-word-and-the-button-do-nothing) |
| "Invalid encryption key" | [Home Assistant connection](Home-Assistant-connection.md#invalid-encryption-key) |
| "Home Assistant could not give this Echo its encryption key" | [Home Assistant connection](Home-Assistant-connection.md#home-assistant-could-not-give-this-echo-its-encryption-key) |
| The log counts `boot+` seconds; updates or Download from Amazon fail with "not yet valid" | [Home Assistant connection](Home-Assistant-connection.md#the-clock-is-wrong-certificates-are-not-yet-valid) |
| Unavailable after the router gave the Echo a new address | [Home Assistant connection](Home-Assistant-connection.md#unavailable-after-a-new-address) |
| Unavailable after a restart, the host in Home Assistant is an IPv6 address | [Home Assistant connection](Home-Assistant-connection.md#unavailable-after-a-restart-with-an-ipv6-address-as-host) |
| The orange spinner does not stop | [Home Assistant connection](Home-Assistant-connection.md#the-orange-spinner-does-not-stop) |
| "Allow the device to perform Home Assistant actions" | [Home Assistant connection](Home-Assistant-connection.md#allow-the-device-to-perform-home-assistant-actions) |
| A feature's entities are missing | [In Home Assistant](In-Home-Assistant.md#a-features-entities-are-missing) |
| A sensor's switch or entity is missing | [Sensors](Sensors.md#a-sensors-switch-or-entity-is-missing) |
| There is no "Light ring" in Home Assistant | [Light ring](Light-ring.md#there-is-no-light-ring-in-home-assistant) |

## Talking to the Echo

| What you see | Where it is answered |
|---|---|
| The wake word often needs saying twice | [Wake words](Wake-words.md#the-wake-word-is-not-heard) |
| The Echo wakes by itself | [Wake words](Wake-words.md#the-echo-wakes-by-itself) |
| "Ja", "xa" or another piece of the wake word in the transcript; your first word cut | [The start of a request after the wake word](Wake-word-end.md) |
| With "Wake word in the request", a pause after the wake word ends the request: only "Alexa" reaches speech-to-text | update the Echo and set **Wake sound** to Automatic or Off: the Echo shortens such a pause, but not one the tone of On plays in ([why](Wake-word-end.md#wake-word-in-the-request)) |
| `stt-no-text-recognized`, "nothing said", short commands lost | [Talking to your Echo](Talking-to-your-Echo.md#nothing-understood-or-short-commands-lost) |
| Speech-to-text understands less than it should | [Talking to your Echo](Talking-to-your-Echo.md#speech-to-text-understands-less-than-it-should) |
| The request does not end while others talk | [Talking to your Echo](Talking-to-your-Echo.md#the-request-does-not-end) |
| "Alexa, stop" does not stop | [Talking to your Echo](Talking-to-your-Echo.md#alexa-stop-does-not-stop) |
| Music pauses on a command without "stop" | [Talking to your Echo](Talking-to-your-Echo.md#music-pauses-on-a-command-without-stop) |
| The wake sound cuts into short commands | [Sounds](Sounds.md#the-wake-sound-cuts-into-short-commands) |
| "Alexa, stop the timer" does not stop the ring | [Timers](Timers.md#alexa-stop-the-timer-does-not-stop-the-ring) |
| A timer never rang | [Timers](Timers.md#a-timer-never-rang) |

## Several Echos

| What you see | Where it is answered |
|---|---|
| Two Echos answer, or "Duplicate wake-up detected" | [Several Echos](Several-Echos.md#two-echos-answer-or-duplicate-wake-up-detected) |
| The wrong Echo answers | [Several Echos](Several-Echos.md#the-wrong-echo-answers) |
| The Echos do not find each other | [Several Echos](Several-Echos.md#the-echos-do-not-find-each-other) |
| A Kiosk Satellite tablet and an Echo both answer | [Several Echos](Several-Echos.md#a-kiosk-satellite-tablet-and-an-echo-both-answer) |
| Another Echo took the "stop" for a ringing timer | [Timers](Timers.md#another-echo-took-the-stop) |
| A Drop In call is refused | [Drop In](Drop-In.md#a-call-is-refused) |
| Drop In: "The call to … did not go through" | [Drop In](Drop-In.md#the-reply-is-the-call-to-kitchen-did-not-go-through-after-up-to-4-seconds) |

## Sound and music

| What you see | Where it is answered |
|---|---|
| No sound from replies, announcements or media | [Music and volume](Music-and-volume.md#no-sound-from-replies-announcements-or-media) |
| Replies stay silent with Home Assistant on HTTPS | [Music and volume](Music-and-volume.md#replies-stay-silent-with-home-assistant-on-https) |
| A reply plays twice, or starts over | [Music and volume](Music-and-volume.md#a-reply-plays-twice-or-starts-over) |
| Music Assistant does not find the Echo, or cannot play on it | [Music and volume](Music-and-volume.md#music-assistant-does-not-find-the-echo-or-cannot-play-on-it) |
| Music hangs at 0:00 after the Echo sat idle, until Music Assistant is restarted | [Music and volume](Music-and-volume.md#music-assistant-does-not-find-the-echo-or-cannot-play-on-it) |
| Commands over loud music are not understood | [Music and volume](Music-and-volume.md#commands-over-loud-music-are-not-understood) |
| The Echo is too quiet at full volume | [Music and volume](Music-and-volume.md#the-echo-is-too-quiet-at-full-volume) |
| Low volumes are too loud, or the volume jumps | [Music and volume](Music-and-volume.md#low-volumes-are-too-loud-or-the-volume-jumps) |
| A phone does not pair | [Music from a phone over Bluetooth](Music-from-a-phone.md#a-phone-does-not-pair) |
| A Bluetooth speaker cuts off the first word of every reply | [Playing on a Bluetooth speaker](Bluetooth-speaker.md#the-first-word-of-every-reply-is-cut-off) |
| Phone calls do not ring on the Echo | [Phone calls over Bluetooth](Phone-calls.md#calls-do-not-ring-on-the-echo) |

## Network

| What you see | Where it is answered |
|---|---|
| The Echo does not join your Wi-Fi: which networks it can join | [Network and Wi-Fi](Network-and-Wi-Fi.md#what-the-echo-can-join) |
| The Echo does not join the new network | [Network and Wi-Fi](Network-and-Wi-Fi.md#the-echo-does-not-join-the-new-network) |
| The address changed and the settings page is gone | [Network and Wi-Fi](Network-and-Wi-Fi.md#the-address-changed-and-the-page-is-gone) |
| The fixed address was not kept | [Network and Wi-Fi](Network-and-Wi-Fi.md#the-fixed-address-was-not-kept) |
| The Echo stays on a weak access point | [Network and Wi-Fi](Network-and-Wi-Fi.md#the-echo-stays-on-a-weak-access-point) |
| Unavailable for hours, no answer to ping, though the router lists the Echo as connected | [Network and Wi-Fi](Network-and-Wi-Fi.md#unreachable-for-hours-though-the-router-lists-it-as-connected) |
| adb over Wi-Fi does not connect | [Advanced](Advanced.md#adb-connect-is-refused) |
| Setting up from a phone: the app does not find the Echo | [Setting up from a phone](Setting-up-from-a-phone.md#the-app-does-not-find-the-echo) |

## The settings page, updates, plugins

| What you see | Where it is answered |
|---|---|
| The settings page does not load | [Settings page](Settings-page.md#the-page-does-not-load) |
| The settings page does not let you in, or says something else waits for the button | [Settings page](Settings-page.md#when-something-goes-wrong) |
| No update shows in Home Assistant | [Updates](Updates.md#no-update-shows-in-home-assistant) |
| An update installs, but the old version comes back | [Updates](Updates.md#the-update-installs-but-the-old-version-comes-back) |
| An update fails its self test | [Updates](Updates.md#an-update-fails-its-self-test) |
| A plugin is stopped, or refused | [Plugins](Plugins.md#when-something-goes-wrong) |
| Browse plugins shows nothing, or an error | [The plugin index, updates and withdrawals](Plugin-index.md#browse-plugins-shows-nothing-or-an-error) |

## Other parts

| What you see | Where it is answered |
|---|---|
| The light ring: your colour does not show, or goes away | [Light ring](Light-ring.md#my-colour-does-not-show-or-goes-away) |
| Echo Dot 5: the light ring stays dark | [Light ring](Light-ring.md#echo-dot-5-the-ring-stays-dark-for-the-echos-own-lights-too) |
| Echo Dot with clock: the clock is dark, or shows Amazon's clock | [Light ring](Light-ring.md#echo-dot-with-clock-the-clock-stays-dark-or-shows-amazons-clock) |
| Echo Dot with clock: dashes in place of the time, or a wrong time | [Light ring](Light-ring.md#echo-dot-with-clock-dashes-in-place-of-the-time-or-a-wrong-time) |
| The settings page says the ring's animations are not installed | [Light ring](Light-ring.md#the-settings-page-says-the-rings-animations-are-not-installed) |
| Echo Show: the screen | [Echo Show](Echo-Show.md#when-something-goes-wrong) |
| Echo Show: the music tabs | [Music Assistant on the Echo Show](Echo-Show-music.md#when-something-goes-wrong) |
| Kiosk Satellite | [Kiosk Satellite](Kiosk-Satellite.md#when-something-goes-wrong) |
| Sensors: false alarms, unknown values | [Sensors](Sensors.md#when-something-goes-wrong) |
| Thread and Zigbee | [Thread and Zigbee](Thread-and-Zigbee.md#when-something-goes-wrong) |
| Start over, uninstall, back to Alexa | [Reset and undo](Reset-and-undo.md) |

Not listed? [Getting help](Getting-help.md).
