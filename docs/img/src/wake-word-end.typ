#import "theme.typ": *
#show: fig

// Where a request starts after the wake word (docs/wiki/Wake-word-end.md): what you said, where Amazon's engine
// says "heard" (for the German "Alexa" a tenth of a second before the word's end), where the Echo finds the end,
// and what Home Assistant gets: from that end, a guess too late or too early, or with "Wake word in the request"
// the whole sentence.  Every request opens with 0.8 s of silence (drawn short: not to scale).
#let X(ms) = 340 + ms * 0.36
#let rowlabel(y, title, sub) = draw.content(P(0, y), anchor: "west", block(width: 225 * px, {
  text(weight: 600, size: 10pt, title); linebreak(); text(size: 8.5pt, fill: col.muted, sub)
}))
// a piece of speech: a rounded box with its words
#let speech(a, b, y, body, kind: "stock", h: 26) = {
  let (fill, edge, tcol) = kinds.at(kind)
  draw.rect(P(X(a), y - h / 2), P(X(b), y + h / 2), radius: 6, fill: fill, stroke: 1.2pt + edge)
  draw.content(P((X(a) + X(b)) / 2, y), anchor: "center", text(size: 9.5pt, weight: 600, fill: tcol, body))
}
// the silence every request opens with, ending where the audio starts
#let quiet(at, y, h: 26) = {
  draw.rect(P(X(at) - 62, y - h / 2), P(X(at) - 4, y + h / 2), radius: 6, fill: col.card,
    stroke: (paint: col.line, thickness: 1pt, dash: "dashed"))
  draw.content(P(X(at) - 33, y), anchor: "center", text(size: 8pt, fill: col.muted, [0.8 s quiet]))
}

#canvas(length: px, {
  import draw: *
  let (word, cmd) = (600, 700)          // ms: the word's end, the command's start

  // 1: what you said
  let y1 = 40
  rowlabel(y1, [You say], [the wake word, a short breath, the command])
  speech(0, word, y1, [A - le - xa])
  speech(cmd, 1650, y1, [turn on the light])

  // the two moments that matter, carried down through the rows
  let (heard, top, bottom) = (500, 12, 285)
  line(P(X(heard), top), P(X(heard), bottom), stroke: (paint: col.amber, thickness: 1.2pt, dash: "dashed"))
  line(P(X(word), top), P(X(word), bottom), stroke: (paint: col.green, thickness: 1.6pt))
  label(X(heard) - 6, 84, [Amazon's engine: "heard"], anchor: "east", c: col.amber)
  label(X(heard) - 6, 98, [near the end, not at it], anchor: "east", size: 8pt)
  label(X(word) + 6, 84, [the real end, found by the Echo], anchor: "west", c: col.green)
  label(X(word) + 6, 98, [it lines up the sounds a-l-e-k-s-a], anchor: "west", size: 8pt)

  // 2: the right guess (about three times in four)
  let y2 = 140
  rowlabel(y2, [Home Assistant gets], [the Echo's guess was right: about 3 in 4])
  quiet(word, y2)
  speech(word, 1650, y2, [turn on the light], kind: "good")

  // 3, 4: a guess too late (into the command) or too early (into the word)
  let y3 = 196
  rowlabel(y3, [... or, guessed too late], [the command's first sound is cut])
  quiet(760, y3)
  speech(760, 1650, y3, ["urn on the light"], kind: "bad")
  let y4 = 252
  rowlabel(y4, [... or, guessed too early], [a piece of the wake word is left])
  quiet(440, y4)
  speech(440, word, y4, ["xa"], kind: "warn")
  speech(cmd, 1650, y4, [turn on the light], kind: "warn")

  // 5: wake word in the request: the whole sentence, nothing to guess
  let y5 = 330
  rowlabel(y5, [With "Wake word in the request"], [the whole sentence: nothing to guess])
  quiet(-100, y5)
  speech(-100, word, y5, [Alexa,], kind: "new")
  speech(cmd, 1650, y5, [turn on the light], kind: "new")
})
