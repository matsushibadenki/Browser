#!/usr/bin/env python3
#
# Copyright (c) 2026-present, the Ladybird developers.
#
# SPDX-License-Identifier: BSD-2-Clause

"""Check TLS group negotiation over HTTP/3 with a local Caddy server."""

import argparse
import http.server
import importlib
import json
import os
import ssl
import subprocess
import tempfile
import threading
import time

from contextlib import contextmanager
from pathlib import Path

webdriver = importlib.import_module("test-webdriver-delete-session")


def stop(process):
    if process.poll() is None:
        process.terminate()
        try:
            process.wait(timeout=5)
        except subprocess.TimeoutExpired:
            process.kill()
            process.wait(timeout=5)


@contextmanager
def caddy_server(caddy, directory, certificate, key, group):
    port = webdriver.unused_port()
    config = directory / "Caddyfile"
    config.write_text(
        f"""
{{
    admin off
    auto_https off
    grace_period 1s
}}
https://localhost:{port} {{
    bind 127.0.0.1
    tls {certificate} {key} {{
        protocols tls1.3
        curves {group}
    }}
    header Cache-Control "no-store"
    respond "{group} {{http.request.proto}}"
}}
"""
    )
    with tempfile.TemporaryFile() as log:
        process = subprocess.Popen(
            [caddy, "run", "--config", config, "--adapter", "caddyfile"],
            env=dict(os.environ, XDG_CONFIG_HOME=str(directory), XDG_DATA_HOME=str(directory)),
            stdin=subprocess.DEVNULL,
            stdout=log,
            stderr=subprocess.STDOUT,
        )
        try:
            deadline = time.monotonic() + 10
            while True:
                output = os.pread(log.fileno(), 65536, 0)
                if b"serving initial configuration" in output:
                    break
                if process.poll() is not None or time.monotonic() >= deadline:
                    raise RuntimeError("Caddy failed to start")
                time.sleep(0.05)
            yield port
        except Exception:
            log.seek(0)
            print(log.read().decode(errors="replace"))
            raise
        finally:
            stop(process)


@contextmanager
def bootstrap_server(certificate, key, quic_port):
    class BootstrapHandler(http.server.BaseHTTPRequestHandler):
        protocol_version = "HTTP/1.1"

        def do_GET(self):
            body = b"bootstrap HTTP/1.1"
            self.send_response(200)
            self.send_header("Alt-Svc", f'h3=":{quic_port}"; ma=60')
            self.send_header("Connection", "close")
            self.send_header("Cache-Control", "no-store")
            self.send_header("Content-Length", str(len(body)))
            self.end_headers()
            self.wfile.write(body)

        def log_message(self, *_):
            pass

    with webdriver.LocalHTTPServer(("127.0.0.1", 0), BootstrapHandler) as server:
        tls = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
        tls.load_cert_chain(certificate, key)
        server.socket = tls.wrap_socket(server.socket, server_side=True)
        thread = threading.Thread(target=server.serve_forever, daemon=True)
        thread.start()
        try:
            yield f"https://localhost:{server.server_port}"
        finally:
            server.shutdown()
            thread.join(timeout=5)


def verify_page(port, session, url, expected):
    status, _, response = webdriver.request(port, "POST", session + "/url", {"url": url})
    assert status == 200, response
    status, result, response = webdriver.request(
        port,
        "POST",
        session + "/execute/sync",
        {"script": "return document.body.innerText.trim()", "args": []},
    )
    assert status == 200 and result["value"] == expected, (expected, response)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("webdriver", type=Path)
    parser.add_argument("--caddy", default="caddy", help="Caddy binary with x25519mlkem768 support")
    parser.add_argument("--openssl", default="openssl", help="OpenSSL 3.x command line tool")
    args = parser.parse_args()

    with tempfile.TemporaryDirectory(prefix="browser-http3-") as tmp, tempfile.TemporaryFile() as log:
        directory = Path(tmp)
        certificate = directory / "certificate.pem"
        key = directory / "key.pem"
        subprocess.run(
            [
                args.openssl,
                "req",
                "-x509",
                "-newkey",
                "ec",
                "-pkeyopt",
                "ec_paramgen_curve:P-256",
                "-noenc",
                "-days",
                "1",
                "-subj",
                "/CN=localhost",
                "-addext",
                "subjectAltName=DNS:localhost",
                "-keyout",
                key,
                "-out",
                certificate,
            ],
            check=True,
            capture_output=True,
            timeout=10,
        )
        profile = directory / "profile"
        config = profile / "config"
        config.mkdir(parents=True)
        (config / "Settings.json").write_text(
            json.dumps(
                {
                    "firstRunComplete": True,
                    "backgroundNetworking": {"enabled": False},
                }
            )
        )
        driver, port = webdriver.launch_webdriver(
            str(args.webdriver.resolve()),
            "--headless",
            "--profile-path",
            str(profile),
            "--certificate",
            str(certificate),
            output=log,
            stderr=subprocess.STDOUT,
        )
        try:
            status, result, response = webdriver.request(
                port,
                "POST",
                "/session",
                {"capabilities": {"alwaysMatch": {"ladybird:headless": True}}},
            )
            assert status == 200, response
            session = "/session/" + result["value"]["sessionId"]
            try:
                for group in ("x25519mlkem768", "x25519"):
                    with caddy_server(args.caddy, directory, certificate, key, group) as quic_port:
                        with bootstrap_server(certificate, key, quic_port) as origin:
                            verify_page(port, session, origin + "/bootstrap", "bootstrap HTTP/1.1")
                            verify_page(port, session, origin + "/quic", f"{group} HTTP/3.0")
                    print(f"HTTP/3 over TLS 1.3 with {group.upper()}: passed")
            finally:
                webdriver.request(port, "DELETE", session)
        finally:
            stop(driver)


if __name__ == "__main__":
    main()
