#import "theme.typ": *
#show: fig

// Installing a plugin (web.c's install slot, plugin_store.c ps_stage_check/ps_stage_install, docs/plugins.md 5.4):
// the Echo checks the package, the page lists what it may do, the action button accepts that list.
#canvas(length: px, {
  import draw: *

  node(0, 0, 210, 64, [Browse plugins], sub: [“Install” on a row: the Echo downloads it], kind: "card", size: 10.5pt)
  node(0, 96, 210, 64, [Install from file…], sub: [a `.hmp` package from your computer], kind: "card", size: 10.5pt)

  node(260, 34, 190, 92, [The Echo checks it], sub: [who signed it, that the program is the one named, that the sandbox can hold it], kind: "new", size: 10.5pt)
  node(500, 34, 190, 92, [The page lists what it may do], sub: [one line for each thing, in plain words], kind: "new", size: 10.5pt)
  node(740, 34, 210, 92, [You press the action button], sub: [on the Echo, within a minute; three light-blue LEDs go round meanwhile], kind: "new", size: 10.5pt)

  node(1040, 0, 200, 64, [Installed], sub: [it gets only what was listed], kind: "good", size: 10.5pt)
  node(1040, 96, 200, 64, [Nothing installed], sub: [no press, or “Cancel”], kind: "bad", size: 10.5pt)
  node(260, 172, 190, 50, [Refused], sub: [the page says why], kind: "bad", size: 10.5pt)

  arrow((212, 32), (258, 66))
  arrow((212, 128), (258, 94))
  arrow((452, 80), (498, 80))
  arrow((692, 80), (738, 80))
  arrow((952, 66), (1038, 32), c: col.green)
  arrow((952, 94), (1038, 128), c: col.red)
  arrow((355, 128), (355, 170), c: col.red)
  label(990, 34, [pressed], c: col.green, size: 8.5pt)
  label(975, 142, [not pressed], c: col.red, size: 8.5pt)
  label(362, 149, [a check fails], c: col.red, size: 8.5pt, anchor: "west")

  label(500, 190, [An update that asks for no more than you accepted installs without a press.], size: 9pt, anchor: "west")
})
