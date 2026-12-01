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
import re
import shutil

from homeassistant.config_entries import SOURCE_USER, ConfigEntry
from homeassistant.core import HomeAssistant
from homeassistant.helpers import device_registry as dr
from homeassistant.util.yaml import dump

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
        out = await hass.async_add_executor_job(_drop_in_files, bp, path)
        if out == "added" and hass.services.has_service("automation", "reload"):
            await hass.services.async_call("automation", "reload", blocking=True)
        return out


_ID_LINE = re.compile(r"^\s*(?:-\s+)?id:\s*['\"]?" + re.escape(AUTOMATION_ID) + r"['\"]?\s*(?:#.*)?$", re.M)


def _drop_in_files(bp: str, path: str) -> str:
    """automations.yaml is where the UI's automations go (configuration.yaml's default include), and it is a person's
    file too: never read in and written back whole (that loses comments, !include, !secret and the order), only the
    one automation's text appended where none of its id (or any made from this blueprint) is there.  The file's own
    text is the test: a block list (the UI's form), or an empty one ("[]", what Home Assistant starts with)"""
    if not os.path.exists(bp):
        os.makedirs(os.path.dirname(bp), exist_ok=True)
        shutil.copyfile(BLUEPRINT, bp)
    if not os.path.exists(path):
        return "no automations.yaml (automations not set up from the UI)"
    with open(path, encoding="utf-8") as f:
        text = f.read()
    body = [l for l in text.splitlines() if l.strip() and not l.lstrip().startswith("#")]
    if _ID_LINE.search(text) or any(BLUEPRINT_PATH in l for l in body):
        return "there"
    item = dump([{"id": AUTOMATION_ID, "alias": "Echo Drop In by voice",
                  "description": "Made by Echo Local from hassmic's Drop In blueprint: \"Drop In on the kitchen\".",
                  "use_blueprint": {"path": BLUEPRINT_PATH, "input": {}}}])
    if not body:
        new = text + ("" if not text or text.endswith("\n") else "\n") + item
    elif len(body) == 1 and body[0].strip() == "[]":
        # the empty list's line goes (a list cannot be both "[]" and a block); every other line stays where it is
        lines = text.splitlines(keepends=True)
        i = next(n for n, l in enumerate(lines) if l.strip() == "[]")
        rest = "".join(lines[:i] + lines[i + 1:])
        new = rest + ("" if not rest or rest.endswith("\n") else "\n") + item
    elif body[0].lstrip().startswith("-") and not body[0].startswith((" ", "\t")):
        new = text + ("" if text.endswith("\n") else "\n") + item
    else:
        return "automations.yaml is not a list of automations in the UI's form: not changed (add it from the blueprint)"
    tmp = path + ".echo_local"
    with open(tmp, "w", encoding="utf-8") as f:
        f.write(new)
        f.flush(); os.fsync(f.fileno())
    try:
        shutil.copymode(path, tmp)
    except OSError:
        pass
    os.replace(tmp, path)
    return "added"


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
