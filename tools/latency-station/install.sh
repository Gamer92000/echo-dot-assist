#!/bin/sh
# The latency station onto its Pi (docs/sendspin-latency.md): the files into ~/station, capstamp built there, the
# Python packages in ~/venv (aiosendspin as tests/ use it), and the page as a service on port 8080.
#   tools/latency-station/install.sh <user@pi> [ssh options...]
set -e
[ -n "$1" ] || { echo "usage: $0 <user@pi> [ssh options]"; exit 1; }
HOST=$1; shift
cd "$(dirname "$0")"
ssh "$@" "$HOST" 'mkdir -p ~/station/web'
# what each model's hassmic counts as its music latency (board.h music_latency_ms; 70 where not measured), by the name
# it announces ("Echo Dot 5" + its MAC's last bytes): the page fills "The Echo counts now" from it
mkdir -p ../../build
python3 models.py ../../devices > ../../build/latency-station-models.json
scp -q "$@" capstamp.c fit.py station.py webapp.py "$HOST":station/
scp -q "$@" ../../build/latency-station-models.json "$HOST":station/models.json
scp -q "$@" web/index.html web/eagle.js web/scream.mp3 web/scream.mp3.txt "$HOST":station/web/
ssh "$@" "$HOST" 'set -e
  command -v gcc >/dev/null && [ -f /usr/include/alsa/asoundlib.h ] && command -v avahi-browse >/dev/null ||
    sudo DEBIAN_FRONTEND=noninteractive apt-get install -y -qq build-essential libasound2-dev avahi-utils python3-venv >/dev/null
  gcc -O2 -Wall -Wextra -o ~/station/capstamp ~/station/capstamp.c -lasound
  [ -x ~/venv/bin/python ] || python3 -m venv ~/venv
  ~/venv/bin/pip install -q "aiosendspin[server]==10.2.1" numpy aiohttp
  sudo tee /etc/systemd/system/latency-station.service >/dev/null <<UNIT
[Unit]
Description=Latency station page (docs/sendspin-latency.md)
After=network-online.target avahi-daemon.service
Wants=network-online.target

[Service]
User=$(id -un)
WorkingDirectory=$HOME/station
ExecStart=$HOME/venv/bin/python $HOME/station/webapp.py --port 8080
Restart=on-failure

[Install]
WantedBy=multi-user.target
UNIT
  sudo systemctl daemon-reload
  sudo systemctl enable -q latency-station
  sudo systemctl restart latency-station
  sleep 2; systemctl is-active latency-station'
echo "the page: http://$(echo "$HOST" | sed 's/.*@//'):8080/"
