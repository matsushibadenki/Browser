#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-2-Clause

"""Compare dedicated worker startup through first reply in one local Ladybird session."""

import argparse
import http.server
import json
import runpy
import statistics
import tempfile
import threading

from pathlib import Path

HELPERS = runpy.run_path(str(Path(__file__).resolve().parents[1] / "Tests/LibWebView/test-webdriver-delete-session.py"))

# Confirm which realm ran the program. On an unmodified build the directive is just a string literal.
MEASURE = """
const [engine, iterations, done] = arguments;
const script = (engine === "jillclimb" ? '"use jillclimb";' : '"use libjs";') + `
    let sum = 0;
    for (let i = 1; i <= ${iterations}; ++i)
        sum += i;
    postMessage(typeof fetch + "/" + sum);
`;
const url = URL.createObjectURL(new Blob([script], {type: "text/javascript"}));
const start = performance.now();
const worker = new Worker(url);
function finish(reply) {
    const ms = performance.now() - start;
    worker.terminate();
    URL.revokeObjectURL(url);
    done({ms, reply});
}
worker.onmessage = event => finish(event.data);
worker.onerror = event => finish("error " + event.message);
"""


class Page(http.server.BaseHTTPRequestHandler):
    def do_GET(self):
        self.send_response(200)
        self.send_header("Content-Type", "text/html")
        self.end_headers()
        self.wfile.write(b"<!doctype html><title>Worker timing</title>")

    def log_message(self, *args):
        pass


def measure(port, url, runs):
    session = "/session/" + HELPERS["create_session"](port)

    def command(path, body):
        status, payload, response = HELPERS["request"](port, "POST", session + path, body)
        if status != 200:
            raise RuntimeError(response)
        return payload["value"]

    try:
        command("/url", {"url": url})
        for iterations in (0, 20_000):
            samples = {"LibJS": [], "jillclimb": []}
            for index in range(runs + 1):
                order = reversed(samples) if index % 2 else samples
                for engine in order:
                    result = command("/execute/async", {"script": MEASURE, "args": [engine, iterations]})
                    expected = "undefined" if engine == "jillclimb" else "function"
                    if result["reply"] != f"{expected}/{iterations * (iterations + 1) // 2}":
                        raise RuntimeError(f"{engine} returned {result['reply']!r}")
                    if index:  # Warm each engine once.
                        samples[engine].append(result["ms"])
            medians = {name: statistics.median(times) for name, times in samples.items()}
            print(json.dumps({"iterations": iterations, "median_ms": medians, "samples_ms": samples}))
    finally:
        HELPERS["request"](port, "DELETE", session)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("driver", type=Path)
    parser.add_argument("--runs", type=int, default=11)
    args = parser.parse_args()
    if args.runs < 1:
        parser.error("--runs must be positive")
    with HELPERS["LocalHTTPServer"](("127.0.0.1", 0), Page) as server, tempfile.TemporaryFile() as log:
        driver, port = HELPERS["launch_webdriver"](args.driver.resolve(), "--headless", output=log)
        threading.Thread(target=server.serve_forever, daemon=True).start()
        try:
            measure(port, f"http://127.0.0.1:{server.server_port}/", args.runs)
        finally:
            server.shutdown()
            driver.terminate()
            driver.wait(timeout=10)


if __name__ == "__main__":
    main()
