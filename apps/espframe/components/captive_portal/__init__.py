"""espframe's own Wi-Fi setup page for the hotspot (COM-950).

Overrides ESPHome 2026.6.4's captive_portal component; see README.md. The page
is index.html, gzipped into the firmware here at build time.
"""

import gzip
import html
from pathlib import Path

import esphome.codegen as cg
from esphome.components import socket, web_server_base
from esphome.components.web_server_base import CONF_WEB_SERVER_BASE_ID
import esphome.config_validation as cv
from esphome.const import CONF_AP, CONF_ID
from esphome.core import coroutine_with_priority
from esphome.coroutine import CoroPriority
import esphome.final_validate as fv

AUTO_LOAD = ["web_server_base", "ota.web_server", "socket"]
DEPENDENCIES = ["wifi"]
CODEOWNERS = ["@esphome/core"]

CONF_DEVICE_LABEL = "device_label"
CONF_SETUP_SCREEN_TEXT = "setup_screen_text"

PAGE_PATH = Path(__file__).parent / "index.html"

captive_portal_ns = cg.esphome_ns.namespace("captive_portal")
CaptivePortal = captive_portal_ns.class_("CaptivePortal", cg.Component)

CONFIG_SCHEMA = cv.All(
    cv.Schema(
        {
            cv.GenerateID(): cv.declare_id(CaptivePortal),
            cv.GenerateID(CONF_WEB_SERVER_BASE_ID): cv.use_id(
                web_server_base.WebServerBase
            ),
            # What the page calls the device: "Now look at the <device_label>".
            cv.Optional(CONF_DEVICE_LABEL, default="device"): cv.All(
                cv.string_strict, cv.Length(min=1)
            ),
            # The heading the device's own screen shows while it isn't on Wi-Fi.
            cv.Optional(CONF_SETUP_SCREEN_TEXT, default="Wi-Fi setup"): cv.All(
                cv.string_strict, cv.Length(min=1)
            ),
        }
    ).extend(cv.COMPONENT_SCHEMA),
    cv.only_on_esp32,
)


def _final_validate(config):
    if CONF_AP not in fv.full_config.get().get("wifi", {}):
        raise cv.Invalid("captive_portal needs an `ap:` in the wifi configuration")
    # Same counts as upstream: a DNS server, plus phones' sign-in probes and the page.
    socket.consume_sockets(3, "captive_portal")(config)
    socket.consume_sockets(1, "captive_portal", socket.SocketType.UDP)(config)
    return config


FINAL_VALIDATE_SCHEMA = _final_validate


def render_page(device_label: str, setup_screen_text: str) -> bytes:
    page = PAGE_PATH.read_text(encoding="utf-8")
    for name, value in (("device", device_label), ("screen", setup_screen_text)):
        page = page.replace("{{" + name + "}}", html.escape(value))
    # mtime=0 keeps the firmware identical from one build to the next.
    return gzip.compress(page.encode("utf-8"), mtime=0)


@coroutine_with_priority(CoroPriority.CAPTIVE_PORTAL)
async def to_code(config):
    page = render_page(config[CONF_DEVICE_LABEL], config[CONF_SETUP_SCREEN_TEXT])
    data = ", ".join(str(byte) for byte in page)
    cg.add_global(
        cg.RawExpression(
            f"constexpr uint8_t ESPFRAME_WIFI_PAGE[{len(page)}] PROGMEM = {{{data}}}"
        )
    )

    paren = await cg.get_variable(config[CONF_WEB_SERVER_BASE_ID])
    var = cg.new_Pvariable(config[CONF_ID], paren)
    await cg.register_component(var, config)
    cg.add(
        var.set_page(
            cg.RawExpression("ESPFRAME_WIFI_PAGE"),
            cg.RawExpression("sizeof(ESPFRAME_WIFI_PAGE)"),
        )
    )
    cg.add_define("USE_CAPTIVE_PORTAL")
