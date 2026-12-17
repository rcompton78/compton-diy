#!/usr/bin/env python3
"""Tests for beta_rollout.py against a stub ESPHome web_server and Pages site."""

import json
import os
import tempfile
import threading
import unittest
import urllib.parse
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer

import beta_rollout as br

MANIFEST = "espframe/manifest-guition-esp32-p4-jc8012p4a1-v3.json"


class Stub:
    """One server playing both Pages (/beta/...) and an espframe's web_server."""

    def __init__(self, running, published):
        self.running = running            # Firmware: Version
        self.published = published        # version Pages serves
        self.manifest_url = "https://example.invalid/stable.json"
        self.latest = ""                  # Firmware: Update's latest_version
        self.reboot_polls = 0             # GETs that fail while "rebooting"
        self.posts = []

    def handle(self, method, path):
        parsed = urllib.parse.urlsplit(path)
        parts = [urllib.parse.unquote(p) for p in parsed.path.strip("/").split("/")]
        query = dict(urllib.parse.parse_qsl(parsed.query))
        if parts[0] == "beta":
            return 200, {"name": "espframe", "version": self.published}
        if self.reboot_polls:
            self.reboot_polls -= 1
            return 503, None
        if method == "POST":
            self.posts.append(tuple(parts))
        match (method, *parts):
            case ("GET", "text_sensor", br.VERSION_SENSOR):
                return 200, {"state": self.running, "value": self.running}
            case ("GET", "text", br.MANIFEST_URL_TEXT):
                return 200, {"state": self.manifest_url, "value": self.manifest_url}
            case ("POST", "text", br.MANIFEST_URL_TEXT, "set"):
                self.manifest_url = query["value"]
                return 200, None
            case ("POST", "button", br.CHECK_BUTTON, "press"):
                self.latest = self.published
                return 200, None
            case ("GET", "update", br.UPDATE_ENTITY):
                return 200, {"state": "UPDATE AVAILABLE", "value": self.latest}
            case ("POST", "update", br.UPDATE_ENTITY, "install"):
                self.running = self.latest
                self.reboot_polls = 2
                return 200, None
        return 404, None


def serve(stub):
    class Handler(BaseHTTPRequestHandler):
        def _reply(self, method):
            status, body = stub.handle(method, self.path)
            data = json.dumps(body).encode() if body is not None else b""
            self.send_response(status)
            self.send_header("Content-Length", str(len(data)))
            self.end_headers()
            self.wfile.write(data)

        def do_GET(self):
            self._reply("GET")

        def do_POST(self):
            self._reply("POST")

        def log_message(self, *args):
            pass

    server = ThreadingHTTPServer(("127.0.0.1", 0), Handler)
    threading.Thread(target=server.serve_forever, daemon=True).start()
    return server


class RolloutTest(unittest.TestCase):
    def run_rollout(self, stub, devices=None, expected="2026.12.17-beta.3"):
        server = serve(stub)
        self.addCleanup(server.shutdown)
        host = f"127.0.0.1:{server.server_port}"
        tmp = tempfile.mkdtemp()
        os.makedirs(os.path.join(tmp, "espframe"))
        with open(os.path.join(tmp, MANIFEST), "w") as f:
            json.dump({"version": expected}, f)
        summary = os.path.join(tmp, "summary.md")
        if devices is None:
            devices = [{"name": "test frame", "host": host, "manifest": MANIFEST}]
        rc = br.main([
            "--devices", json.dumps(devices), "--pages-url", f"http://{host}/",
            "--dist", tmp, "--summary", summary,
            "--pages-timeout", "2", "--install-timeout", "2", "--poll", "0",
        ])
        with open(summary) as f:
            return rc, f.read(), host

    def test_installs_beta_and_points_device_at_beta_manifest(self):
        stub = Stub(running="2026.12.10-170", published="2026.12.17-beta.3")
        rc, summary, host = self.run_rollout(stub)
        self.assertEqual(rc, 0)
        self.assertEqual(stub.running, "2026.12.17-beta.3")
        self.assertEqual(stub.manifest_url, f"http://{host}/beta/{MANIFEST}")
        self.assertIn(("update", br.UPDATE_ENTITY, "install"), stub.posts)
        self.assertIn("✅ installed", summary)
        self.assertNotIn(host, summary)

    def test_device_already_on_version_is_not_reinstalled(self):
        # A project the branch didn't change keeps its stable version on beta.
        stub = Stub(running="2026.12.10-170", published="2026.12.10-170")
        rc, summary, _ = self.run_rollout(stub, expected="2026.12.10-170")
        self.assertEqual(rc, 0)
        self.assertNotIn(("update", br.UPDATE_ENTITY, "install"), stub.posts)
        self.assertIn("✅ up to date", summary)

    def test_fails_when_pages_never_serves_the_new_version(self):
        stub = Stub(running="2026.12.10-170", published="2026.12.16-beta.2")
        rc, summary, _ = self.run_rollout(stub)
        self.assertEqual(rc, 1)
        self.assertIn("❌ timed out", summary)
        self.assertEqual(stub.posts, [])

    def test_fails_when_build_has_no_such_manifest(self):
        stub = Stub(running="x", published="x")
        rc, summary, _ = self.run_rollout(
            stub, devices=[{"host": "h.invalid", "manifest": "espframe/manifest-nope.json"}])
        self.assertEqual(rc, 1)
        self.assertIn("device 1", summary)
        self.assertNotIn("h.invalid", summary)

    def test_no_devices_is_a_no_op(self):
        self.assertEqual(br.main(["--devices", "", "--pages-url", "http://x/", "--versions", "{}"]), 0)

    def test_dump_versions_lists_every_manifest(self):
        tmp = tempfile.mkdtemp()
        os.makedirs(os.path.join(tmp, "espframe"))
        os.makedirs(os.path.join(tmp, "espframe-stand"))  # a print-file dir, no manifest
        for name, version in (("manifest.json", "1"), ("manifest-v3.json", "2")):
            with open(os.path.join(tmp, "espframe", name), "w") as f:
                json.dump({"version": version}, f)
        with open(os.path.join(tmp, "index.html"), "w") as f:
            f.write("<html>")
        self.assertEqual(br.expected_versions(tmp),
                         {"espframe/manifest-v3.json": "2", "espframe/manifest.json": "1"})

    def test_bad_entry_does_not_echo_host(self):
        with self.assertRaises(br.RolloutError) as cm:
            br.parse_devices('[{"host": "secret.lan"}]')
        self.assertNotIn("secret.lan", str(cm.exception))

    def test_entity_url_quotes_names(self):
        self.assertEqual(
            br.entity_url("frame.local", "text", "Firmware: Manifest URL", "set", {"value": "https://a/b c"}),
            "http://frame.local/text/Firmware%3A%20Manifest%20URL/set?value=https%3A%2F%2Fa%2Fb+c")


if __name__ == "__main__":
    unittest.main()
