"""What the tests' strict Sendspin servers let through, and nothing more.

hassmic offers set_multichannel_group (Music Assistant 2.11's sets, aiosendspin 14) to every spec 1.0 server, as
aiosendspin 14's own client does: nothing on the wire tells 2.11 from 2.10.  aiosendspin 10.2.1 (Music Assistant 2.10.7
and 2.10.8) does not know the command, drops it and counts that as a deviation: one warning per player in Music
Assistant, which runs lenient; a strict server closes the connection.  Later versions take unknown commands without a
word (the spec's rule since).  So a strict 10.2.1 server here lets exactly that one through: only where the command it
did not know is set_multichannel_group and nothing else, every other deviation as before.  `tolerated` counts them, for
the test that wants to see it happen.

Import after the aiosendspin a test runs with (sys.path set): it patches that one."""

tolerated = 0


def _patch():
    try:
        from aiosendspin.server.roles.player.v1 import PlayerV1Role
    except ImportError:                              # 9.1.1: hassmic sends its own dialect there, without the command
        return
    original = getattr(PlayerV1Role, "client_state_deviations", None)
    if original is None or getattr(original, "_hassmic", False):
        return

    def client_state_deviations(self, payload):
        global tolerated
        reasons = original(self, payload)
        state = payload.player
        if state is not None and getattr(state, "ignored_commands", None) == ["set_multichannel_group"] \
                and "declared unrecognized supported_commands" in reasons:
            reasons = [r for r in reasons if r != "declared unrecognized supported_commands"]
            tolerated += 1
        return reasons
    client_state_deviations._hassmic = True
    PlayerV1Role.client_state_deviations = client_state_deviations


_patch()
