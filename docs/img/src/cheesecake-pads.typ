// The USB test pads of the Echo Dot 5 with clock (devices/cheesecake/README.md step 1), traced from Trevor159's photo of
// the board behind the base's rubber foot (pull request 322), as printed: "FLEX SIDE" at the top.  As
// cannoli-pads.typ, whose board has the same pads; this one marks the pad that carries 12 V too.
#import "theme.typ": *
#show: fig

// The board's own colours, the same in both themes (as the ring's).
#let pcb = rgb("#1f6b4c")
#let silk = rgb("#eef0e6")
#let gold = rgb("#dfa847")
#let gold-edge = rgb("#94701f")
#let hole = rgb("#141b12")
#let tape = rgb("#d1242f")
#let wire = (
  gnd: (rgb("#1b1f24"), rgb("#ffffff")),
  dm: (rgb("#ffffff"), rgb("#1b1f24")),
  dp: (rgb("#2da44e"), rgb("#ffffff")),
  vcc: (rgb("#d1242f"), rgb("#ffffff")),
)

#canvas(length: px, {
  import draw: *
  let S = 1.4
  let (W, H) = (460, 304)
  let (ox, oy) = (0, 64)
  let Q(x, y) = P(ox + x * S, oy + y * S)
  let r(v) = v * S
  let silkline(..pts) = line(..pts.pos().map(p => Q(..p)), stroke: (paint: silk, thickness: 1.8pt, join: "miter"))
  let silktext(x, y, body, size: 8pt) = content(Q(x, y), text(size: size, weight: 700, fill: silk, body))

  content(P(W * S / 2, 14), text(size: 12pt, weight: 700)[Echo Dot 5 with clock (cheesecake): USB test pads])
  content(P(W * S / 2, 38), text(size: 9pt, fill: col.muted)[in the recess behind the base's rubber foot; the board
    as printed, #text(weight: 600)[FLEX SIDE] at the top])

  rect(Q(0, 0), Q(W, H), radius: 16, fill: pcb, stroke: 1pt + col.stock-edge)

  // landmarks above the matrix
  for x in (101, 400) { rect(Q(x - 13, 11), Q(x + 13, 61), radius: r(13), fill: gold, stroke: 1.5pt + gold-edge) }
  circle(Q(229, 40), radius: r(14), fill: hole, stroke: 2.5pt + gold)
  for (x, y) in ((135, 55), (172, 48), (203, 71), (256, 75), (352, 104), (427, 80), (62, 139), (33, 162), (59, 189)) {
    rect(Q(x - 7, y - 7), Q(x + 7, y + 7), fill: gold, stroke: 1pt + gold-edge)
  }
  silktext(25, 100, [TM8])
  for (x, y) in ((74, 100), (161, 88)) { circle(Q(x, y), radius: r(19), fill: gold, stroke: 1pt + gold-edge) }
  silktext(299, 56, [FLEX SIDE], size: 10pt)
  rect(Q(276, 75), Q(328, 98), radius: r(11), fill: gold, stroke: 1.5pt + silk)
  circle(Q(229, 108), radius: r(18), fill: gold, stroke: 1.5pt + gold-edge)
  silktext(117, 106, [FL2])
  silktext(336, 126, [J9])
  silktext(427, 197, [L5])
  silktext(133, 293, [AR1])

  // the two large plated screw holes either side
  for x in (118, 342) { circle(Q(x, 190), radius: r(34), fill: hole, stroke: 8pt + gold) }

  // silkscreen outline: open corners at the top (the round pad between them), a tab at the bottom
  silkline((157, 146), (157, 114), (208, 114))
  silkline((250, 114), (301, 114), (301, 146))
  silkline((157, 236), (157, 266), (216, 266), (216, 286), (244, 286), (244, 266), (301, 266), (301, 236))

  // the nine pads
  for y in (151, 190, 229) {
    for x in (191, 229, 268) { circle(Q(x, y), radius: r(12.5), fill: gold, stroke: 1pt + gold-edge) }
  }
  // the three used, coloured as the USB wires they take
  let used(x, y, (fill, ink), name) = {
    circle(Q(x, y), radius: r(13), fill: fill, stroke: 1.5pt + rgb("#8c959f"))
    content(Q(x, y), text(size: 8pt, weight: 800, fill: ink, name))
  }
  used(229, 190, wire.gnd, [GND])
  used(229, 229, wire.dm, [D−])
  used(191, 229, wire.dp, [D+])
  // the one to keep away from: gold, in a red ring and struck through, unlike a wire's
  let danger(at, radius) = {
    circle(at, radius: radius, fill: gold, stroke: 3pt + tape)
    content(at, text(size: 7.5pt, weight: 800, fill: rgb("#1b1f24"))[12 V])
  }
  danger(Q(268, 190), r(13))

  // the cable's wires, what each one goes to
  let ly = oy + H * S + 28
  let rows = (
    (wire.gnd, [GND], [the centre pad of the nine (5)]),
    (wire.dm, [D−], [the pad straight below GND (8)]),
    (wire.dp, [D+], [the corner pad left of D− (7)]),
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
  let y = ly + rows.len() * 26 + 6
  danger(P(40, y), 15)
  content(P(92, y), anchor: "west", text(size: 9.5pt)[#text(weight: 700)[12 V] #h(4pt) the pad right of GND (6):
    #text(weight: 700)[no wire here.] Tape over it before you solder])
})
