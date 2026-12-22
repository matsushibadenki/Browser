#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-2-Clause

"""Run an unmodified local Speedometer 3.1 checkout on macOS, using fresh profiles."""

import argparse
import functools
import http.server
import json
import math
import os
import platform
import plistlib
import runpy
import statistics
import sys
import tempfile
import threading
import time
from contextlib import contextmanager
from pathlib import Path
from urllib.parse import urlencode

from selenium import webdriver
from selenium.webdriver.common.options import ArgOptions

ROOT = Path(__file__).resolve().parents[1]
HELPERS = runpy.run_path(str(ROOT / "Tests/LibWebView/test-webdriver-delete-session.py"))
BROWSERS = ("ladybird", "safari", "chrome", "brave", "firefox")
APPLICATION_NAMES = {"safari": "Safari", "chrome": "Google Chrome", "brave": "Brave Browser", "firefox": "Firefox"}
EXPECTED_SUITES = 20


class PageServer(http.server.SimpleHTTPRequestHandler):
    def log_message(self, *args):
        pass


class LocalServer(HELPERS["LocalHTTPServer"]):
    def handle_error(self, request, client_address):
        # A browser can close its connections when the session ends.
        if not isinstance(sys.exc_info()[1], (BrokenPipeError, ConnectionResetError)):
            super().handle_error(request, client_address)


class LadybirdOptions(ArgOptions):
    KEY = "ladybird"

    @property
    def default_capabilities(self):
        return {}


@contextmanager
def launch(browser, ladybird_driver):
    if browser == "ladybird":
        # Request the same graphical mode as Safari and the other desktop browsers.
        with tempfile.TemporaryFile() as log:
            process, port = HELPERS["launch_webdriver"](
                ladybird_driver, output=log, gpu_painting=True
            )
            try:
                with webdriver.Remote(f"http://127.0.0.1:{port}", options=LadybirdOptions()) as driver:
                    yield driver
            finally:
                process.terminate()
                process.wait(timeout=10)
    elif browser == "safari":
        with webdriver.Safari() as driver:
            yield driver
    elif browser == "firefox":
        options = webdriver.FirefoxOptions()
        options.binary_location = "/Applications/Firefox.app/Contents/MacOS/firefox"
        options.add_argument("-no-remote")
        with webdriver.Firefox(options=options) as driver:
            yield driver
    else:
        options = webdriver.ChromeOptions()
        options.add_argument("--no-first-run")
        options.add_argument("--no-default-browser-check")
        if browser == "brave":
            options.binary_location = "/Applications/Brave Browser.app/Contents/MacOS/Brave Browser"
        with webdriver.Chrome(options=options) as driver:
            yield driver


def measure(driver, url, iterations, timeout, suites=()):
    driver.set_page_load_timeout(timeout)
    driver.set_window_rect(x=0, y=0, width=1200, height=900)
    query = {"iterationCount": iterations}
    if suites:
        query["suites"] = ",".join(suites)
    driver.get(f"{url}?{urlencode(query)}")
    viewport = driver.execute_script("return [innerWidth, innerHeight, devicePixelRatio]")
    if viewport[0] < 850 or viewport[1] < 650:
        raise RuntimeError(f"viewport {viewport} is below Speedometer's 850 × 650 recommendation")
    target = "#home .start-tests-button"
    driver.find_element("css selector", target).click()
    deadline = time.monotonic() + timeout
    status = {}
    while time.monotonic() < deadline:
        status = driver.execute_script("""
            const client = globalThis.benchmarkClient;
            return {
                mode: document.documentElement.getAttribute("data-visible-section"),
                progress: document.getElementById("info-progress")?.textContent,
                workload: document.getElementById("info-label")?.textContent,
                state: document.getElementById("summary")?.className,
                finished: client?._hasResults && !client?._isRunning,
                suites: client?.suitesCount,
                scores: client?.metrics?.Score?.values
            };
        """)
        if status["finished"] and status["state"] == "valid":
            scores = status["scores"]
            if not scores or len(scores) != iterations or any(not math.isfinite(score) or score <= 0 for score in scores):
                raise RuntimeError(f"invalid score series {scores}")
            expected_suites = len(suites) if suites else EXPECTED_SUITES
            if status["suites"] != expected_suites:
                raise RuntimeError(f"expected {expected_suites} suites, measured {status['suites']}")
            workload_means = driver.execute_script("""
                return Object.fromEntries(Object.values(benchmarkClient.metrics)
                    .filter(metric => !metric.parent && metric.children.length && !metric.name.startsWith("Iteration-"))
                    .map(metric => [metric.name, metric.mean]));
            """)
            if suites and set(workload_means) != set(suites):
                raise RuntimeError(f"unexpected workloads {list(workload_means)}")
            return {
                "score": statistics.mean(scores),
                "scores": scores,
                "suites": status["suites"],
                "viewport": viewport,
                "workload_mean_ms": workload_means,
            }
        if status["finished"] and status["state"] == "invalid":
            raise RuntimeError(f"Speedometer reported an invalid result. Last status {status}")
        time.sleep(0.5)
    raise TimeoutError(f"Speedometer did not finish. Last status {status}")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("speedometer", type=Path)
    parser.add_argument("--browsers", nargs="+", choices=BROWSERS, default=BROWSERS)
    parser.add_argument("--suites", nargs="+", default=[])
    parser.add_argument("--ladybird-driver", type=Path, default=ROOT / "Build/release/bin/Browser.app/Contents/MacOS/ladybird-driver")
    parser.add_argument("--iterations", type=int, default=10)
    parser.add_argument("--runs", type=int, default=1)
    parser.add_argument("--timeout", type=float, default=600)
    args = parser.parse_args()
    os.environ.setdefault("SE_AVOID_STATS", "true")
    if min(args.iterations, args.runs, args.timeout) <= 0:
        parser.error("iterations, runs and timeout must be positive")
    if not (args.speedometer / "resources/main.mjs").is_file():
        parser.error("expected a local Speedometer 3.1 source directory")

    failure = False
    handler = functools.partial(PageServer, directory=args.speedometer.resolve())
    with LocalServer(("127.0.0.1", 0), handler) as server:
        threading.Thread(target=server.serve_forever, daemon=True).start()
        url = f"http://127.0.0.1:{server.server_port}/"
        try:
            for run in range(args.runs):
                order = reversed(args.browsers) if run % 2 else args.browsers
                for browser in order:
                    row = {"browser": browser, "run": run + 1, "iterations": args.iterations, "macos": platform.mac_ver()[0]}
                    try:
                        if browser in APPLICATION_NAMES:
                            app = APPLICATION_NAMES[browser]
                            with Path(f"/Applications/{app}.app/Contents/Info.plist").open("rb") as metadata:
                                row["app_version"] = plistlib.load(metadata)["CFBundleShortVersionString"]
                        with launch(browser, args.ladybird_driver.resolve()) as driver:
                            row["browser_version"] = driver.capabilities.get("browserVersion")
                            row.update(measure(driver, url, args.iterations, args.timeout, args.suites))
                    except Exception as error:
                        failure = True
                        row["error"] = str(error).split("\nStacktrace:")[0]
                    print(json.dumps(row), flush=True)
        finally:
            server.shutdown()
    return int(failure)


if __name__ == "__main__":
    raise SystemExit(main())
