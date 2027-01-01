# Light ring designs

Draw your own animations for the light ring, pick which of the Echo's lights each one replaces, and keep and share
them as theme packs. All of it is on the settings page's **Lights** page. How the ring works otherwise, and Home
Assistant's light, is on [Light ring](Light-ring.md).

> [!TIP]
> **The short version.** On the **Light ring animations** card, click an animation (say, listening) and pick
> Amazon's or one of your designs. Nothing changes on the ring until you press **Apply**. "Recolour Amazon's…" is
> the quickest way to Amazon's own animation in other colours.

- [Which lights you can replace](#which-lights-you-can-replace)
- [Drawing a design](#drawing-a-design)
- [Putting designs on the ring](#putting-designs-on-the-ring)
- [Theme packs](#theme-packs)
- [On other Echos](#on-other-echos)
- [When something goes wrong](#when-something-goes-wrong)

## Which lights you can replace

The **Light ring animations** card has a tile for each of the Echo's own lights. For each you pick Amazon's or one of
your designs:

| Group | Lights |
|---|---|
| Voice | Listening (turned towards whoever speaks), Listening ends, Thinking, Speaking, Not understood |
| Timers | Timer ringing, Timer behind a reply (a short flash when a ringing timer goes behind a conversation) |
| Volume | Volume, Voice reply volume (the replies' own volume, with separate volumes on) |
| Status | Microphones off, Microphones on, Do not disturb, Identify, Bluetooth pairing, No Home Assistant |
| Drop In | Calling, Ringing, In a call, Call over |
| Setup | Not set up yet, Factory reset, Page login, Plugin install |

A design is drawn on its own, and can show for as many of them as you like: **Use for…** on the design.

## Drawing a design

A design is a series of frames of the 12 LEDs. Each frame shows for as long as you set. The whole design plays again
and again, once, or as an opening followed by a loop. Up to 100 designs.

Open **New design**, or a design's tile, on the **Designs** card. The designer:

- paints LEDs with a brush, or the whole ring;
- turns, mirrors and dims;
- makes spinning, fading and breathing frames for you;
- turns the hue of a whole design or one frame round the colour wheel (how light each colour looks stays the same);
- has undo, and can start from Amazon's animation if you like;
- plays a preview.

**Recolour Amazon's…** on an animation is the short way to Amazon's own animation in other colours.

**Listening and its end turn towards whoever speaks.** Draw them with the talker where the arrow is, and the Echo
makes the turned copies itself.

**Volume** takes the colours of the design's first frame through Amazon's volume steps.

**Ring / Band**: a switch on the designer's stage shows the design as an Echo Show's light band shows it (the LEDs
in a row, never turned), and you can paint there too. It opens on what this Echo has.

## Putting designs on the ring

Nothing changes on the ring until you press **Apply**. The Echo then writes the designs to its system partition and
restarts the ring (a second without light).

With [Light ring live](Light-ring.md#light-ring-live) on, **Show on the Echo** (beside each design, and in the
designer for what you are drawing, saved or not) shows a design on the ring at once, without Apply.

**On an Echo Show**, the light band draws designs itself: **Apply** shows them at once.

- Each design shows on the band as the ring's twelve LEDs in a row, blended smoothly into each other, with the side
  that faces the talker in the middle. It is never turned. The settings page draws and edits designs that way on the
  Shows.
- Every change on the band fades over a fraction of a second, a design's steps too: a design that blinks hard on a
  Dot blinks a little softer there.
- A design made on a Dot works on the band, and the other way round.
- The settings page shows Amazon's own band patterns as twelve LEDs all the same, since that is what a design of
  your own starts from.

## Theme packs

A theme pack is a folder of designs that belong together, and it says which of them each animation shows. Your packs
and your designs are on the **Designs** card: **New pack** makes an empty one, **Save as pack** on the **Light ring
animations** card makes one of what the ring shows now.

Open a pack to see:

- **its packshot**, a picture drawn from the pack itself, its light on an Echo Dot, in one of four styles:

  | Style | What it shows |
  |---|---|
  | Halo | its listening animation large, the next three small |
  | Line-up | up to eight of its animations on a row of Echos, each named |
  | Sequence | four of them as they run, left to right |
  | Trail | one as a long exposure, its frames rising off the Echo |

- **its animations**: the same tiles as the main card. Pick one of its designs, Amazon's, or "not in this pack". A
  design from elsewhere comes in as a copy. **Fill from the ring** takes every animation as the ring shows it now.
- **its designs**: open them in the designer from there, or make new ones.

A design is in one pack at most: **Move…** takes it to another pack or to the top level.

The pack's buttons:

| Button | What it does |
|---|---|
| **Use** | Puts its animations on the ring: only those it has, or all of them (the rest back to Amazon's). Then applies. |
| **Details** | Its name, author, a line about it, and the packshot's style. |
| **Export** | Saves it as a `.ringpack` file, its designs inside. |
| Bin | Deletes the pack. |

Up to 50 packs; their designs count towards the 100.

## On other Echos

- **A design:** **Download** in the designer, then **Import** on the other Echo's **Designs** card. Or **Copy
  models** on the settings page's Models page, which copies designs into the other Echo's designs only.
- **A pack:** **Export** it as a `.ringpack` file and **Import** it there, or **Copy models**. A pack always travels
  with its designs.
- **Which design each animation shows** is a setting like any other: **Compare & copy** copies it, takes the design
  along where the other Echo has not got it, and applies it there. See
  [Compare and copy](Settings-page.md#compare-and-copy).

## When something goes wrong

### The settings page says the ring's animations are not installed

Then your designs cannot show either. The log says why: look for `ring:` and `stock's animations only`
([Reading the log](Reading-the-log.md)).

### My design does not show

- On the Dots, press **Apply**: nothing changes on the ring before that.
- A design shows only for the lights you picked it for, on the **Light ring animations** card or with **Use for…**.

### A design or a pack cannot be added

Up to 100 designs and 50 packs; a pack's designs count towards the 100. Delete what you no longer use.
