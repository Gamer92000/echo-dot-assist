"""Echo Local: Echos running hassmic set up from Home Assistant in one go (setup.py, ks.py) and their settings pages
in its sidebar panel (panel.py, frontend/panel.js)"""
DOMAIN = "echo_local"
CONF_KEY = "key"                        # this integration's X25519 private key, approved on the Echo
CONF_NODE = "node"
CONF_PUB = "pub"                        # the Echo's own key (web.c state/web_key's public half), pinned at approval
CONF_MAC = "mac"
PANEL_PATH = "echo-local"               # the sidebar panel (frontend/panel.js): /echo-local
PANEL_URL = "/echo_local/panel.js"
CALL_CARD_URL = "/echo_local/echo-local-call-card.js"     # Drop In from a dashboard (call.py)
