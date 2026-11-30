"""Echo Local, the Home Assistant integration for Echos running hassmic: an Echo found on the network is added with
one click (and one press of its button, which lets Home Assistant in), and that sets up the rest:

- the Echo in ESPHome (voice satellite, media player, hassmic's entities), and through it Music Assistant's pairing;
- Drop In by voice (hassmic's blueprint and an automation of it);
- Kiosk Satellite on an Echo Show, where it is installed: Home Assistant's address and a login of the Echo's own
  (ks.py);
- the sidebar's "Echo Local": every Echo's own settings page, framed, with no button to press per browser (panel.py).

It talks to the Echo through its settings page API (api.py), as a browser approved there does."""
from __future__ import annotations

import logging
from dataclasses import dataclass
from pathlib import Path

from homeassistant.components.http import StaticPathConfig
from homeassistant.config_entries import ConfigEntry
from homeassistant.const import CONF_HOST
from homeassistant.core import HomeAssistant
from homeassistant.exceptions import ConfigEntryAuthFailed, ConfigEntryNotReady
from homeassistant.helpers import config_validation as cv
from homeassistant.helpers.aiohttp_client import async_get_clientsession
from homeassistant.helpers.typing import ConfigType

from . import ks, panel, setup as one_click
from .api import DEFAULT_PORT, Echo, EchoAuthError, EchoError
from .const import CONF_KEY, DOMAIN, PANEL_PATH, PANEL_URL

_LOGGER = logging.getLogger(__name__)
CONFIG_SCHEMA = cv.config_entry_only_config_schema(DOMAIN)


@dataclass
class EchoLocalData:
    echo: Echo


async def async_setup(hass: HomeAssistant, config: ConfigType) -> bool:
    await panel.async_setup(hass)
    fe = Path(__file__).parent / "frontend"
    # only code: no login to fetch it; the panel's data comes over the websocket with its login
    await hass.http.async_register_static_paths([StaticPathConfig(PANEL_URL, str(fe / "panel.js"), False)])
    from homeassistant.components import panel_custom
    await panel_custom.async_register_panel(hass, frontend_url_path=PANEL_PATH, webcomponent_name="echo-local-panel",
                                            sidebar_title="Echo Local", sidebar_icon="mdi:speaker-wireless",
                                            module_url=PANEL_URL, require_admin=True, embed_iframe=False)
    return True


async def async_setup_entry(hass: HomeAssistant, entry: ConfigEntry) -> bool:
    echo = Echo(async_get_clientsession(hass), entry.data[CONF_HOST], entry.data.get("port", DEFAULT_PORT), entry.data[CONF_KEY])
    try:
        hello = await echo.get_hello()
        if hello.get("node") != entry.unique_id:
            raise ConfigEntryNotReady(f"{entry.data[CONF_HOST]} is {hello.get('name')} now, not {entry.title}")
        state = await echo.state()
    except EchoAuthError as e:
        raise ConfigEntryAuthFailed(str(e)) from e
    except EchoError as e:
        raise ConfigEntryNotReady(str(e)) from e
    entry.runtime_data = EchoLocalData(echo)

    async def rest() -> None:
        # after the setup: ESPHome's own flow and the app's wait for root take seconds, and nothing here needs them
        await one_click.run(hass, entry, echo.host, entry.data.get("mac") or hello.get("mac", ""), int(hello.get("api") or 0))
        await ks.setup(hass, entry, echo, state)
    entry.async_create_background_task(hass, rest(), f"echo_local setup {entry.title}")
    return True


async def async_remove_entry(hass: HomeAssistant, entry: ConfigEntry) -> None:
    await ks.remove(hass, entry)


async def async_unload_entry(hass: HomeAssistant, entry: ConfigEntry) -> bool:
    return True
