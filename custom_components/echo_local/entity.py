"""What Echo Local's entities share: the device they are on (the Echo's, by its node, and the ESPHome device's by MAC)."""
from __future__ import annotations

from homeassistant.config_entries import ConfigEntry
from homeassistant.helpers import device_registry as dr
from homeassistant.helpers.device_registry import DeviceInfo

from .const import CONF_MAC, CONF_NODE, DOMAIN


def device_info(entry: ConfigEntry, hello: dict) -> DeviceInfo:
    info = DeviceInfo(identifiers={(DOMAIN, entry.data[CONF_NODE])}, name=entry.title, manufacturer="hassmic",
                      model=hello.get("model"), sw_version=hello.get("version"))
    if entry.data.get(CONF_MAC):        # the esphome integration's device has the same (Home Assistant keeps the two
                                        # integrations' devices apart; the MAC ties them)
        info["connections"] = {(dr.CONNECTION_NETWORK_MAC, dr.format_mac(entry.data[CONF_MAC]))}
    return info
