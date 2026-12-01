"""Echo Local, the Home Assistant integration for Echos running hassmic: an Echo found on the network is added with
one click (and one press of its button, which lets Home Assistant in), and that sets up the rest:

- the Echo in ESPHome (voice satellite, media player, hassmic's entities), and through it Music Assistant's pairing;
- Drop In by voice (hassmic's blueprint and an automation of it);
- Kiosk Satellite on an Echo Show, where it is installed: Home Assistant's address and a login of the Echo's own
  (ks.py);
- Drop In from a dashboard: the "Echo Drop In" card (call.py, frontend/echo-local-call-card.js);
- the sidebar's "Echo Local": every Echo's own settings page, framed through Home Assistant (proxy.py), with no
  button to press per browser (panel.py).

It talks to the Echo through its settings page API (api.py), as a browser approved there does."""
from __future__ import annotations

import hashlib
import logging
from dataclasses import dataclass
from datetime import timedelta
from pathlib import Path

from homeassistant.components.http import StaticPathConfig
from homeassistant.config_entries import ConfigEntry
from homeassistant.const import CONF_HOST
from homeassistant.core import HomeAssistant
from homeassistant.exceptions import ConfigEntryAuthFailed, ConfigEntryNotReady
from homeassistant.helpers import config_validation as cv
from homeassistant.helpers.aiohttp_client import async_get_clientsession
from homeassistant.helpers.event import async_track_time_interval
from homeassistant.helpers.typing import ConfigType

from . import call, ks, panel, proxy, setup as one_click
from .api import DEFAULT_PORT, Echo, EchoAuthError, EchoError, EchoKeyError
from .const import CALL_CARD_URL, CONF_KEY, CONF_PUB, DOMAIN, PANEL_PATH, PANEL_URL

_LOGGER = logging.getLogger(__name__)
CONFIG_SCHEMA = cv.config_entry_only_config_schema(DOMAIN)
RENEW_EVERY = timedelta(days=30)        # the apps' login (ks.TOKEN_DAYS 90) renewed while Home Assistant runs for months


@dataclass
class EchoLocalData:
    echo: Echo


async def async_setup(hass: HomeAssistant, config: ConfigType) -> bool:
    await panel.async_setup(hass)
    await call.async_setup(hass)          # Drop In from a dashboard: the call card's websocket (call.py)
    await proxy.async_setup(hass)         # the settings pages through Home Assistant, for the panel's frame (proxy.py)
    fe = Path(__file__).parent / "frontend"
    # the panel's and the card's addresses carry their contents' digest: under one address a browser kept running the
    # old panel after an update (the fork's, whose tabs then called commands this one has not: "Unknown command")
    v = await hass.async_add_executor_job(_digests, fe)
    # only code: no login to fetch them; the panel's data and the call come over the websocket with its login
    await hass.http.async_register_static_paths([StaticPathConfig(PANEL_URL, str(fe / "panel.js"), False),
                                                 StaticPathConfig(CALL_CARD_URL, str(fe / "echo-local-call-card.js"), False)])
    from homeassistant.components.frontend import add_extra_js_url
    add_extra_js_url(hass, f"{CALL_CARD_URL}?v={v['echo-local-call-card.js']}")    # on every dashboard (AudioWorklets: no legacy build)
    from homeassistant.components import panel_custom
    await panel_custom.async_register_panel(hass, frontend_url_path=PANEL_PATH, webcomponent_name="echo-local-panel",
                                            sidebar_title="Echo Local", sidebar_icon="mdi:speaker-wireless",
                                            module_url=f"{PANEL_URL}?v={v['panel.js']}", require_admin=True, embed_iframe=False)
    return True


def _digests(fe: Path) -> dict[str, str]:
    return {f.name: hashlib.sha256(f.read_bytes()).hexdigest()[:12] for f in fe.glob("*.js")}


async def async_setup_entry(hass: HomeAssistant, entry: ConfigEntry) -> bool:
    echo = Echo(async_get_clientsession(hass), entry.data[CONF_HOST], entry.data.get("port", DEFAULT_PORT), entry.data[CONF_KEY],
                entry.data.get(CONF_PUB))
    try:
        hello = await echo.get_hello()
        if hello.get("node") != entry.unique_id:
            raise ConfigEntryNotReady(f"{entry.data[CONF_HOST]} is {hello.get('name')} now, not {entry.title}")
        state = await echo.state()
    except EchoKeyError as e:
        _LOGGER.error("%s: %s; let Home Assistant in again with the Echo's button if it is the Echo (a factory reset)", entry.title, e)
        raise ConfigEntryAuthFailed(str(e)) from e
    except EchoAuthError as e:
        raise ConfigEntryAuthFailed(str(e)) from e
    except EchoError as e:
        raise ConfigEntryNotReady(str(e)) from e
    if not entry.data.get(CONF_PUB):
        # an entry of a build that kept no key: the one whose answer was just signed under our approved key (state()
        # checks the Echo's signature, which only the holder of that key makes) is pinned from now on
        _LOGGER.info("%s: the Echo's key pinned (%s...)", entry.title, hello["pub"][:16])
        hass.config_entries.async_update_entry(entry, data={**entry.data, CONF_PUB: hello["pub"].lower()})
        echo.pin = hello["pub"].lower()
    entry.runtime_data = EchoLocalData(echo)
    ks.setup_begins(hass, entry)                    # its kiosk login renewed once in this setup (ks.login)

    async def rest() -> None:
        # after the setup: ESPHome's own flow and the app's wait for root take seconds, and nothing here needs them
        await one_click.run(hass, entry, echo.host, entry.data.get("mac") or hello.get("mac", ""), int(hello.get("api") or 0))
        await ks.setup(hass, entry, echo, state)
    entry.async_create_background_task(hass, rest(), f"echo_local setup {entry.title}")

    async def renew(_now) -> None:
        if not entry.data.get(ks.DATA_USER):
            return
        ks.setup_begins(hass, entry)
        try:
            await ks.setup(hass, entry, echo, await echo.state())
        except EchoError as e:
            _LOGGER.debug("%s: the apps' login not renewed now: %s", entry.title, e)
    entry.async_on_unload(async_track_time_interval(hass, renew, RENEW_EVERY, name=f"echo_local renew {entry.title}"))
    return True


async def async_remove_entry(hass: HomeAssistant, entry: ConfigEntry) -> None:
    await ks.remove(hass, entry)


async def async_unload_entry(hass: HomeAssistant, entry: ConfigEntry) -> bool:
    return True
