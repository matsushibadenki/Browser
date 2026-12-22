#!/usr/bin/env python3
#
# Copyright (c) 2026-present, the Ladybird developers.
#
# SPDX-License-Identifier: BSD-2-Clause

import json
import runpy
import subprocess
import sys
import tempfile
import time
from pathlib import Path

helpers = runpy.run_path(str(Path(__file__).with_name("test-webdriver-delete-session.py")))


def check_language(profile, preference, locale, settings_title, video_decoding_heading, next_preference=None):
    process, port = helpers["launch_webdriver"](sys.argv[1], "--headless", "--profile-path", str(profile))
    session = None
    try:
        session = helpers["create_session"](port)

        def command(path, data):
            status, result, raw = helpers["request"](port, "POST", f"/session/{session}/{path}", data)
            assert status == 200, raw
            return result["value"]

        def script(source, *args):
            return command("execute/sync", {"script": source, "args": args})

        command("url", {"url": "about:settings#browsing"})
        deadline = time.monotonic() + 10
        while time.monotonic() < deadline:
            if script("return document.querySelector('#interface-language').value") == preference:
                break
            time.sleep(0.05)
        assert script(
            "return [document.documentElement.lang, document.title, navigator.language, "
            "document.querySelector('#interface-language').value]"
        ) == [locale, settings_title, "en-US", preference]

        if next_preference:
            script(
                "const select = document.querySelector('#interface-language'); select.value = arguments[0]; "
                "select.dispatchEvent(new Event('change'));",
                next_preference,
            )
            path = profile / "config/Settings.json"
            deadline = time.monotonic() + 10
            while time.monotonic() < deadline:
                if json.loads(path.read_text()).get("interfaceLanguage") == next_preference:
                    break
                time.sleep(0.05)
            saved = json.loads(path.read_text())
            assert saved["interfaceLanguage"] == next_preference
            assert saved["languages"] == ["en-US"]
            assert script("return document.documentElement.lang") == locale

        command("url", {"url": "about:support"})
        deadline = time.monotonic() + 10
        while time.monotonic() < deadline:
            headings = script("return [...document.querySelectorAll('#system .section-title')].map(el => el.textContent)")
            if headings:
                break
            time.sleep(0.05)
        assert video_decoding_heading in headings, headings
        assert script("return document.documentElement.lang") == locale
    finally:
        if session:
            helpers["request"](port, "DELETE", f"/session/{session}")
        process.terminate()
        try:
            process.wait(timeout=5)
        except subprocess.TimeoutExpired:
            process.kill()
            process.wait()


with tempfile.TemporaryDirectory() as directory:
    profile = Path(directory)
    (profile / "config").mkdir()
    (profile / "config/Settings.json").write_text(
        json.dumps({"interfaceLanguage": "../invalid", "languages": ["en-US"],
                    "backgroundNetworking": {"enabled": False}})
    )
    check_language(profile, "system", "en", "Settings", "Video decoding at 1080p", "ja")
    check_language(profile, "ja", "ja", "設定", "1080p 動画のデコード", "zh-CN")
    check_language(profile, "zh-CN", "zh-CN", "设置", "1080p 视频解码")
