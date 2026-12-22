from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
import socket
from threading import Thread

PORT = 18796


class SiteFixtures(BaseHTTPRequestHandler):
    def do_GET(self):
        scripts = {
            "/ads.js": "window.adResourceLoaded = true;",
            "/account.js": "window.accountReady = true;",
            "/checkout.js": "window.checkoutReady = true;",
        }
        path = self.path.split("?", 1)[0]
        if path in scripts:
            mime, body = "application/javascript", scripts[path]
        elif path == "/embed":
            mime = "text/html; charset=utf-8"
            body = """<!doctype html><title>Delivery options</title>
              <p>Delivery options loaded</p><script>parent.postMessage('delivery-ready', '*');</script>"""
        else:
            mime = "text/html; charset=utf-8"
            body = f"""<!doctype html><title>Checkout fixture</title><h1>Checkout fixture</h1>
              <div class="adsbygoogle" id="ad-slot">Ad placeholder</div>
              <script src="/account.js"></script><script src="/checkout.js"></script>
              <script src="http://127.0.0.1:{PORT}/ads.js"></script>
              <script>
                window.addEventListener('message', event => {{
                  const child = document.querySelector('#delivery');
                  if (event.origin === 'http://[::1]:{PORT}' && event.source === child?.contentWindow &&
                      event.data === 'delivery-ready') window.deliveryReady = true;
                }});
              </script>
              <iframe id="delivery" title="Delivery options" src="http://[::1]:{PORT}/embed" height="52"></iframe>
              <p><a id="account" href="http://127.0.0.1:{PORT}/login">Account sign-in</a></p>
              <p><a id="external" href="http://news.localhost:{PORT}/news">Different subdomain</a></p>
              <p><a id="newtab" target="_blank" href="http://news.localhost:{PORT}/newtab">Other domain in new tab</a></p>
              <p><a id="internal" href="/internal">Same host</a></p>
              <form action="/internal-form">
                <button id="checkout" formaction="http://127.0.0.1:{PORT}/payment">Continue to payment</button>
              </form>"""
        self.send_response(200)
        self.send_header("Content-Type", mime)
        self.send_header("Cache-Control", "no-store")
        self.end_headers()
        self.wfile.write(body.encode())


class IPv6SiteFixtures(ThreadingHTTPServer):
    address_family = socket.AF_INET6

    def server_bind(self):
        self.socket.setsockopt(socket.IPPROTO_IPV6, socket.IPV6_V6ONLY, 1)
        super().server_bind()


if __name__ == "__main__":
    ipv6 = IPv6SiteFixtures(("::1", PORT), SiteFixtures)
    Thread(target=ipv6.serve_forever, daemon=True).start()
    ThreadingHTTPServer(("127.0.0.1", PORT), SiteFixtures).serve_forever()
