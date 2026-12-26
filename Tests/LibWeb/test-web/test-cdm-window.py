#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-2-Clause
"""Run the synthetic CDM in a visible, temporary macOS Browser window."""

import argparse
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
import os
from pathlib import Path
import re
import subprocess
import threading

source = Path(__file__).resolve().parents[1]
done = threading.Event()
events = []


class Fixture(BaseHTTPRequestHandler):
    def log_message(self, *_args):
        pass

    def do_GET(self):
        port = self.server.server_port
        html = {
            "/isolate": f"""<style>body{{margin:0}}iframe{{position:absolute;left:63px;top:98px;width:375px;height:260px;border:0}}</style>
                            <iframe src="http://localhost:{port}/?isolated" allow="encrypted-media"></iframe>
                            <script>
                            const frame = document.querySelector("iframe");
                            addEventListener("message", event => {{
                                if (event.source !== frame.contentWindow || event.origin !== "http://localhost:{port}")
                                    return;
                                if (event.data === "move") frame.style.left = "103px";
                                if (event.data === "restore") frame.style.left = "63px";
                            }});
                            </script>""",
            "/compositor": f"""<style>
                body{{margin:0}}
                #viewport{{position:absolute;left:48px;top:72px;width:255px;height:195px;overflow:clip}}
                iframe{{position:absolute;left:15px;top:26px;width:375px;height:260px;border:0;
                    clip-path:ellipse(115px 84px at 144px 104px)}}
                button{{position:absolute;left:143px;top:180px;width:72px;height:36px;
                    z-index:1;opacity:.625;color:white;background:#176075;border:0}}
                </style>
                <div id="viewport"><iframe src="http://localhost:{port}/?composited" allow="encrypted-media"></iframe></div>
                <button>Parent</button>
                <script>
                const frame = document.querySelector("iframe");
                const button = document.querySelector("button");
                button.animate([{{opacity: .625}}, {{opacity: .65}}], {{duration: 60000, iterations: Infinity}});
                addEventListener("message", event => {{
                    if (event.source !== frame.contentWindow || event.origin !== "http://localhost:{port}")
                        return;
                    if (event.data === "move") frame.style.left = "55px";
                    if (event.data === "restore") {{
                        frame.style.left = "15px";
                        const rect = frame.getBoundingClientRect();
                        if (!(Number(getComputedStyle(button).opacity) > .6 && Number(getComputedStyle(button).opacity) < .7) ||
                            document.elementFromPoint(rect.left + 2, rect.top + 2) === frame ||
                            document.elementFromPoint(180, 195) !== button ||
                            document.elementFromPoint(rect.left + 247, rect.top + 104) === frame)
                            return;
                        frame.contentWindow.postMessage("parent-clip-tested", event.origin);
                    }}
                }});
                </script>""",
            "/outer": """<style>body{margin:0}div{position:absolute;left:22px;top:40px;width:450px;height:350px;overflow:clip}
                        iframe{position:absolute;left:8px;top:15px;width:520px;height:420px;border:5px solid}</style>
                        <div><iframe src="/middle"></iframe></div>""",
            "/middle": """<style>body{margin:0}iframe{position:absolute;left:25px;top:35px;width:375px;height:260px;border:3px solid}</style>
                         <iframe src="/"></iframe>""",
        }.get(self.path)
        if html is not None:
            self.send_response(200)
            self.send_header("Content-Type", "text/html")
            self.end_headers()
            self.wfile.write(html.encode())
            return
        files = {
            "/": (source / "Fixtures/cdm-window.html", "text/html"),
            "/video": (source / "Assets/eme-cenc-synthetic-video.mp4", "video/mp4"),
            "/audio": (source / "Assets/eme-cenc-synthetic-audio.mp4", "audio/mp4"),
        }
        path = self.path.split("?", 1)[0]
        if path not in files:
            self.send_error(404)
            return
        filename, content_type = files[path]
        data = filename.read_bytes()
        self.send_response(200)
        self.send_header("Content-Type", content_type)
        self.send_header("Content-Length", str(len(data)))
        self.end_headers()
        self.wfile.write(data)

    def do_POST(self):
        if self.path != "/event":
            self.send_error(404)
            return
        event = self.rfile.read(min(int(self.headers["Content-Length"]), 512)).decode()
        print(event, flush=True)
        events.append(event)
        command = {"tab": b"t", "click": b"f", "play-control": b"p", "site-play-control": b"m"}.get(event)
        if command:
            self.server.controls.write(command)
            self.server.controls.flush()
        self.send_response(204)
        self.end_headers()
        if event == "closed" or event.startswith("Error:"):
            done.set()


def verify_timing(trace):
    # The helper reads each renderer's timebase separately. An equal pair of
    # stopped clocks must never count as successful synchronized playback.
    phases = []
    for line in trace.splitlines():
        change = re.search(r"CDM window: playback=(true|false) seek_us=(-?\d+)", line)
        if change:
            state = change[1] == "true", int(change[2])
            if not phases and state == (False, -1):
                continue
            # Detaching the source can pause the already paused clock again.
            if phases and state == phases[-1][0] == (False, -1):
                continue
            phases.append((state, []))
        tick = re.search(r"CDM window: audio_us=(-?\d+) video_us=(-?\d+) visible=true rendering=true rate=(\d+) effective=(\d+)$", line)
        if tick and phases:
            (playing, _), ticks = phases[-1]
            if int(tick[3]) == int(tick[4]) == int(playing):
                ticks.append((int(tick[1]), int(tick[2])))

    states = [state for state, _ in phases]
    expected = [(True, -1), (False, -1), (False, 1250000), (True, -1), (False, -1)]
    if "control-played" in events:
        expected.extend([(True, -1), (False, -1)])
    assert states == expected, states
    for (playing, target), ticks in phases[:4]:
        assert len(ticks) >= 4, (playing, target, ticks)
        for stream in zip(*ticks):
            if playing:
                assert all(a <= b for a, b in zip(stream, stream[1:])), stream
                assert 400000 <= stream[-1] - stream[0] <= 1100000, stream
            else:
                assert max(stream) - min(stream) <= 1000, stream
                if target >= 0:
                    assert abs(stream[-1] - target) <= 1000, stream
    play, pause, seek, resume, _ = [ticks for _, ticks in phases[:5]]
    assert play[0][0] < 250000 and 500000 <= pause[-1][0] <= 1100000
    assert 1250000 <= resume[0][0] < 1500000
    errors = [abs(a - v) for _, ticks in phases for a, v in ticks]
    assert max(errors) <= 10000, max(errors)
    metrics = [tuple(map(int, sample)) for sample in re.findall(
        r"CDM window: frames=(\d+) dropped=(\d+) corrupted=(\d+)", trace)]
    # AVFoundation can return nil metrics on some macOS versions.
    if metrics:
        assert all(total > dropped and corrupted == 0 for total, dropped, corrupted in metrics), metrics
        print(f"video metrics (frames, dropped, corrupted)={metrics}")
    print(f"ticks={len(errors)} max_delta_us={max(errors)} paused_us={pause[-1][0]} "
          f"seek_us={seek[-1][0]} resumed_us={resume[-1][0]}")


def verify_layout(trace):
    # Compare independent DOM measurements to native widget clipping and layer bounds.
    pattern = (r"CDM overlay: rect=(-?\d+),(-?\d+),(\d+),(\d+) clip=(\d+),(\d+),(\d+),(\d+) "
               r"viewport=(\d+),(\d+) fullscreen=(true|false)")
    restored = [92, 136, 384, 216]
    expected_rects = {
        "initial": [54, 98, 320, 180], "resize": restored, "scroll": [92, 56, 384, 216],
        "clip": [92, -64, 384, 216], "outside": [92, -374, 384, 216], "return": restored,
        "active": restored, "restored": restored, "visible": restored,
    }
    offset = 0
    for event in events:
        if event == "tab":
            offset = trace.index("CDM overlay: inactive tab hidden", offset)
        if "," not in event:
            continue
        name, *coordinates = event.split(",")
        x, y, w, h = map(int, coordinates)
        if name in expected_rects:
            assert [x, y, w, h] == expected_rects[name], event
        if name in ("outside", "invisible"):
            expected = "0,0,0,0" if name == "invisible" else ",".join(coordinates)
            offset = trace.index("CDM overlay: hidden rect=" + expected, offset)
            continue
        for match in re.compile(pattern).finditer(trace, offset):
            *rect, vw, vh = map(int, match.groups()[:-1])
            if rect[:4] != [x, y, w, h] or (match[11] == "true") != (name == "fullscreen"):
                continue
            if name == "fullscreen":
                assert [x, y, w, h] == [0, 0, vw, vh], (name, rect, vw, vh)
            assert rect[4:] == [max(0, x), max(0, y), min(vw, x + w) - max(0, x),
                                min(vh, y + h) - max(0, y)], (event, rect)
            if name in ("resize", "scroll", "clip"):
                latest = trace[:match.start()].rsplit("CDM window: playback=", 1)[-1]
                assert latest.startswith("true"), f"{name} occurred outside active playback"
            offset = match.end()
            break
        else:
            raise AssertionError(f"Missing native geometry for {event}")


def verify_nested_layout(trace):
    # Independent coordinates from the two frame contents start at (35,60) and
    # (63,98). Outer clipping ends at x=472; the regular inner frame ends at y=358.
    states = [
        ("nested-visible", (89, 129, 220, 135), (89, 129, 220, 135)),
        ("ancestor-clip", (89, 129, 220, 135), (89, 129, 139, 102)),
        ("iframe-clip", (284, 129, 220, 135), (284, 129, 188, 135)),
        ("iframe-outside", (514, 129, 220, 135), None),
        ("nested-scroll", (89, 101, 220, 135), (89, 101, 220, 135)),
    ]
    offset = 0
    for name, image, clip in states:
        assert any(event.startswith(name + ",") for event in events), events
        image_coords = ",".join(map(str, image))
        match = (f"rect={image_coords} clip={','.join(map(str, clip))}"
                 if clip else f"hidden rect={image_coords}")
        offset = trace.index(match, offset) + len(match)
    for match in re.finditer(r"controls in front=(\d+),(\d+),(\d+),(\d+)", trace[offset:]):
        x, y, w, h = map(int, match.groups())
        if x <= 109 < x + w and y + h <= 264 and h >= 23:
            break
    else:
        raise AssertionError("Visible native play control was not excluded from video")
    button = trace.index("CDM overlay: play button is outside the video mask", offset)
    assert "control-played" in events
    # Hiding the controls restores the whole video region.
    restored = re.search(
        r"rect=89,129,220,135 clip=89,129,220,135[^\n]*\n(?![^\n]*controls in front=)",
        trace[button:],
    )
    assert restored, "Removing controls did not restore the video region"
    print("Nested iframe geometry, clipping and native play control verified")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("browser", type=Path)
    group = parser.add_mutually_exclusive_group()
    group.add_argument("--nested", action="store_true")
    group.add_argument("--isolated", action="store_true")
    group.add_argument("--composited", action="store_true")
    parser.add_argument("--log", required=True, type=Path)
    args = parser.parse_args()
    args.log.parent.mkdir(parents=True, exist_ok=True)
    with ThreadingHTTPServer(("127.0.0.1", 0), Fixture) as server:
        threading.Thread(target=server.serve_forever, daemon=True).start()
        env = {**os.environ, "LADYBIRD_TEST_CDM_WINDOW": "1", "LADYBIRD_TEST_CDM_CONTROLS": "1"}
        if args.isolated:
            env["LADYBIRD_TEST_CDM_MASK"] = "1"
        if args.composited:
            env["LADYBIRD_TEST_CDM_COMPOSITOR"] = "1"
        page = "compositor" if args.composited else "isolate" if args.isolated else "outer" if args.nested else ""
        with args.log.open("w") as log:
            process = subprocess.Popen(
                [args.browser.resolve(), "--temporary-profile", "--test-mode",
                 f"http://127.0.0.1:{server.server_port}/{page}"],
                env=env,
                stdin=subprocess.PIPE, stdout=log, stderr=subprocess.STDOUT,
            )
            server.controls = process.stdin
            try:
                for _ in range(165):
                    if done.wait(0.2) or process.poll() is not None:
                        break
            finally:
                process.terminate()
                try:
                    process.wait(timeout=5)
                except subprocess.TimeoutExpired:
                    process.kill()
                    process.wait()
                server.shutdown()
    expected = [
        "licensed", "queued", "initial", "resize", "pause", "seek", "resume", "scroll", "clip",
        "outside", "return", "tab", "active", "click", "fullscreen", "restored", "invisible", "visible", "closed",
    ]
    if args.nested:
        expected = expected[:9] + ["nested-visible", "ancestor-clip", "iframe-clip", "iframe-outside", "nested-scroll",
                                    "controls-shown", "play-control", "control-played", "controls-hidden", "closed"]
    if args.isolated:
        expected = expected[:9] + ["remote-parent-move", "shaped-control", "site-play-control", "control-played", "closed"]
    if args.composited:
        expected = expected[:9] + ["remote-parent-move", "shaped-control", "parent-clip-tested",
                                  "control-played", "closed"]
    assert [e.split(",")[0] for e in events] == expected, events
    trace = args.log.read_text(errors="replace")
    if not args.composited:
        assert "attached video to visible browser view" in trace
    assert "bound default audio device and remote display layer" in trace
    assert trace.count("flushed AVFoundation queues (audio=true, video=true)") >= 2
    verify_timing(trace)
    if args.isolated:
        assert "CDM fixture: mapped isolated iframe to owning view" in trace
        moved = trace.index("rect=129,129,220,135 clip=174,131,130,130")
        restored = trace.index("rect=89,129,220,135 clip=134,131,130,130", moved)
        assert "CDM overlay: path clips corner and leaves site play button in front" in trace[restored:]
        print("Isolated iframe, circular clip and site play button verified")
    elif args.composited:
        assert "CDM fixture: registered compositor video for isolated iframe" in trace
        masks_with_overlays = re.findall(
            r"CDM compositor: (video|iframe) curve=true ancestor_clip=(true|false) overlays=\[([^\]]+)\]", trace
        )
        alphas = [
            (kind, ancestor_clip, float(opacity))
            for kind, ancestor_clip, overlays in masks_with_overlays
            for opacity in overlays.split(", ")
        ]
        assert any(kind == "video" and .5 <= opacity < .55
                   for kind, _, opacity in alphas), "Missing curved video clip or translucent child control"
        assert any(kind == "iframe" and clipped == "true" and .625 <= opacity < .67
                   for kind, clipped, opacity in alphas), "Missing parent curve, overflow clip, or translucent control"
        assert "attached video to visible browser view" not in trace
        print("Isolated protected iframe, native curves and child and parent translucent controls verified")
    else:
        (verify_nested_layout if args.nested else verify_layout)(trace)


if __name__ == "__main__":
    main()
