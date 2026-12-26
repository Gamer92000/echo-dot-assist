# Getting help

Where to ask what, and what a bug report needs so that it can be acted on. First look through
[Troubleshooting](Troubleshooting.md): what you see may be answered there.

## Where to ask what

| What | Where |
|---|---|
| How to do something, whether something is possible, what a setting does | [Discussions › Q&A](https://github.com/Gamer92000/echo-dot-assist/discussions/categories/q-a) |
| The unlock itself (the exploit, the boot loader, TWRP) | the model's XDA thread, linked from its page: R0rt1z2's tools, not this project's. Echo Dot 5 (with or without clock), Dot 4, Echo 4: [gamer-firebreak](https://github.com/Gamer92000/gamer-firebreak) |
| The guided setup or the install after the unlock | an issue with the [install form](https://github.com/Gamer92000/echo-dot-assist/issues/new?template=install.yml) |
| Something on a running Echo does not work as it should | an issue with the [bug form](https://github.com/Gamer92000/echo-dot-assist/issues/new?template=bug.yml) |
| An idea for something new | an issue with the [feature form](https://github.com/Gamer92000/echo-dot-assist/issues/new?template=feature.yml) |
| Another Echo model | an issue with the [model form](https://github.com/Gamer92000/echo-dot-assist/issues/new?template=model.yml) |
| A security problem | [privately](https://github.com/Gamer92000/echo-dot-assist/security/advisories/new), never in a public issue |

Look through this wiki and the [open issues](https://github.com/Gamer92000/echo-dot-assist/issues) first: what you see
may be known, with a way around it.

## A bug report that can be acted on

- **The exact version**: the "Firmware" tile on the settings page's Overview, or the Echo's device page in Home
  Assistant. Not "latest".
- **The model**, how many Echos run hassmic, whether it talks to Home Assistant over ESPHome (the default) or
  Wyoming, and Home Assistant's version.
- **What you did, what the Echo did, and when** (your local time): the time finds the place in the log.
- **The log** around that time ([Reading the log](Reading-the-log.md)). Look it over before you paste it: it names
  your Echos and addresses.
- **How to make it happen**, as exactly as you can, and how often it does.
- **What changed lately**: an update, Home Assistant, the network, a setting.
- **One problem per report**, and check that it still happens on the newest release or beta.

## Known limits

Some things cannot be fixed, only worked around, and their pages say why. An issue that reports only such a limit is
closed with a link to its page; one that brings a new idea or new measurements stays open.

- A piece of the wake word reaches speech-to-text, or the first word is cut:
  [The start of a request after the wake word](Wake-word-end.md).
