"""What one click on a found Echo sets up besides Echo Local itself (__init__.py async_setup_entry, once per entry):

- The Echo in Home Assistant's ESPHome integration (its voice satellite, media player, every entity of hassmic's):
  the same flow as Settings > Devices & services > Add > ESPHome, with the address Echo Local already has.  hassmic
  speaks the native API without a key until Home Assistant gives it one, so the flow ends at once.  Music Assistant
  then pairs with the Echo by itself (Home Assistant 2026.11 hands it the Sendspin pairing token, hassmic #166).
- Drop In by voice: the repository's blueprint (blueprints/automation/drop_in.yaml, a copy beside this file) and one
  automation made from it, as the blueprint's own "Create automation" button would.  Once for the whole Home Assistant.

Each is done once, marked in the entry's data, and left alone after: a person who deletes the ESPHome entry or the
automation meant it."""
from __future__ import annotations

import asyncio
import logging
import os
import shutil

from homeassistant.config_entries import SOURCE_USER, ConfigEntry
from homeassistant.core import HomeAssistant
from homeassistant.helpers import device_registry as dr
from homeassistant.util.yaml import dump, load_yaml

from .const import DOMAIN

_LOGGER = logging.getLogger(__name__)

ESPHOME_PORT = 26053                    # hassmic's (-p), the firewall's range
DATA_ESPHOME = "esphome_done"
DATA_DROPIN = "drop_in_done"
BLUEPRINT = os.path.join(os.path.dirname(__file__), "blueprints", "drop_in.yaml")
BLUEPRINT_PATH = "hassmic/drop_in.yaml"
AUTOMATION_ID = "echo_local_drop_in"
_LOCK = "echo_local_setup_lock"


def esphome_entry(hass: HomeAssistant, host: str, mac: str):
    """the ESPHome entry of this Echo: by its MAC (ESPHome's unique id) or its address"""
    want = dr.format_mac(mac) if mac else ""
    for e in hass.config_entries.async_entries("esphome"):
        if (want and e.unique_id and dr.format_mac(e.unique_id) == want) or e.data.get("host") == host:
            return e
    return None


async def esphome(hass: HomeAssistant, entry: ConfigEntry, host: str, mac: str, port: int) -> str:
    """'added', 'there', or why not"""
    if esphome_entry(hass, host, mac):
        return "there"
    if "esphome" not in hass.config.components:
        from homeassistant.setup import async_setup_component
        await async_setup_component(hass, "esphome", {})
    flow = await hass.config_entries.flow.async_init("esphome", context={"source": SOURCE_USER},
                                                     data={"host": host, "port": port or ESPHOME_PORT})
    for _ in range(4):
        t = flow.get("type")
        if t == "create_entry":
            return "added"
        if t == "abort":
            return "there" if flow.get("reason") == "already_configured" else f"ESPHome stopped: {flow.get('reason')}"
        step = flow.get("step_id")
        if step in ("discovery_confirm", "confirm"):
            flow = await hass.config_entries.flow.async_configure(flow["flow_id"], {})
            continue
        # encryption_key (a key set on the Echo by hand), authenticate: a person has to answer; the flow waits for them
        # under Settings > Devices & services, as a discovered device does
        return f"ESPHome asks for {step}"
    return "ESPHome's flow did not end"


async def drop_in(hass: HomeAssistant) -> str:
    """the blueprint and its automation, once: 'added', 'there', or why not"""
    async with hass.data.setdefault(_LOCK, asyncio.Lock()):
        bp = hass.config.path("blueprints", "automation", *BLUEPRINT_PATH.split("/"))
        path = hass.config.path("automations.yaml")

        def work() -> str:
            if not os.path.exists(bp):
                os.makedirs(os.path.dirname(bp), exist_ok=True)
                shutil.copyfile(BLUEPRINT, bp)
            # automations.yaml is where the UI's automations go (configuration.yaml's default include); one of ours, or
            # any made from this blueprint, counts as there
            if not os.path.exists(path):
                return "no automations.yaml (automations not set up from the UI)"
            items = load_yaml(path) or []
            if not isinstance(items, list):
                return "automations.yaml is not a list"
            for a in items:
                if isinstance(a, dict) and (a.get("id") == AUTOMATION_ID
                                            or (a.get("use_blueprint") or {}).get("path") == BLUEPRINT_PATH):
                    return "there"
            items.append({"id": AUTOMATION_ID, "alias": "Echo Drop In by voice",
                          "description": "Made by Echo Local from hassmic's Drop In blueprint: \"Drop In on the kitchen\".",
                          "use_blueprint": {"path": BLUEPRINT_PATH, "input": {}}})
            tmp = path + ".echo_local"
            with open(tmp, "w", encoding="utf-8") as f:
                f.write(dump(items))
            os.replace(tmp, path)
            return "added"

        out = await hass.async_add_executor_job(work)
        if out == "added" and hass.services.has_service("automation", "reload"):
            await hass.services.async_call("automation", "reload", blocking=True)
        return out


async def run(hass: HomeAssistant, entry: ConfigEntry, host: str, mac: str, port: int = 0) -> dict:
    """both, each once per entry; what came of each (for the panel and the log)"""
    out = {}
    if not entry.data.get(DATA_ESPHOME):
        try:
            out["esphome"] = await esphome(hass, entry, host, mac, port)
        except Exception as e:  # noqa: BLE001 - ESPHome's own failures are many; the entry must still load
            out["esphome"] = f"failed: {e}"
        if out["esphome"] in ("added", "there"):
            hass.config_entries.async_update_entry(entry, data={**entry.data, DATA_ESPHOME: True})
    else:
        out["esphome"] = "there" if esphome_entry(hass, host, mac) else "removed by you"
    if not entry.data.get(DATA_DROPIN):
        try:
            out["drop_in"] = await drop_in(hass)
        except Exception as e:  # noqa: BLE001
            out["drop_in"] = f"failed: {e}"
        if out["drop_in"] in ("added", "there"):
            hass.config_entries.async_update_entry(entry, data={**entry.data, DATA_DROPIN: True})
    else:
        out["drop_in"] = "set up before"
    _LOGGER.info("%s: ESPHome %s, Drop In by voice %s", entry.title, out["esphome"], out["drop_in"])
    hass.data.setdefault(f"{DOMAIN}_setup", {})[entry.entry_id] = out
    return out
