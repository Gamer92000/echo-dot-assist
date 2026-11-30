"""The Echo's settings page API (src/hassmic/web.c), as a browser speaks it: an X25519 key approved once with the Echo's
action button, every request and answer signed with BLAKE2b keyed from the shared secret.  Plain HTTP on the LAN
(port 28931); the signatures keep others from acting or answering in the Echo's name, and the one secret that goes to
the Echo (Kiosk Satellite's admin password) goes sealed, as the page seals a Wi-Fi password."""
from __future__ import annotations

import asyncio
import hashlib
import json
import time

import aiohttp
from cryptography.hazmat.primitives.asymmetric.x25519 import X25519PrivateKey, X25519PublicKey
from cryptography.hazmat.primitives.serialization import Encoding, NoEncryption, PrivateFormat, PublicFormat

DEFAULT_PORT = 28931


class EchoError(Exception):
    """the Echo could not be reached, or answered nonsense"""


class EchoAuthError(EchoError):
    """not (or no longer) approved: a factory reset, the login revoked on the page"""


def new_key() -> str:
    return X25519PrivateKey.generate().private_bytes(Encoding.Raw, PrivateFormat.Raw, NoEncryption()).hex()


class Echo:
    def __init__(self, session: aiohttp.ClientSession, host: str, port: int = DEFAULT_PORT, key: str | None = None):
        self.session, self.host, self.port = session, host, port
        self.sk = X25519PrivateKey.from_private_bytes(bytes.fromhex(key or new_key()))
        self.pub = self.sk.public_key().public_bytes(Encoding.Raw, PublicFormat.Raw)
        self.key = self.sk.private_bytes(Encoding.Raw, PrivateFormat.Raw, NoEncryption()).hex()
        self.hello: dict = {}
        self.k: bytes | None = None
        self._ctr = 0

    @property
    def base(self) -> str:
        return f"http://{self.host}:{self.port}"

    async def _req(self, method: str, path: str, body: bytes = b"", headers: dict | None = None):
        try:
            async with self.session.request(method, self.base + path, data=body or None, headers=headers or {},
                                            timeout=aiohttp.ClientTimeout(total=15)) as r:
                return r.status, dict(r.headers), await r.read()
        except (aiohttp.ClientError, TimeoutError) as e:
            raise EchoError(f"{self.host}: {e}") from e

    async def get_hello(self) -> dict:
        """who the Echo is (name, node, model, its key, its MAC); the shared key from it"""
        st, _, data = await self._req("GET", "/api/hello")
        if st != 200:
            raise EchoError(f"{self.host}: /api/hello answered {st}")
        try:
            self.hello = json.loads(data)
            dev = bytes.fromhex(self.hello["pub"])
        except (ValueError, KeyError) as e:
            raise EchoError(f"{self.host}: not an Echo running hassmic") from e
        shared = self.sk.exchange(X25519PublicKey.from_public_bytes(dev))
        self.k = hashlib.blake2b(b"hassmic web 1" + dev + self.pub, key=shared, digest_size=32).digest()
        return self.hello

    async def login(self, label: str = "Home Assistant") -> str:
        """ask to be let in: 'waiting' (for the action button), 'approved' or 'refused'"""
        st, _, data = await self._req("POST", "/api/login", f"{self.pub.hex()} {label}".encode())
        if st != 200:
            raise EchoError(f"{self.host}: /api/login answered {st}")
        return json.loads(data).get("login", "refused")

    def _counter(self) -> int:
        # each request's own, increasing: the Echo takes each once within a window of the last 64 (web.c signed_ok)
        self._ctr = max(self._ctr + 1, int(time.time() * 1e6))
        return self._ctr

    def seal(self, ctr: int, data: bytes) -> bytes:
        """web.c unseal's other half (web/crypto.js seal): XOR with BLAKE2b-512 blocks keyed with EK over the request's
        counter, "\n" and the block's index; EK = BLAKE2b-256 keyed with K over "hassmic seal 1"."""
        ek = hashlib.blake2b(b"hassmic seal 1", key=self.k, digest_size=32).digest()
        out = bytearray(len(data))
        for i in range(0, (len(data) + 63) // 64):
            ks = hashlib.blake2b(f"{ctr}\n".encode() + bytes([i]), key=ek, digest_size=64).digest()
            for j in range(64):
                if i * 64 + j < len(data):
                    out[i * 64 + j] = data[i * 64 + j] ^ ks[j]
        return bytes(out)

    async def call(self, method: str, path: str, body: bytes = b"", ctr: int | None = None) -> bytes:
        if self.k is None:
            await self.get_hello()
        ctr = ctr if ctr is not None else self._counter()
        mac = hashlib.blake2b(f"{method}\n{path}\n{ctr}\n".encode() + body, key=self.k, digest_size=16).hexdigest()
        st, h, data = await self._req(method, path, body, {"X-HM-Pub": self.pub.hex(), "X-HM-Ctr": str(ctr), "X-HM-Mac": mac})
        if st == 401:
            raise EchoAuthError(f"{self.host}: not logged in")
        want = hashlib.blake2b(f"RESP\n{ctr}\n".encode() + data, key=self.k, digest_size=16).hexdigest()
        if h.get("X-HM-Mac") != want:
            raise EchoError(f"{self.host}: an answer without the Echo's signature")
        if st >= 400:
            try:
                why = json.loads(data).get("error", "")
            except ValueError:
                why = ""
            raise EchoError(why or f"{path}: {st}")
        return data

    # ---------------------------------------------------------------- what Echo Local sets up

    async def state(self) -> dict:
        """the settings page's whole state (web.c /api/state): device, settings, kiosk_app (Kiosk Satellite installed)"""
        return json.loads(await self.call("GET", "/api/state"))

    async def let_in(self, browser_pub: str, label: str) -> None:
        """a browser's key let in on this one's word (web.c /api/clients/add): the settings page framed in the panel"""
        bytes.fromhex(browser_pub)
        if len(browser_pub) != 64:
            raise EchoError("not a browser key")
        await self.call("POST", "/api/clients/add", f"{browser_pub} {label[:60]}".encode())

    async def kiosk_provision(self, password: str) -> None:
        """Kiosk Satellite's remote admin with this password (web.c /api/kiosk/provision; root sets it within ~10 s)"""
        if self.k is None:
            await self.get_hello()
        ctr = self._counter()
        sealed = self.seal(ctr, password.encode())
        await self.call("POST", "/api/kiosk/provision", sealed.hex().encode(), ctr=ctr)
