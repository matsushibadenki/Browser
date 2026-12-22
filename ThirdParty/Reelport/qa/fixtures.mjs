import { spawnSync } from "node:child_process";
import { once } from "node:events";
import { mkdtemp, readFile, rm } from "node:fs/promises";
import { createServer } from "node:http";
import { tmpdir } from "node:os";
import { join } from "node:path";
import { pathToFileURL } from "node:url";

const page = `<!doctype html>
<meta charset="utf-8">
<title>Reelport QA</title>
<h1>Reelport QA</h1>
<video src="/main.mp4" controls muted loop playsinline width="480"></video>
<ul>
  <li><a href="/main.mp4" download>MP4</a></li>
  <li><a href="/alias.mp4" download>Same MP4 via redirect</a></li>
  <li><a href="/tiny.mp4" download>MP4 smaller than 1 MB</a></li>
  <li><a href="/interrupted.mp4" download>Interrupted MP4</a></li>
  <li><a href="/stream.m3u8">HLS VOD</a></li>
  <li><a href="/split-fmp4.m3u8">HLS with separate fMP4 audio</a></li>
  <li><a href="/split-mpegts.m3u8">HLS with separate MPEG-TS audio</a></li>
  <li><a href="/missing.m3u8">HLS HTTP 404</a></li>
  <li><a href="/encrypted.m3u8">HLS with encryption tag</a></li>
</ul>
<a href="/response-name">MP4 with server-provided name</a>`;

function ffmpeg(directory, args) {
  const result = spawnSync("ffmpeg", ["-hide_banner", "-loglevel", "error", ...args], {
    cwd: directory, stdio: "inherit"
  });
  if (result.error) throw result.error;
  if (result.status !== 0) throw new Error("FFmpeg could not generate the comparison videos.");
}

function splitMaster(format) {
  const tracks = [
    ['Japanese', 'ja', 'YES', 'ja'],
    ['English', 'en', 'NO', 'en'],
    ['Missing test audio', 'zh', 'NO', 'missing'],
    ['Live test audio', 'en', 'NO', 'live']
  ];
  return [
    "#EXTM3U", "#EXT-X-VERSION:7",
    ...tracks.map(([name, language, defaultTrack, file]) =>
      '#EXT-X-MEDIA:TYPE=AUDIO,GROUP-ID="sound",NAME="' + name + '",LANGUAGE="' + language +
      '",DEFAULT=' + defaultTrack + ',AUTOSELECT=YES,URI="split-' + file + '-' + format + '.m3u8"'),
    '#EXT-X-STREAM-INF:BANDWIDTH=2200000,RESOLUTION=640x360,AUDIO="sound"',
    'split-video-' + format + '.m3u8',
    '#EXT-X-STREAM-INF:BANDWIDTH=1500000,RESOLUTION=640x360,AUDIO="sound"',
    'split-video-' + format + '.m3u8?variant=low',
    ""
  ].join("\n");
}

function splitFixtures(directory, format) {
  for (const [track, input, offset, length] of [
    ["video", ["-i", "main.mp4", "-map", "0:v:0", "-c", "copy"], "40", "2"],
    ["ja", ["-i", "main.mp4", "-map", "0:a:0", "-c", "copy"], "700", "3"],
    ["en", ["-f", "lavfi", "-i", "sine=frequency=880:sample_rate=48000", "-t", "8", "-c:a", "aac"], "900", "3"]
  ]) {
    const name = "split-" + track + "-" + format;
    ffmpeg(directory, [...input, "-hls_time", length, "-start_number", offset, "-hls_playlist_type", "vod",
      "-hls_segment_type", format, "-hls_fmp4_init_filename", name + "-init.mp4", name + ".m3u8"]);
  }
}

export async function createFixtures() {
  const directory = await mkdtemp(join(tmpdir(), "reelport-fixtures-"));
  let server;
  const close = async () => {
    server?.close();
    server?.closeAllConnections();
    await rm(directory, { recursive: true, force: true });
  };
  try {
    ffmpeg(directory, [
      "-f", "lavfi", "-i", "testsrc2=size=640x360:rate=30",
      "-f", "lavfi", "-i", "sine=frequency=440:sample_rate=48000",
      "-t", "8", "-c:v", "libx264", "-pix_fmt", "yuv420p", "-g", "60", "-sc_threshold", "0",
      "-b:v", "2M", "-minrate", "2M", "-maxrate", "2M", "-bufsize", "4M", "-x264-params", "nal-hrd=cbr",
      "-threads", "2", "-c:a", "aac", "-movflags", "+faststart", "main.mp4"
    ]);
    ffmpeg(directory, ["-i", "main.mp4", "-t", "0.4", "-c", "copy", "tiny.mp4"]);
    ffmpeg(directory, ["-i", "main.mp4", "-c", "copy", "-hls_time", "2", "-hls_playlist_type", "vod", "stream.m3u8"]);
    splitFixtures(directory, "fmp4");
    splitFixtures(directory, "mpegts");
    const main = await readFile(join(directory, "main.mp4"));
    const tiny = await readFile(join(directory, "tiny.mp4"));
    if (main.length <= 1_000_000 || tiny.length > 1_000_000) throw new Error("Unexpected MP4 fixture sizes.");
    const header = "attachment; filename=sample.mp4; filename*=UTF-8''%E6%AF%94%E8%BC%83%E7%94%A8.mp4";
    const types = { mp4: "video/mp4", m4s: "video/iso.segment", ts: "video/mp2t", m3u8: "application/vnd.apple.mpegurl" };
    server = createServer(async (request, response) => {
      const { pathname } = new URL(request.url, "http://localhost");
      response.setHeader("Cache-Control", "no-store");
      if (pathname === "/") {
        response.writeHead(200, { "Content-Type": "text/html; charset=utf-8" }).end(page);
        return;
      }
      if (pathname === "/alias.mp4") {
        response.writeHead(302, { Location: "/main.mp4" }).end();
        return;
      }
      const name = pathname.slice(1);
      let body;
      try {
        if (name === "encrypted.m3u8") {
          body = Buffer.from('#EXTM3U\n#EXT-X-TARGETDURATION:2\n#EXT-X-KEY:METHOD=AES-128,URI="key"\n#EXTINF:2,\nstream0.ts\n#EXT-X-ENDLIST\n');
        } else if (name === "response-name" || name === "interrupted.mp4") {
          body = main;
        } else if (/^split-(?:fmp4|mpegts)\.m3u8$/.test(name)) {
          body = Buffer.from(splitMaster(name.slice(6, -5)));
        } else if (/^split-live-(?:fmp4|mpegts)\.m3u8$/.test(name)) {
          const playlist = await readFile(join(directory, name.replace("-live-", "-ja-")), "utf8");
          body = Buffer.from(playlist.replace(/#EXT-X-(?:ENDLIST|PLAYLIST-TYPE:VOD)\n/g, ""));
        } else if (/^split-(?:video|ja|en)-(?:fmp4|mpegts)(?:\.m3u8|-init\.mp4|\d+\.(?:m4s|ts))$/.test(name)) {
          body = await readFile(join(directory, name));
        } else if (/^(?:main\.mp4|tiny\.mp4|stream(?:\.m3u8|\d+\.ts))$/.test(name)) {
          body = await readFile(join(directory, name));
        }
      } catch {
        // A missing fixture returns the same HTTP status as an unknown path.
      }
      if (!body) {
        response.writeHead(404).end();
        return;
      }
      const headers = { "Content-Type": types[name.split(".").pop()] || "application/octet-stream",
        "Accept-Ranges": "bytes" };
      if (name === "response-name") headers["Content-Disposition"] = header;
      if (name === "interrupted.mp4" && request.method === "GET") {
        response.writeHead(200, { ...headers, "Content-Length": body.length });
        response.write(body.subarray(0, 16384));
        setTimeout(() => response.destroy(), 1200);
        return;
      }
      const range = /^bytes=(\d+)-(\d*)$/.exec(request.headers.range || "");
      if (range && Number(range[1]) < body.length) {
        const start = Number(range[1]);
        const end = Math.min(range[2] ? Number(range[2]) : body.length - 1, body.length - 1);
        if (end >= start) {
          response.writeHead(206, { ...headers, "Content-Range": "bytes " + start + "-" + end + "/" + body.length,
            "Content-Length": end - start + 1 }).end(body.subarray(start, end + 1));
          return;
        }
      }
      response.writeHead(200, { ...headers, "Content-Length": body.length }).end(body);
    });
    server.listen(0, "127.0.0.1");
    await once(server, "listening");
    return { url: "http://127.0.0.1:" + server.address().port + "/", directory, close };
  } catch (error) {
    await close();
    throw error;
  }
}

if (process.argv[1] && import.meta.url === pathToFileURL(process.argv[1]).href) {
  const fixtures = await createFixtures();
  console.log(fixtures.url);
  console.log("Fixture files: " + fixtures.directory);
  for (const signal of ["SIGINT", "SIGTERM"]) {
    process.once(signal, () => fixtures.close().catch(console.error));
  }
}
