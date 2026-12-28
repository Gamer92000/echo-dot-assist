"""A stand-in Home Assistant for tools/wikishots/shots.mjs: connects to build/hassmic-host over the ESPHome API and
subscribes the voice assistant, as Home Assistant does, so the settings page shows a set-up Echo.  Nothing else."""
import asyncio
import sys

from aioesphomeapi import APIClient


async def main():
    cli = APIClient("127.0.0.1", int(sys.argv[1]), None)
    await cli.connect(login=True)
    await cli.device_info()
    await cli.list_entities_services()
    cli.subscribe_voice_assistant(handle_start=lambda *a: asyncio.sleep(0), handle_stop=lambda *a: asyncio.sleep(0))
    print("wikishots: Home Assistant stand-in connected", flush=True)
    await asyncio.sleep(10**6)


asyncio.run(main())
