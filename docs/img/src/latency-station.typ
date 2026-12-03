#import "theme.typ": *
#show: fig

// The latency station of docs/sendspin-latency.md: the Pi schedules the chirp and clocks the microphone, so the
// samples are on the server's clock without a marker.
#canvas(length: px, {
  import draw: *

  node(0, 0, 340, 84, [Raspberry Pi: Sendspin server], sub: [one clock: schedules the chirp, drives the microphone's I2S clock, timestamps its samples], kind: "new", size: 10.5pt)
  node(470, 0, 280, 84, [Echo under test], sub: [a Sendspin client on Wi-Fi; plays the chirp due at $T_0$], kind: "card", size: 10.5pt)
  node(470, 170, 280, 76, [I2S MEMS microphone], sub: [at distance $d$; its filter's delay $tau$ is fixed], kind: "new", size: 10.5pt)

  arrow((342, 42), (468, 42))
  label(405, 30, [audio for $T_0$], size: 8.5pt)
  arrow((610, 86), (610, 168))
  label(620, 127, [sound, $d slash c$], anchor: "west", size: 8.5pt)

  line(P(468, 208), P(170, 208), P(170, 88), stroke: (paint: col.line, thickness: 1.3pt),
    mark: (end: "stealth", fill: col.line, scale: 0.9))
  label(320, 196, [samples, on the Pi's own bit clock], size: 8.5pt)
  label(320, 222, [five jumper wires on the header], size: 8.5pt)
})
