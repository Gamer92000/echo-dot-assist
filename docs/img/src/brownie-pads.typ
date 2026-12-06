// The Echo Dot 4's USB test pads (devices/brownie/README.md "Wiring"), traced from a photo of the board with the base
// off, as printed (its text reads upright): the strip between the two screws, the amplifier below the pads.
// Coordinates are the photo's pixels (x 180..1230, y 470..940 of it).
#import "theme.typ": *
#show: fig

// The board's own colours, the same in both themes (as cannoli-pads.typ's).
#let pcb = rgb("#2c4a35")
#let silk = rgb("#eef0e6")
#let gold = rgb("#dfa847")
#let gold-edge = rgb("#94701f")
#let hole = rgb("#141b12")
#let steel = rgb("#b9bcb4")
#let chip = rgb("#262a2e")
#let wire = (
  gnd: (rgb("#1b1f24"), rgb("#ffffff")),
  dm: (rgb("#ffffff"), rgb("#1b1f24")),
  dp: (rgb("#2da44e"), rgb("#ffffff")),
  vcc: (rgb("#d1242f"), rgb("#ffffff")),
)

#canvas(length: px, {
  import draw: *
  let S = 0.52
  let (X0, Y0, W, H) = (180, 470, 1050, 470)
  let (ox, oy) = (0, 64)
  let Q(x, y) = P(ox + (x - X0) * S, oy + (y - Y0) * S)
  let r(v) = v * S
  let silktext(x, y, body, size: 7.5pt) = content(Q(x, y), text(size: size, weight: 700, fill: silk, body))
  let square(x, y, h: 11) = rect(Q(x - h, y - h), Q(x + h, y + h), fill: gold, stroke: 0.8pt + gold-edge)
  let slot(x, y, w, h) = rect(Q(x - w / 2, y - h / 2), Q(x + w / 2, y + h / 2), radius: r(calc.min(w, h) / 2),
    fill: steel, stroke: 1.5pt + rgb("#5d6058"))

  content(P(W * S / 2, 14), text(size: 12pt, weight: 700)[Echo Dot 4 (brownie): USB test pads])
  content(P(W * S / 2, 38), text(size: 9pt, fill: col.muted)[six round pads between the two screws, the amplifier
    (AR1) below them; the board as printed])

  rect(Q(X0, Y0), Q(X0 + W, Y0 + H), radius: 16, fill: pcb, stroke: 1pt + col.stock-edge)

  // the two screws either side
  for (x, y) in ((260, 740), (1145, 755)) {
    circle(Q(x, y), radius: r(72), fill: rgb("#c98a3a"), stroke: 1pt + gold-edge)
    circle(Q(x, y), radius: r(60), fill: hole, stroke: 1pt + rgb("#3d444d"))
  }

  // landmarks above the pads: TM8 and TM33, the plated ring TM15, the slots, the hole
  circle(Q(363, 643), radius: r(32), fill: gold, stroke: 1pt + gold-edge)
  silktext(297, 600, [TM8])
  circle(Q(430, 616), radius: r(22), fill: steel, stroke: 2pt + rgb("#5d6058"))
  silktext(520, 620, [TM15])
  slot(548, 582, 90, 34)
  square(528, 657, h: 12)
  circle(Q(646, 570), radius: r(30), fill: gold, stroke: 1pt + gold-edge)
  silktext(633, 512, [TM33])
  slot(706, 505, 30, 70)
  square(767, 532)
  square(828, 532)
  silktext(762, 563, [TM11])
  silktext(858, 563, [TM6])
  circle(Q(952, 572), radius: r(18), fill: hole, stroke: 3pt + rgb("#1f3326"))
  slot(885, 633, 30, 50)
  slot(1030, 633, 30, 50)
  square(965, 661, h: 12)
  silktext(1040, 678, [TM89])

  // the amplifier below the pads: TI's TAS5805M on this board, a MAX98396 on others
  for i in range(14) {
    let x = 400 + i * 21.5
    rect(Q(x - 4, 745), Q(x + 4, 765), fill: steel, stroke: none)
    rect(Q(x - 4, 915), Q(x + 4, 935), fill: steel, stroke: none)
  }
  rect(Q(380, 765), Q(695, 915), radius: 4, fill: chip, stroke: 1pt + rgb("#4a5058"))
  content(Q(537, 840), text(size: 8pt, weight: 600, fill: rgb("#8c959f"))[TAS5805M])
  silktext(340, 880, [AR1])
  rect(Q(963, 820), Q(1033, 900), radius: 3, fill: rgb("#6e7068"), stroke: 1pt + rgb("#3d444d"))
  silktext(1062, 830, [L5])

  // the six round pads, two columns of three; four sit in a ring cleared of the copper pour
  let pads = ((757, 665, true), (820, 663, false), (759, 726, false), (822, 725, true), (760, 788, true),
    (823, 788, true))
  for (x, y, ring) in pads {
    if ring { circle(Q(x, y), radius: r(25), fill: rgb("#1f3326"), stroke: none) }
    circle(Q(x, y), radius: r(17), fill: gold, stroke: 1pt + gold-edge)
  }
  // their names, printed beside them as on the board
  silktext(728, 595, [TM91])
  silktext(728, 626, [TM80])
  silktext(905, 685, [TM92])
  silktext(905, 715, [TM49])
  silktext(905, 746, [TM48])
  silktext(762, 828, [TM13])

  // the three used, coloured as the USB wires they take
  let used(x, y, (fill, ink), name) = {
    circle(Q(x, y), radius: r(26), fill: fill, stroke: 1.5pt + rgb("#8c959f"))
    content(Q(x, y), text(size: 7pt, weight: 800, fill: ink, name))
  }
  used(820, 663, wire.gnd, [GND])
  used(822, 725, wire.dm, [D−])
  used(823, 788, wire.dp, [D+])

  // the cable's wires, what each one goes to
  let ly = oy + H * S + 28
  let rows = (
    (wire.gnd, [GND], [TM92, the top pad of the right column, without a dark ring]),
    (wire.dm, [D−], [TM49, the middle pad of the right column]),
    (wire.dp, [D+], [TM48, the bottom pad of the right column]),
    (wire.vcc, [+5 V], [not connected: insulate it. The Dot runs on its own adapter]),
  )
  for (i, ((fill, _), name, what)) in rows.enumerate() {
    let y = ly + i * 26
    rect(P(16, y - 5), P(64, y + 5), radius: 5, fill: fill, stroke: 1pt + col.line)
    if name == [+5 V] {
      line(P(70, y - 6), P(82, y + 6), stroke: 2pt + col.red)
      line(P(70, y + 6), P(82, y - 6), stroke: 2pt + col.red)
    }
    content(P(92, y), anchor: "west", text(size: 9.5pt)[#text(weight: 700, name) #h(4pt) #what])
  }
})
