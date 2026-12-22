import assert from "node:assert/strict";
import { test } from "node:test";
import { responseFilename } from "../extension/download-names.js";
import { displayName, mediaCandidate, mergeCandidates, passesMp4SizeRule, safeFilename } from "../extension/media.js";

test("uses the international filename and falls back when its encoding is invalid", () => {
  assert.equal(responseFilename("attachment; filename=sample.mp4; filename*=UTF-8''%E6%AF%94%E8%BC%83.mp4"), "比較.mp4");
  assert.equal(responseFilename("attachment; filename*=ISO-8859-1''vid%E9o.mp4"), "vidéo.mp4");
  assert.equal(responseFilename("attachment; filename*=UTF-8''%FF; filename=\"clip; 1.mp4\""), "clip; 1.mp4");
  assert.equal(responseFilename("attachment; filename*=UTF-8''path%2F..%2Fmovie.mp4"), "movie.mp4");
  assert.equal(responseFilename("attachment; filename=\"..\""), undefined);
  assert.equal(safeFilename(responseFilename("attachment; filename=\"CON.mp4\""), "mp4"), "_CON.mp4");
});

test("a server-supplied MP4 extension is subject to the fixed size rule", () => {
  const url = "https://example.test/get";
  const candidate = mediaCandidate(url, { mime: "application/octet-stream", bytes: 1_000_000, responseName: "movie.mp4" });
  assert.equal(candidate.ext, "mp4");
  assert.equal(passesMp4SizeRule(candidate), false);
  const [updated] = mergeCandidates([candidate], [
    mediaCandidate(url, { mime: "video/mp4", bytes: 1_000_001, playerSource: true })
  ]);
  assert.equal(passesMp4SizeRule(updated), true);
  assert.equal(displayName(updated, "Page title"), "movie.mp4");
  assert.equal(displayName(mediaCandidate(url, { mime: "video/mp4" }), "Page title"), "get");
  assert.equal(displayName(mediaCandidate("https://example.test/", { mime: "video/mp4" }), "Page title"), "Page title");
});

test("shows explicit MP4 sources when the server does not expose the size", () => {
  const url = "https://example.test/clip.mp4";
  assert.equal(passesMp4SizeRule(mediaCandidate(url, { source: "network" })), false);
  assert.equal(passesMp4SizeRule(mediaCandidate(url, { playerSource: true })), true);
  assert.equal(passesMp4SizeRule(mediaCandidate(url, { explicitDownload: true })), true);
  assert.equal(passesMp4SizeRule(mediaCandidate(url, { explicitDownload: true, bytes: 1_000_000 })), false);
});
