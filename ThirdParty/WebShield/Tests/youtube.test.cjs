const {test} = require("node:test");
const assert = require("node:assert/strict");
const {readFileSync} = require("node:fs");
const {join} = require("node:path");
const vm = require("node:vm");

const filter = readFileSync(join(__dirname, "../../../Base/res/ladybird/webShieldYouTube.js"), "utf8");
const origin = "https://www.youtube.com";

function load(context = {}) {
  const page = vm.createContext({location: {origin}, ...context});
  vm.runInContext(`
    globalThis.window = globalThis;
    globalThis.Response ??= class {
      constructor(url, data) { this.url = url; this.data = data; }
      async json() { return this.data; }
    };
    globalThis.XMLHttpRequest = class {
      static DONE = 4;
      constructor(url, type, data) {
        this.responseURL = url;
        this.responseType = type;
        this.readyState = XMLHttpRequest.DONE;
        this.data = data;
      }
      get response() { return this.data; }
    };
  `, page);
  vm.runInContext(filter, page);
  return page;
}

function searchHints({hostname = "www.youtube.com", pathname = "/results", saveData = false,
  sheet = {}, existing = [], nextPath = pathname} = {}) {
  const hints = [];
  let onReady;
  const primary = {
    href: "https://fonts.googleapis.com/css2?family=Roboto:wght@300;400",
    relList: {contains: rel => rel === "stylesheet"}, sheet, crossOrigin: null,
  };
  const document = {
    head: {
      querySelectorAll: () => [primary, ...existing.map(href => ({href, relList: {contains: () => false}}))],
      appendChild: link => hints.push(link),
    },
    addEventListener(name, fn, options) {
      assert.equal(name, "DOMContentLoaded");
      assert.equal(options.once, true);
      onReady = fn;
    },
    createElement(name) {
      assert.equal(name, "link");
      return {};
    },
  };
  const location = {hostname, pathname};
  load({document, location, navigator: {connection: {saveData}}});
  assert.equal(hints.length, 0);
  location.pathname = nextPath;
  onReady?.();
  return hints;
}

test("desktop search preloads only missing stylesheets at low priority", () => {
  const urls = ["Roboto:300italic,400italic,500italic,700italic", "Roboto+Mono:400"]
    .map(family => "https://fonts.googleapis.com/css?family=" + family);
  const expected = urls.map(href => ({href, rel: "preload", as: "style", fetchPriority: "low"}));
  assert.deepEqual(searchHints(), expected);
  assert.deepEqual(searchHints({existing: urls.slice(0, 1)}), expected.slice(1));
  assert.deepEqual(searchHints({existing: urls}), []);
});

test("skip speculative CSS on navigation, mobile, data saver and a failed initial sheet", () => {
  for (const options of [{pathname: "/watch"}, {nextPath: "/watch"}, {hostname: "m.youtube.com"},
    {saveData: true}, {sheet: null}])
    assert.deepEqual(searchHints(options), []);
});

function player() {
  return {
    videoDetails: {videoId: "example"},
    playabilityStatus: {status: "OK"},
    streamingData: {adaptiveFormats: [{url: "example", signatureCipher: "keep"}]},
    captions: {tracks: ["ja", "en"]},
    adPlacements: [{start: 0}, {start: 60000}],
    adSlots: [{type: "midroll"}],
    playerAds: [{type: "preroll"}],
  };
}

test("initial player loses ad schedules but keeps video and captions", () => {
  const page = load();
  const response = player();
  const {streamingData, captions} = response;
  page.ytInitialPlayerResponse = response;
  assert.equal(page.ytInitialPlayerResponse, response);
  assert.equal(response.streamingData, streamingData);
  assert.equal(response.captions, captions);
  for (const key of ["adPlacements", "adSlots", "playerAds"]) assert.ok(!(key in response));
});

test("new videos in the same document are filtered through parsed and fetched player responses", async () => {
  const page = load();
  page.input = JSON.stringify([{playerResponse: player()}]);
  assert.equal(vm.runInContext("JSON.parse(input)[0].playerResponse.adSlots", page), undefined);
  const result = await new page.Response(origin + "/youtubei/v1/player?x=1", player()).json();
  assert.ok(!("playerAds" in result));
  const other = await new page.Response("https://example.org/youtubei/v1/player", player()).json();
  assert.ok("adSlots" in other);
});

test("get_watch delivers filtered player data before the rest of the response arrives", {timeout: 3000}, async () => {
  const endpoint = origin + "/youtubei/v1/get_watch?test=1";
  const StreamResponse = class extends Response {};
  let controller;
  const upstream = new StreamResponse(new ReadableStream({
    start(streamController) { controller = streamController; },
  }), {headers: {"Content-Type": "application/json; charset=UTF-8"}});
  Object.defineProperty(upstream, "url", {value: endpoint});
  const parsedObjects = [];
  const page = load({
    Response: StreamResponse,
    location: {origin},
    JSON: {
      parse(text) {
        parsedObjects.push(text.length);
        return JSON.parse(text);
      },
      stringify: JSON.stringify,
    },
    Request, URL, TextEncoder, TextDecoder, Headers, TransformStream,
    fetch: async () => upstream,
  });

  const source = player();
  source.captions.name = '日本語 } "';
  source.adBreakHeartbeatParams = {enabled: true};
  const playerObject = JSON.stringify({playerResponse: source}).replace('"playerResponse"', '"player\u0052esponse"');
  const first = new TextEncoder().encode(playerObject);
  const split = first.indexOf(0xE6) + 1;
  controller.enqueue(Uint8Array.of(0x5B));
  controller.enqueue(first.slice(0, split));
  controller.enqueue(first.slice(split));

  const response = await page.fetch(endpoint);
  assert.equal(response.url, endpoint);
  const reader = response.body.getReader();
  assert.equal(new TextDecoder().decode((await reader.read()).value), "[");
  const {playerResponse} = JSON.parse(new TextDecoder().decode((await reader.read()).value));
  assert.deepEqual(playerResponse.streamingData, source.streamingData);
  assert.deepEqual(playerResponse.captions, source.captions);
  for (const field of ["adPlacements", "adSlots", "playerAds", "adBreakHeartbeatParams"])
    assert.ok(!(field in playerResponse));

  const tail = ', {"response":{"untouched":"' + "x".repeat(512 * 1024) + '"}}]';
  const continuation = new TextEncoder().encode(tail);
  controller.enqueue(continuation.slice(0, 1024));
  controller.enqueue(continuation.slice(1024));
  controller.close();
  const read = new TextDecoder();
  let trailing = "";
  for (;;) {
    const {value, done} = await reader.read();
    if (done) break;
    trailing += read.decode(value, {stream: true});
  }
  assert.equal(trailing + read.decode(), tail);
  assert.deepEqual(parsedObjects, [playerObject.length]);
});

test("XHR filters the cached native JSON response only for the player endpoint", () => {
  const {XMLHttpRequest} = load();
  const endpoint = origin + "/youtubei/v1/player";
  const data = player();
  const {streamingData, captions} = data;
  const xhr = new XMLHttpRequest(endpoint + "?key=test", "json", data);
  assert.equal(xhr.response, data);
  assert.equal(xhr.response.streamingData, streamingData);
  assert.equal(xhr.response.captions, captions);
  for (const key of ["adPlacements", "adSlots", "playerAds"]) assert.ok(!(key in xhr.response));

  for (const url of [endpoint + "/other", endpoint + "_other", "https://example.org/youtubei/v1/player"]) {
    const xhr = new XMLHttpRequest(url, "json", player());
    assert.ok("adSlots" in xhr.response);
  }
  const text = JSON.stringify(player());
  assert.equal(new XMLHttpRequest(endpoint, "text", text).response, text);
  assert.equal(new XMLHttpRequest(endpoint, "json", null).response, null);
});

test("errors, incomplete data, revivers and non-configurable fields are preserved", () => {
  const page = load();
  for (const response of [
    {...player(), playabilityStatus: {status: "LOGIN_REQUIRED"}},
    {...player(), streamingData: undefined},
    Object.freeze(player()),
  ]) {
    page.ytInitialPlayerResponse = response;
    assert.ok("adSlots" in page.ytInitialPlayerResponse);
  }
  page.input = JSON.stringify(player());
  assert.equal(vm.runInContext("JSON.parse(input, (key, value) => value).adSlots.length", page), 1);
  assert.throws(() => vm.runInContext("JSON.parse('{')", page), {name: "SyntaxError"});
});
