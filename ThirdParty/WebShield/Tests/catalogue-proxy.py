"""Serve the catalogue fixtures through a loopback-only HTTP proxy with no forwarding."""
from base64 import b64decode
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path
from urllib.parse import urlsplit
import json
import sys

FIXTURES = json.loads(Path(__file__).with_name("catalogue-fixtures.json").read_text())
SHOP_HOSTS = {"merchant-fixture.test", "other-fixture.test"}
HOSTS = set(FIXTURES["hosts"].values()) | SHOP_HOSTS
RESOURCES = {
    (FIXTURES["hosts"][host], urlsplit(path).path): (name, kind)
    for name, kind, host, path, _ in FIXTURES["resources"]
}
PIXEL = b64decode("iVBORw0KGgoAAAANSUhEUgAAAAEAAAABCAQAAAC1HAwCAAAAC0lEQVR42mP8/x8AAwMCAO+aCVkAAAAASUVORK5CYII=")


def page():
    items = [(name, kind, FIXTURES["hosts"][host], path) for name, kind, host, path, _ in FIXTURES["resources"]]
    return """<!doctype html><title>WebShield catalogue fixture</title>
    <h1>WebShield catalogue fixture</h1>
    <script>
    const resources = %s;
    const results = {};
    const frames = new Map();
    window.recordFixture = (name, loaded) => {
      if (Object.hasOwn(results, name)) return;
      results[name] = loaded;
      if (Object.keys(results).length === resources.length) window.fixtureResults = results;
    };
    addEventListener('message', event => {
      const test = frames.get(event.data);
      if (test && test.node.contentWindow === event.source && test.origin === event.origin) recordFixture(event.data, true);
    });
    document.addEventListener('DOMContentLoaded', () => {
      for (const [name, kind, host, path] of resources) {
        const origin = 'http://' + host;
        const url = origin + path;
        if (kind === 'post' || kind === 'get') {
          fetch(url, {method: kind.toUpperCase()})
            .then(response => recordFixture(name, response.ok), () => recordFixture(name, false));
          continue;
        }
        const node = document.createElement({script:'script', frame:'iframe', image:'img'}[kind]);
        if (kind === 'frame') frames.set(name, {node, origin});
        if (kind === 'image') node.onload = () => recordFixture(name, true);
        node.onerror = () => recordFixture(name, false);
        node.src = url;
        document.body.append(node);
      }
      setTimeout(() => {
        for (const [name] of resources) recordFixture(name, false);
      }, 2300);
    });
    </script>""" % json.dumps(items)


class Proxy(BaseHTTPRequestHandler):
    protocol_version = "HTTP/1.1"

    def do_CONNECT(self):
        host, _, port = self.path.partition(":")
        if host not in HOSTS or port != "80":
            self.reply(403, "text/plain", b"Fixture host only")
            return
        # The following request on this socket is still handled here.
        self.send_response_only(200, "Connection Established")
        self.end_headers()
        self.close_connection = False

    def reply(self, status, mime, body):
        self.send_response(status)
        self.send_header("Content-Type", mime)
        self.send_header("Content-Length", str(len(body)))
        self.send_header("Cache-Control", "no-store")
        self.send_header("Access-Control-Allow-Origin", "*")
        self.send_header("Connection", "close")
        self.end_headers()
        self.wfile.write(body)
        self.close_connection = True

    def do_GET(self):
        target = urlsplit(self.path)
        host = target.hostname or self.headers.get("Host", "").split(":")[0]
        if host in SHOP_HOSTS and target.path == "/suite":
            self.reply(200, "text/html", page().encode())
            return
        resource = RESOURCES.get((host, target.path))
        if resource is None:
            self.reply(404, "text/plain", b"Unknown fixture")
            return
        name, kind = resource
        if kind == "script":
            self.reply(200, "application/javascript", f"recordFixture({json.dumps(name)}, true);".encode())
        elif kind == "frame":
            content = f"<!doctype html><script>parent.postMessage({json.dumps(name)}, '*');</script>"
            self.reply(200, "text/html", content.encode())
        elif kind == "image":
            self.reply(200, "image/png", PIXEL)
        else:
            self.reply(200, "application/json", b'{"fixture":true}')

    do_POST = do_GET


if __name__ == "__main__":
    server = ThreadingHTTPServer(("127.0.0.1", 0), Proxy)
    Path(sys.argv[1]).write_text(str(server.server_port))
    server.serve_forever()
