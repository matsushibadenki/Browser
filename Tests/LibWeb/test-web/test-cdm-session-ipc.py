#!/usr/bin/env python3
#
# Copyright (c) 2026-present, the Ladybird developers.
#
# SPDX-License-Identifier: BSD-2-Clause

"""Run the EME IPC regression with a test build provisioned with CdmSessionFixture."""

import argparse
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("test_web", type=Path)
    parser.add_argument("--results-dir", required=True, type=Path)
    parser.add_argument("--filter", default="*")
    parser.add_argument("--repeat", default=1, type=int)
    args = parser.parse_args()
    source = Path(__file__).resolve().parents[1]

    with tempfile.TemporaryDirectory(prefix="test-web-cdm-session-") as temporary:
        root = Path(temporary).resolve()
        for directory in ("Accessibility", "Layout", "Text", "Ref", "Screenshot"):
            for kind in ("input", "expected"):
                (root / directory / kind).mkdir(parents=True)
        (root / "Crash").mkdir()
        (root / "TestConfig.ini").write_text("")
        for file in ("Fixtures/http-test-server.py", "test-web/results-index.html"):
            (root / file).parent.mkdir()
            shutil.copyfile(source / file, root / file)
        (root / "Text/input/wpt-import").mkdir()
        shutil.copyfile(source / "Text/input/include.js", root / "Text/input/include.js")
        for test in ("cdm-session-ipc", "cdm-protected-media"):
            shutil.copyfile(source / f"Fixtures/{test}.html", root / f"Text/input/{test}.html")
            shutil.copyfile(source / f"Fixtures/{test}.txt", root / f"Text/expected/{test}.txt")
        (root / "Assets").mkdir()
        for asset in (
            "eme-cenc-synthetic-audio.mp4",
            "eme-cenc-synthetic-video.mp4",
            "eme-cbcs-fragment-audio.mp4",
            "eme-cbcs-fragment-video.mp4",
        ):
            shutil.copyfile(source / "Assets" / asset, root / "Assets" / asset)

        wpt = source / "Text/input/wpt-import"
        env = os.environ.copy()
        env["PYTHONPATH"] = os.pathsep.join((str(wpt), str(wpt / "_wpttools")))
        return subprocess.run(
            [
                str(args.test_web.resolve()),
                "--test-path",
                str(root),
                "--tuple-file-origins",
                "-v",
                "-v",
                "--test-concurrency",
                "1",
                "--python-executable",
                sys.executable,
                "--results-dir",
                str(args.results_dir.resolve()),
                "--filter",
                args.filter,
                "--repeat",
                str(args.repeat),
            ],
            env=env,
            timeout=90 + 60 * args.repeat,
        ).returncode


if __name__ == "__main__":
    sys.exit(main())
