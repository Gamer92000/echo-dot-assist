#!/bin/sh
set -eu
tmp=$(mktemp -d)
trap 'rm -f "$tmp/test" "$tmp/fake-eq" "$tmp/eq-test.json"; rmdir "$tmp"' EXIT
cc -O1 -g -Wall -Wextra -ffunction-sections -fdata-sections -Wl,--gc-sections \
   -Isrc/hassmic -Isrc/include -DMISTO_EQ_PATH='"eq-test.json"' -DMISTO_EQ_TOOL='"./fake-eq"' \
   tests/unit/misto_eq_test.c src/hassmic/audio_misto.c -lm -o "$tmp/test"
cat > "$tmp/fake-eq" <<'PY'
#!/usr/bin/env python3
import json, os, sys
assert sys.argv[1:] == ["com.doppler.audio.alexa", "alexaMessage"]
msg = sys.stdin.read()
assert 'namespace = "EqualizerController", type = "SetBands"' in msg
assert json.loads(msg.split("bodyHeader = ")[1].split(", body = ")[0]) == '{"value":{"contentType":"application/json"}}'
body = json.loads(msg.split(", body = ")[1].split(", attachment = ")[0])
assert [item["name"] for item in json.loads(body)["bands"]] == ["BASS", "MIDRANGE", "TREBLE"]
if "EQ_NO_REPLY" not in os.environ:
    with open("eq-test.json", "w") as f:
        f.write(body)
PY
chmod +x "$tmp/fake-eq"
(cd "$tmp" && ./test)
