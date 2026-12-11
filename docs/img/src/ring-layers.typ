#import "theme.typ": *
#show: fig

// Light ring live (ringlive.c): what shows on the ring, in layers. The Echo's own patterns always first, then an
// animation, then the twelve LED lights, then "Light ring"; an LED light that is off lets the layer under it through.

// A ring of 12 LEDs, each a colour (none = off)
#let leds(c, cols, r: 26, w: 7pt) = for i in range(12) {
  let a = 90 - i * 30
  let paint = cols.at(i)
  draw.arc(c, start: (a - 13) * 1deg, stop: (a + 13) * 1deg, radius: r, anchor: "origin",
    stroke: (paint: if paint == none { ring.off } else { paint }, thickness: w, cap: "butt"))
}

#let green = rgb("#2ecc71")
#let amber = rgb("#ffb000")
#let pink = rgb("#ff3d9a")

#let layers = (
  ([The Echo's own lights], [listening, thinking, replies, timers, volume, Drop In, muted: always first; yours come back after them],
    range(12).map(i => if i < 2 { ring.cyan } else { ring.blue }), "new"),
  ([An animation], [your frames from an action, or one of your designs ("Light ring design", "Show on the Echo")],
    range(12).map(i => if calc.rem(i, 3) == 0 { pink } else { none }), "card"),
  ([Light ring LED 1 to 12], [twelve lights, one per LED; an LED that is off lets the layer below through],
    range(12).map(i => if i < 4 { green } else { none }), "card"),
  ([Light ring], [the whole ring in one colour or an effect (Fire, Music beat, …), fill and LED by LED],
    range(12).map(i => amber), "card"),
)

#canvas(length: px, {
  import draw: *
  let (w, h, gap) = (620, 74, 14)
  for (i, (name, sub, cols, kind)) in layers.enumerate() {
    let y = i * (h + gap)
    node(90, y, w, h, name, sub: sub, kind: kind)
    leds(P(40, y + h / 2), cols)
  }
  // "over" arrow along the right
  let x = 90 + w + 22
  arrow((x, 4 * (h + gap) - gap - 6), (x, 6))
  label(x + 10, 2 * (h + gap) - gap / 2, [shows over], anchor: "west")
  label(x + 10, 2 * (h + gap) - gap / 2 + 16, [what is below], anchor: "west")
})
