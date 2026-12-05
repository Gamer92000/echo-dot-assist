#!/bin/sh /etc/rc.common
# Stock BSA server, plus the version-checked mibt_ble with fail-closed pairing.
START=75
USE_PROCD=1

start_service() {
  mkdir -p /tmp/mdz25-bt
  chmod 700 /tmp/mdz25-bt
  rm -f /tmp/mdz25-bt/pair-deadline
  procd_open_instance
  procd_set_param command /usr/bin/bsa_server -d /dev/ttyS1 -r 13 -lpm -p /etc/bt/bcmdhd_37M.hcd -u /var/run/ --all=0
  procd_set_param respawn 3600 5 5
  procd_close_instance

  procd_open_instance
  procd_set_param command /data/mdz25-assist/mibt_ble
  procd_set_param env LD_PRELOAD=/data/mdz25-assist/bt_guard.so
  procd_set_param respawn 3600 5 5
  procd_close_instance
}

restart() {
  stop
  sleep 1
  start
}
