"""Kiosk Satellite (me.jxl.kiosk_satellite, scripts/kiosk-install.sh) on an Echo Show, set up from Home Assistant.

The app is someone else's (CC BY-NC-ND: no patched builds), so it is set up through its own remote API (port 2324,
https://kiosksatellite.com/docs/remote-api/): POST /api/login {password} -> a bearer token, PATCH /api/settings
{key: value}.  That API runs only once the app has an admin password, and the app takes one from outside only by its
ProvisionActivity, which only the adb shell may start: the Echo's root does that (web.c /api/kiosk/provision ->
main.sh kiosk_provision) with a password made here and kept in the entry.  Then, through the app's API: Home
Assistant's address and a login of this Echo's own (a Home Assistant user made for it, local only, removed with the
entry), and its voice assistant off (hassmic is the satellite; the microphone is hassmic's).

The app's API is plain HTTP on the LAN unless its own "Use HTTPS" is on: the token travels as it would from the app's
own admin page."""
from __future__ import annotations

import asyncio
import hashlib
import logging
import secrets
import time
from datetime import timedelta

import aiohttp

from homeassistant.auth.const import GROUP_ID_ADMIN, GROUP_ID_USER
from homeassistant.auth.models import TOKEN_TYPE_LONG_LIVED_ACCESS_TOKEN
from homeassistant.config_entries import ConfigEntry
from homeassistant.core import HomeAssistant
from homeassistant.helpers.aiohttp_client import async_get_clientsession
from homeassistant.helpers.network import NoURLAvailableError, get_url

from .api import Echo, EchoError

_LOGGER = logging.getLogger(__name__)

KS_PORT = 2324
OPT_KS = "kiosk_satellite"              # set Kiosk Satellite up from here (on by default where it is installed)
OPT_DASHBOARD = "kiosk_dashboard"       # url path of the dashboard it starts on ("" or "lovelace": the default one)
OPT_ADMIN = "kiosk_admin"               # its Home Assistant user an administrator
OPT_URL = "kiosk_ha_url"                # Home Assistant's address as the Echo reaches it; empty: get_url's
DATA_PASSWORD, DATA_USER, DATA_TOKEN, DATA_SENT = "ks_password", "kiosk_user", "kiosk_token", "ks_sent"
STATUS = "echo_local_ks_status"
RENEWED = "echo_local_ks_renewed"       # entries whose login was renewed in this setup (setup_begins clears it)
TOKEN_DAYS = 90                         # a stolen token's use runs out; each setup makes a new one, long before


def ha_url(hass: HomeAssistant, entry: ConfigEntry) -> str:
    u = (entry.options.get(OPT_URL) or "").strip().rstrip("/")
    if u:
        return u
    try:
        # the address the LAN reaches: the Echo's firewall lets the app out, but a local address needs no internet
        return get_url(hass, allow_external=False, allow_cloud=False, prefer_external=False).rstrip("/")
    except NoURLAvailableError:
        return get_url(hass).rstrip("/")


def status(hass: HomeAssistant, entry: ConfigEntry) -> dict:
    """what came of the last setup since Home Assistant started: {at, ok, error, step} ({} none yet)"""
    return dict(hass.data.get(STATUS, {}).get(entry.entry_id) or {})


def _say(hass: HomeAssistant, entry: ConfigEntry, ok: bool, step: str, error: str = "") -> None:
    hass.data.setdefault(STATUS, {})[entry.entry_id] = {"at": time.time(), "ok": ok, "step": step, "error": error}


def setup_begins(hass: HomeAssistant, entry: ConfigEntry) -> None:
    """the entry is set up (Home Assistant's start, a reload, the options changed): login() makes a new token once"""
    hass.data.setdefault(RENEWED, set()).discard(entry.entry_id)


async def login(hass: HomeAssistant, entry: ConfigEntry) -> str:
    """the apps' Home Assistant user and token (one login for Kiosk Satellite and the home app): the user made once,
    kept in the entry's data; the token valid TOKEN_DAYS, a new one at the first call of every setup (setup_begins),
    so it never runs out while Echo Local runs.  The token before it stays until the next renewal: an app the new one
    could not reach now (the Echo asleep, the app closed) keeps its login until it gets the new one; older ones go"""
    groups = [GROUP_ID_ADMIN if entry.options.get(OPT_ADMIN) else GROUP_ID_USER]
    user = None
    if uid := entry.data.get(DATA_USER):
        user = await hass.auth.async_get_user(uid)
    if user is None:
        user = await hass.auth.async_create_user(f"{entry.title} kiosk", group_ids=groups, local_only=True)
        hass.config_entries.async_update_entry(entry, data={**entry.data, DATA_USER: user.id, DATA_TOKEN: ""})
    elif [g.id for g in user.groups] != groups:
        await hass.auth.async_update_user(user, group_ids=groups)
    token = entry.data.get(DATA_TOKEN) or ""
    renewed = hass.data.setdefault(RENEWED, set())
    current = hass.auth.async_validate_access_token(token) if token else None
    if current is not None and entry.entry_id in renewed:
        return token
    for rt in list(user.refresh_tokens.values()):        # every token but the current one goes (it goes next time)
        if current is None or rt.id != current.id:
            hass.auth.async_remove_refresh_token(rt)
    # (client names are unique per user: one of its own each)
    rt = await hass.auth.async_create_refresh_token(user, client_name=f"Echo Local kiosk ({entry.unique_id}, {secrets.token_hex(4)})",
                                                    token_type=TOKEN_TYPE_LONG_LIVED_ACCESS_TOKEN,
                                                    access_token_expiration=timedelta(days=TOKEN_DAYS))
    token = hass.auth.async_create_access_token(rt)
    renewed.add(entry.entry_id)
    hass.config_entries.async_update_entry(entry, data={**entry.data, DATA_TOKEN: token})
    return token


async def remove(hass: HomeAssistant, entry: ConfigEntry) -> None:
    """the entry's user goes with it"""
    if uid := entry.data.get(DATA_USER):
        if user := await hass.auth.async_get_user(uid):
            await hass.auth.async_remove_user(user)


class KioskSatellite:
    def __init__(self, session: aiohttp.ClientSession, host: str, password: str, port: int = KS_PORT):
        self.session, self.base, self.password = session, f"http://{host}:{port}", password
        self.token: str | None = None

    async def _login(self) -> bool:
        try:
            async with self.session.post(self.base + "/api/login", json={"password": self.password},
                                         timeout=aiohttp.ClientTimeout(total=8)) as r:
                if r.status != 200:
                    return False
                self.token = (await r.json()).get("token")
                return bool(self.token)
        except (aiohttp.ClientError, TimeoutError, ValueError):
            return False

    async def settings(self) -> dict:
        async with self.session.get(self.base + "/api/settings", headers={"Authorization": f"Bearer {self.token}"},
                                    timeout=aiohttp.ClientTimeout(total=10)) as r:
            r.raise_for_status()
            return await r.json()

    async def patch(self, values: dict) -> None:
        async with self.session.patch(self.base + "/api/settings", json=values,
                                      headers={"Authorization": f"Bearer {self.token}"},
                                      timeout=aiohttp.ClientTimeout(total=15)) as r:
            if r.status >= 400:
                raise EchoError(f"Kiosk Satellite refused its settings ({r.status}: {(await r.text())[:200]})")

    async def command(self, name: str, params: dict | None = None) -> None:
        async with self.session.post(self.base + f"/api/commands/{name}", json=params or {},
                                     headers={"Authorization": f"Bearer {self.token}"},
                                     timeout=aiohttp.ClientTimeout(total=15)) as r:
            if r.status >= 400:
                raise EchoError(f"Kiosk Satellite: {name} answered {r.status}")


async def setup(hass: HomeAssistant, entry: ConfigEntry, echo: Echo, state: dict) -> None:
    """Kiosk Satellite connected to Home Assistant, if it is installed and the options want it.  Never raises: the
    outcome goes into status() for the panel and the log."""
    if not state.get("kiosk_app") or not entry.options.get(OPT_KS, True):
        return
    session = async_get_clientsession(hass)
    pw = entry.data.get(DATA_PASSWORD)
    if not pw:
        pw = secrets.token_urlsafe(24).replace("-", "").replace("_", "")[:32]
        hass.config_entries.async_update_entry(entry, data={**entry.data, DATA_PASSWORD: pw})
    app = KioskSatellite(session, echo.host, pw)
    try:
        if not await app._login():
            # not provisioned yet (or the app's data was cleared): root sets the password; its kiosk_tick runs every 10 s
            _say(hass, entry, False, "provisioning")
            try:
                await echo.kiosk_provision(pw)
            except EchoError as e:
                # one request at a time (web.c): an earlier setup's is still with root, and it carries this password
                if "under way" not in str(e):
                    raise
            for _ in range(30):
                await asyncio.sleep(2)
                if await app._login():
                    break
            else:
                raise EchoError("Kiosk Satellite's remote admin did not come up (is the app open on the Echo?)")
        try:                                        # the Echo's settings page frames the app's admin with it
            await echo.kiosk_password(pw)
        except EchoError as e:
            _LOGGER.debug("%s: the Echo did not keep Kiosk Satellite's password (an older build?): %s", entry.title, e)
        url = ha_url(hass, entry)
        token = await login(hass, entry)
        # a list of definitions, each with its key and value; a secret's value comes back empty, so whether the token
        # is the app's is what this entry sent last (DATA_SENT: a digest of it)
        current = {d.get("key"): d.get("value") for d in (await app.settings()).get("settings", []) if isinstance(d, dict)}
        want = {"ha.url": url, "ha.auto_login": True, "voice.enabled": False}
        # the start URL is what marks the app set up: its own wizard sets it last, and the app leaves the wizard and
        # goes there by itself (remote-ui wizard.js); without it the wizard stays on the screen whatever else is set
        dash = (entry.options.get(OPT_DASHBOARD) or "").strip("/") or "lovelace"
        want["browser.start_url"] = f"{url}/{dash}"
        changed = {k: v for k, v in want.items() if current.get(k) != v}
        sent = hashlib.sha256(f"{url}\n{token}".encode()).hexdigest()[:32]
        if entry.data.get(DATA_SENT) != sent or not current.get("ha.url"):
            changed["ha.token"] = token
        if changed:
            await app.patch(changed)
            try:
                await app.command("loadStartUrl")       # (set up already: the start page again, with the new login)
            except EchoError as e:
                _LOGGER.debug("%s: %s (the app goes to its start page by itself)", entry.title, e)
            hass.config_entries.async_update_entry(entry, data={**entry.data, DATA_SENT: sent})
            _LOGGER.info("%s: Kiosk Satellite connected to Home Assistant at %s (%s)", entry.title, url,
                         ", ".join(k for k in changed if k != "ha.token") + (", a new login" if "ha.token" in changed else ""))
        _say(hass, entry, True, "done")
    except (EchoError, aiohttp.ClientError, TimeoutError) as e:
        _LOGGER.warning("%s: Kiosk Satellite could not be set up: %s", entry.title, e)
        _say(hass, entry, False, "failed", str(e))

