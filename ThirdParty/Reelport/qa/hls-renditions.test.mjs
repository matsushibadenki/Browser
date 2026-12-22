import assert from "node:assert/strict";
import { test } from "node:test";
import { sourceEntries, sourceManifest } from "../extension/hls-analysis.js";
import { parsePlaylist, preferredAudioTrack, readVariant, segmentCount } from "../extension/hls.js";

const base = "https://media.example.test/master.m3u8";
const master = [
  "#EXTM3U",
  '#EXT-X-MEDIA:TYPE=AUDIO,GROUP-ID="audio",NAME="English",LANGUAGE="en",AUTOSELECT=YES,URI="en/index.m3u8"',
  '#EXT-X-MEDIA:TYPE=AUDIO,GROUP-ID="audio",NAME="日本語",LANGUAGE="ja",DEFAULT=YES,URI="ja/index.m3u8"',
  '#EXT-X-MEDIA:TYPE=AUDIO,GROUP-ID="audio",NAME="Embedded"',
  '#EXT-X-STREAM-INF:BANDWIDTH=500000,AUDIO="audio"',
  "video/index.m3u8"
].join("\n");

function media(url, sequence, ended = true, continuity = 0) {
  return parsePlaylist([
    "#EXTM3U",
    "#EXT-X-TARGETDURATION:4",
    "#EXT-X-MEDIA-SEQUENCE:" + sequence,
    "#EXT-X-DISCONTINUITY-SEQUENCE:" + continuity,
    '#EXT-X-MAP:URI="init.mp4"',
    "#EXTINF:4,",
    "part.m4s",
    ended ? "#EXT-X-ENDLIST" : ""
  ].join("\n"), url);
}

test("keeps the default and alternate languages and can use embedded audio", async () => {
  const [variant] = parsePlaylist(master, base).variants;
  const preferred = preferredAudioTrack(variant);
  assert.equal(preferred.url, "https://media.example.test/ja/index.m3u8");
  assert.equal(preferredAudioTrack(variant, { name: "English", language: "en" }).url,
    "https://media.example.test/en/index.m3u8");
  const embedded = preferredAudioTrack(variant, { name: "Embedded" });
  assert.equal(embedded.url, null);
  const video = media(variant.url, 40);
  const result = await readVariant(variant, embedded, async url => {
    assert.equal(url, variant.url);
    return video;
  });
  assert.equal(result, video);
});

test("combines sources by track even when segment numbering differs", async () => {
  const [variant] = parsePlaylist(master, base).variants;
  const audio = preferredAudioTrack(variant);
  const load = async url => media(url, url === variant.url ? 40 : 700);
  const result = await readVariant(variant, audio, load);
  assert.equal(segmentCount(result), 2);
  const entries = sourceEntries(result);
  assert.deepEqual(entries.map(entry => entry.track), ["video", "video", "audio", "audio"]);
  assert.match(sourceManifest(entries), /^url\trange\tbytes\ttrack\n/);
  assert.match(sourceManifest(sourceEntries(await load(variant.url))), /^url\trange\tbytes\n/);
});

test("reports a live or incompatible timeline for separate audio", async () => {
  const [variant] = parsePlaylist(master, base).variants;
  const audio = preferredAudioTrack(variant);
  const load = async url => media(url, 5, url === variant.url);
  await assert.rejects(readVariant(variant, audio, load), { message: "hlsSeparateAudioLive" });
  await assert.rejects(readVariant(variant, audio, async url => media(url, 5, true, url === audio.url ? 1 : 0)),
    { message: "hlsSeparateAudioTiming" });
});
