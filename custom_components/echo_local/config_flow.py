"""Adding an Echo: its address (or found on the network: the ESPHome mDNS hassmic announces says platform=hassmic), then
one press of its action button lets Home Assistant in, as a browser is let into its settings page."""
from __future__ import annotations

import logging
from typing import Any

import voluptuous as vol

from homeassistant.config_entries import SOURCE_IGNORE, SOURCE_USER, ConfigEntry, ConfigFlow, ConfigFlowResult, OptionsFlowWithReload
from homeassistant.core import callback
from homeassistant.helpers import selector
from homeassistant.const import CONF_HOST, CONF_PORT
from homeassistant.helpers.aiohttp_client import async_get_clientsession
from homeassistant.helpers.service_info.zeroconf import ZeroconfServiceInfo

from .api import DEFAULT_PORT, Echo, EchoError, new_key
from . import call as c, kiosk as h, ks as k
from .const import CONF_KEY, CONF_MAC, CONF_NODE, CONF_PUB, DOMAIN

_LOGGER = logging.getLogger(__name__)


class EchoLocalConfigFlow(ConfigFlow, domain=DOMAIN):
    VERSION = 1

    @staticmethod
    @callback
    def async_get_options_flow(entry: ConfigEntry) -> EchoLocalOptionsFlow:
        return EchoLocalOptionsFlow()

    def __init__(self) -> None:
        self.host: str | None = None
        self.port = DEFAULT_PORT
        self.key = new_key()
        self.hello: dict = {}
        self.asked = False

    def _echo(self) -> Echo:
        return Echo(async_get_clientsession(self.hass), self.host, self.port, self.key)

    async def _identify(self) -> None:
        """hello: who it is; one config entry per Echo, by its node (echo-show-5-5695c4)"""
        self.hello = await self._echo().get_hello()
        await self.async_set_unique_id(self.hello["node"])

    async def _known(self) -> ConfigFlowResult | None:
        """an Echo added already (its node): its entry moves to this address only where the Echo there is the one let
        in (the pinned key, and an answer signed under the entry's approved key); else nothing changes.  Anyone on the
        LAN can announce a node, and the hello is unsigned: an entry that moved on its word would talk to that host"""
        entry = self.hass.config_entries.async_entry_for_domain_unique_id(DOMAIN, self.unique_id) if self.unique_id else None
        if entry is None or (entry.source == SOURCE_IGNORE and self.source == SOURCE_USER):
            return None                     # (one ignored when found: added by hand all the same, as Home Assistant lets)
        pinned = (entry.data.get(CONF_PUB) or "").lower()
        if (entry.data.get(CONF_HOST), entry.data.get(CONF_PORT, DEFAULT_PORT)) == (self.host, self.port):
            return self.async_abort(reason="already_configured")
        if not pinned:
            # an entry of a build that kept no key (pinned at its next setup): nothing here could prove the host is
            # the Echo, so it moves only where a person typed the address; never on an announcement
            if self.source == SOURCE_USER:
                self._abort_if_unique_id_configured(updates={CONF_HOST: self.host, CONF_PORT: self.port})
            return self.async_abort(reason="already_configured")
        if (self.hello.get("pub") or "").lower() != pinned:
            _LOGGER.warning("%s: %s:%s announces it with another key: the entry stays at %s", entry.title, self.host,
                            self.port, entry.data.get(CONF_HOST))
            return self.async_abort(reason="different_key")
        echo = Echo(async_get_clientsession(self.hass), self.host, self.port, entry.data[CONF_KEY], pinned)
        try:
            await echo.state()              # signed: only the Echo itself holds the key that makes it
        except EchoError as e:
            _LOGGER.warning("%s: %s:%s did not answer as the Echo (%s): the entry stays at %s", entry.title, self.host,
                            self.port, e, entry.data.get(CONF_HOST))
            return self.async_abort(reason="different_key")
        self._abort_if_unique_id_configured(updates={CONF_HOST: self.host, CONF_PORT: self.port})
        return self.async_abort(reason="already_configured")

    def _button(self) -> str:
        return "both volume keys together" if self.hello.get("action") == "volume_keys" else "the action button (the dot)"

    async def async_step_user(self, user_input: dict[str, Any] | None = None) -> ConfigFlowResult:
        errors: dict[str, str] = {}
        if user_input is not None:
            self.host, self.port = user_input[CONF_HOST].strip(), user_input.get(CONF_PORT, DEFAULT_PORT)
            try:
                await self._identify()
            except EchoError:
                errors["base"] = "cannot_connect"
            else:
                if known := await self._known():
                    return known
                return await self.async_step_approve()
        return self.async_show_form(step_id="user", errors=errors, data_schema=vol.Schema({
            vol.Required(CONF_HOST, default=self.host or ""): str,
            vol.Optional(CONF_PORT, default=self.port): int}))

    async def async_step_zeroconf(self, discovery_info: ZeroconfServiceInfo) -> ConfigFlowResult:
        if (discovery_info.properties.get("platform") or "").lower() != "hassmic":
            return self.async_abort(reason="not_hassmic")
        self.host = str(discovery_info.ip_address)
        try:
            await self._identify()
        except EchoError:
            return self.async_abort(reason="cannot_connect")
        if known := await self._known():
            return known
        self.context["title_placeholders"] = {"name": self.hello.get("name", self.host)}
        return await self.async_step_confirm()

    async def async_step_confirm(self, user_input: dict[str, Any] | None = None) -> ConfigFlowResult:
        if user_input is not None:
            return await self.async_step_approve()
        return self.async_show_form(step_id="confirm", description_placeholders={"name": self.hello.get("name", self.host)})

    async def async_step_approve(self, user_input: dict[str, Any] | None = None) -> ConfigFlowResult:
        """asks the Echo to let this key in (it plays its login sound and shows the blue ring), then waits for "Submit"
        after the press; a login runs out after a minute, asked again then"""
        errors: dict[str, str] = {}
        echo = self._echo()
        try:
            await echo.get_hello()
            state = await echo.login("Home Assistant")
        except EchoError:
            return self.async_abort(reason="cannot_connect")
        if state == "refused":             # another login at the same moment, or turned down: a new key, ask again
            self.key = new_key(); echo = self._echo(); await echo.get_hello(); state = await echo.login("Home Assistant")
            errors["base"] = "refused"
        if state == "approved":
            # the key the login was made under, pinned: the Echo's from now on (api.py Echo.pin)
            data = {CONF_HOST: self.host, "port": self.port, CONF_KEY: echo.key, CONF_NODE: echo.hello["node"],
                    CONF_PUB: echo.hello["pub"].lower(), CONF_MAC: echo.hello.get("mac", ""), "name": echo.hello.get("name", self.host)}
            if self.source == "reauth":
                # (the rest of the entry's data kept: the kiosk's user and password, what was set up once)
                return self.async_update_reload_and_abort(self._get_reauth_entry(), data_updates=data)
            return self.async_create_entry(title=self.hello.get("name", self.host), data=data)
        if user_input is not None and not errors:
            errors["base"] = "not_approved"
        self.asked = True
        return self.async_show_form(step_id="approve", errors=errors,
                                    description_placeholders={"name": self.hello.get("name", self.host), "button": self._button()})

    async def async_step_reauth(self, entry_data: dict[str, Any]) -> ConfigFlowResult:
        """the Echo forgot this key (a factory reset, the login revoked on its page): let a new one in"""
        self.host, self.port = entry_data[CONF_HOST], entry_data.get("port", DEFAULT_PORT)
        return await self.async_step_reauth_confirm()

    async def async_step_reauth_confirm(self, user_input: dict[str, Any] | None = None) -> ConfigFlowResult:
        """first a Submit: the login lights up the Echo and waits a minute for its button, so only when someone is there"""
        if user_input is None:
            return self.async_show_form(step_id="reauth_confirm", description_placeholders={"name": self._get_reauth_entry().title})
        try:
            await self._identify()
        except EchoError:
            return self.async_abort(reason="cannot_connect")
        self._abort_if_unique_id_mismatch(reason="wrong_device")
        return await self.async_step_approve()


class EchoLocalOptionsFlow(OptionsFlowWithReload):
    """The Echo Show's screen: the home app made for hassmic (kiosk.py: Echo-Wall's screens and login) and Kiosk
    Satellite (ks.py), the dashboard, the login's rights, Home Assistant's address.  The entry reloads on Submit, and
    its setup sends it on."""

    async def async_step_init(self, user_input: dict[str, Any] | None = None) -> ConfigFlowResult:
        o = self.config_entry.options
        if user_input is not None:
            return self.async_create_entry(data={**o, **user_input})
        kinds = [selector.SelectOptionDict(value=v, label=l) for v, l in (
            ("wall", "Home: the home app's own (Echo-Wall's Home)"), ("dashboard", "A Home Assistant dashboard"),
            ("clock", "Clock: the home app's own (where it has one)"), ("custom", "A web page of your own"))]
        schema = vol.Schema({
            # the home app made for hassmic (Echo-Wall): kiosk.py
            vol.Required(h.OPT_KIOSK, default=o.get(h.OPT_KIOSK, False)): bool,
            vol.Optional(h.OPT_APP, default=o.get(h.OPT_APP, "")): str,
            vol.Required(h.OPT_SCREENS, default=[x for x in o.get(h.OPT_SCREENS, ["wall", "dashboard"]) if x in h.SCREEN_KINDS]):
                selector.SelectSelector(selector.SelectSelectorConfig(options=kinds, multiple=True)),
            vol.Required(h.OPT_DEFAULT, default=o.get(h.OPT_DEFAULT) if o.get(h.OPT_DEFAULT) in h.SCREEN_KINDS else "wall"):
                selector.SelectSelector(selector.SelectSelectorConfig(options=kinds, mode=selector.SelectSelectorMode.DROPDOWN)),
            vol.Optional(h.OPT_CUSTOM_NAME, default=o.get(h.OPT_CUSTOM_NAME, "")): str,
            vol.Optional(h.OPT_CUSTOM_URL, default=o.get(h.OPT_CUSTOM_URL, "")): str,
            vol.Required(h.OPT_RETURN, default=o.get(h.OPT_RETURN, 120)):
                selector.NumberSelector(selector.NumberSelectorConfig(min=0, max=3600, step=10, unit_of_measurement="s", mode=selector.NumberSelectorMode.BOX)),
            vol.Optional(h.OPT_APP_SETTINGS, default=o.get(h.OPT_APP_SETTINGS, "")):
                selector.TextSelector(selector.TextSelectorConfig(multiline=True)),
            # Kiosk Satellite (ks.py)
            vol.Required(k.OPT_KS, default=o.get(k.OPT_KS, True)): bool,
            # both: the dashboard, the login's rights, Home Assistant's address for the Echo
            vol.Optional(k.OPT_DASHBOARD, default=o.get(k.OPT_DASHBOARD, "")): str,
            vol.Required(k.OPT_ADMIN, default=o.get(k.OPT_ADMIN, False)): bool,
            vol.Optional(k.OPT_URL, default=o.get(k.OPT_URL, "")): str,
            # Drop In from a dashboard (call.py): administrators only, unless this
            vol.Required(c.OPT_CALL_ANYONE, default=o.get(c.OPT_CALL_ANYONE, False)): bool,
        })
        return self.async_show_form(step_id="init", data_schema=schema,
                                    description_placeholders={"url": k.ha_url(self.hass, self.config_entry)})
