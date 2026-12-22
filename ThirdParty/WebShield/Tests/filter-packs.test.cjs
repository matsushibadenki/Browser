const {test} = require("node:test");
const assert = require("node:assert/strict");
const {generateKeyPairSync, sign} = require("node:crypto");
const {harness, recordKey} = require("./background-harness.cjs");
require("../Extension/policy.js");
require("../Extension/filter-packs.js");

const sourceID = "test-publisher";
const keyPair = () => generateKeyPairSync("ec", {namedCurve: "prime256v1"});
const key = keyPair();
const publicKey = key.publicKey.export({type: "spki", format: "pem"});
const makePayload = (version, changes = {}) => ({
  format: 1, version, source: sourceID, ads: ["ads.example.test"], trackers: ["analytics.example.test"], ...changes
});
function release(payload, keyToUse = key) {
  const bytes = Buffer.from(JSON.stringify(payload));
  return JSON.stringify({
    payload: bytes.toString("base64url"),
    signature: sign("sha256", bytes, {key: keyToUse.privateKey, dsaEncoding: "ieee-p1363"}).toString("base64url")
  });
}

test("signed filter packs verify the publisher, signature, and domain-only schema", async () => {
  const filter = globalThis.ShieldFilterPacks;
  const registered = await filter.register(sourceID, publicKey);
  assert.match(registered.fingerprint, /^[0-9a-f]{64}$/);
  const accepted = await filter.verify(release(makePayload(1)), registered);
  assert.ok(filter.catalogue(accepted.payload).ads.includes("ads.example.test"));
  assert.ok(filter.catalogue(accepted.payload).trackers.includes("analytics.example.test"));
  assert.ok(filter.catalogue(accepted.payload).ads.includes("yads.c.yimg.jp"));
  await assert.rejects(filter.verify(release(makePayload(1, {source: "another-source"})), registered), /wrongSource/);
  await assert.rejects(filter.verify(release(makePayload(1), keyPair()), registered), /badSignature/);
  const tampered = JSON.parse(release(makePayload(1)));
  tampered.payload = Buffer.from(JSON.stringify(makePayload(2))).toString("base64url");
  await assert.rejects(filter.verify(JSON.stringify(tampered), registered), /badSignature/);
  await assert.rejects(filter.verify(release(makePayload(1, {ads: ["ads.example.test^"]})), registered), /invalidPack/);
  await assert.rejects(filter.verify(release(makePayload(1, {trackers: ["sub.ads.example.test"]})), registered), /invalidPack/);
  await assert.rejects(filter.register(sourceID, "-----BEGIN PUBLIC KEY-----\nAAAA\n-----END PUBLIC KEY-----"), /invalidKey/);
});

const trust = {kind: "filter", action: "trust", source: sourceID, publicKey};
const install = payload => ({kind: "filter", action: "install", release: release(payload)});
const read = {kind: "read"};

test("only newer signed packs install and rollback preserves the highest accepted version", async () => {
  const {send} = harness();
  assert.equal((await send(install(makePayload(1)))).code, "sourceRequired");
  await send(trust);
  assert.equal((await send(install(makePayload(1)))).value.filter.version, 1);
  assert.equal((await send(install(makePayload(2)))).value.filter.version, 2);
  const rolledBack = await send({kind: "filter", action: "rollback"});
  assert.equal(rolledBack.value.filter.version, 1);
  assert.equal(rolledBack.value.filter.highestVersion, 2);
  assert.equal((await send(install(makePayload(2)))).code, "oldRelease");
  assert.equal((await send(install(makePayload(3)))).value.filter.version, 3);
});

test("failed and interrupted updates preserve the last committed catalogue", async () => {
  const {send, shared} = harness();
  await send(trust);
  await send(install(makePayload(1)));
  const before = structuredClone(shared.rules);
  const newer = install(makePayload(2, {ads: ["new-ads.example.test"]}));
  shared.rejectUpdate = true;
  assert.equal((await send(newer)).code, "applyFailed");
  assert.deepEqual(shared.rules, before);
  shared.rejectSave = true;
  assert.equal((await send(newer)).code, "applyFailed");
  assert.deepEqual(shared.rules.toSorted((a, b) => a.id - b.id), before);
  assert.equal(shared.storage[recordKey].pending, undefined);
  assert.equal((await send(read)).value.filter.version, 1);

  const committed = structuredClone(shared.storage[recordKey]);
  await send(newer);
  shared.storage[recordKey] = {...committed, pending: true};
  const restarted = harness(shared);
  assert.equal((await restarted.send(read)).value.filter.version, 1);
  assert.equal(shared.storage[recordKey].pending, undefined);
  assert.deepEqual(shared.rules.toSorted((a, b) => a.id - b.id), before);
});

test("existing settings fit the original bundled list when Safari's rule limit is lower", async () => {
  const shared = {storage: {[recordKey]: {state: {...ShieldPolicy.initial(), profile: "standard"}}}, rules: []};
  const {send} = harness(shared, 70);
  let response = await send(read);
  assert.equal(response.value.ruleCount, 62);
  assert.equal(response.value.filter.reduced, true);
  await send(trust);
  assert.equal((await send(install(makePayload(1)))).code, "ruleLimit");
  response = await send({kind: "edit", action: "global", data: {profile: "lite"}});
  assert.equal(response.value.filter.reduced, false);
  assert.equal(response.value.ruleCount, 37);
});

test("navigation exceptions use exact source and destination hosts and preserve old backups", async () => {
  const {send} = harness();
  const before = (await send(read)).value.state;
  const data = {host: "example.com", confirmExternal: true, navigationAllows: ["login.example.com"]};
  assert.ok((await send({kind: "edit", action: "site", data})).ok);
  const pagePolicy = url => send({kind: "pagePolicy", url}, {frameId: 0, url});
  assert.deepEqual((await pagePolicy("https://example.com/path")).value.navigationAllows, ["login.example.com"]);
  assert.deepEqual((await pagePolicy("https://other.example.com/path")).value.navigationAllows, []);
  const invalid = await send({kind: "edit", action: "site", data: {...data, navigationAllows: ["*.example.com"]}});
  assert.equal(invalid.code, "invalid");
  assert.ok((await send({kind: "edit", action: "restore", data: {state: before}})).ok);
  assert.deepEqual((await pagePolicy("https://example.com/path")).value.navigationAllows, []);
});

const feedAddress = "https://updates.example.test/webshield.json";
const otherFeed = "https://other.example.test/webshield.json";
const updateAlarm = "webShieldFilterUpdate";
const day = 24 * 60 * 60 * 1000;
const configure = (url, automatic = false) => ({kind: "filter", action: "feed", url, automatic});
const checkFeed = {kind: "checkFilter"};

function response(url, body, options = {}) {
  const result = new Response(body, options);
  Object.defineProperty(result, "url", {value: url});
  return result;
}

async function until(operation, condition) {
  for (let retry = 0; retry < 40; retry++) {
    const value = await operation();
    if (condition(value)) return value;
    await new Promise(resolve => setTimeout(resolve, 10));
  }
  throw new Error("Timed out waiting for the extension");
}

test("manual HTTPS checks verify updates, keep failed checks, and never roll back on a server response", async () => {
  const {send, shared} = harness();
  await send(trust);
  assert.equal((await send(checkFeed)).code, "feedRequired");
  assert.equal((await send(configure("http://updates.example.test/config"))).code, "invalidFeed");
  assert.equal((await send(configure("https://credentials@updates.example.test/"))).code, "invalidFeed");
  assert.equal((await send(configure(`${feedAddress}#fragment`))).code, "invalidFeed");
  assert.equal((await send(configure("", true))).code, "invalidFeed");
  await send(configure(feedAddress));
  assert.equal(shared.alarms[updateAlarm], undefined);

  shared.fetch = async (url, options) => {
    assert.equal(url, feedAddress);
    assert.equal(options.credentials, "omit");
    assert.equal(options.redirect, "error");
    assert.equal(options.referrerPolicy, "no-referrer");
    return response(url, release(makePayload(2)));
  };
  assert.equal((await send(checkFeed)).value.filter.lastCheck.result, "feedApplied");
  assert.equal((await send(checkFeed)).value.filter.lastCheck.result, "feedCurrent");

  shared.fetch = async url => response(url, release(makePayload(1)));
  assert.equal((await send(checkFeed)).value.filter.lastCheck.result, "oldRelease");
  shared.fetch = async url => response(url, release(makePayload(3), keyPair()));
  assert.equal((await send(checkFeed)).value.filter.lastCheck.result, "badSignature");
  shared.fetch = async url => response(url, "unavailable", {status: 503});
  assert.equal((await send(checkFeed)).value.filter.lastCheck.result, "feedHttp");
  assert.equal((await send(read)).value.filter.version, 2);
});

test("the transport bounds streamed data and rejects redirected responses", async () => {
  const {shared, transport} = harness();
  shared.fetch = async () => response(otherFeed, "redirect target");
  await assert.rejects(transport.download(feedAddress), /feedNetwork/);
  shared.fetch = async url => response(url, new Uint8Array([0xff]));
  await assert.rejects(transport.download(feedAddress), /invalidPack/);
  shared.fetch = async url => response(url, new ReadableStream({
    start(controller) {
      controller.enqueue(new Uint8Array(83000));
      controller.enqueue(new Uint8Array(83000));
      controller.close();
    }
  }));
  await assert.rejects(transport.download(feedAddress), /invalidPack/);
  shared.fetch = async () => { throw new TypeError("Disconnected"); };
  await assert.rejects(transport.download(feedAddress), /feedNetwork/);
});

test("automatic checks are rearmed, follow the saved URL, and stop when disabled", async () => {
  const {send, shared, fire} = harness();
  shared.now = 1800000000000;
  await send(trust);
  await send(configure(feedAddress, true));
  assert.equal(shared.alarms[updateAlarm].scheduledTime, shared.now + 60000);
  let fetched = 0;
  shared.fetch = async url => {
    fetched++;
    assert.equal(url, feedAddress);
    return response(url, release(makePayload(1)));
  };
  shared.now += 60000;
  fire(updateAlarm);
  await until(() => send(read), reply => reply.value.filter.version === 1);
  assert.equal(fetched, 1);
  assert.equal(shared.alarms[updateAlarm].scheduledTime, shared.now + day);
  delete shared.alarms[updateAlarm];
  const restarted = harness(shared);
  await restarted.send(read);
  assert.equal(shared.alarms[updateAlarm].scheduledTime, shared.now + day);
  await restarted.send(configure(feedAddress, false));
  assert.equal(shared.alarms[updateAlarm], undefined);
  restarted.fire(updateAlarm);
  assert.equal(fetched, 1);
});

test("concurrent checks share a request and settings stay editable while a stale result is discarded", async () => {
  const {send, shared} = harness();
  await send(trust);
  await send(configure(feedAddress));
  let settle;
  let requested = 0;
  shared.fetch = url => {
    requested++;
    return new Promise(resolve => { settle = () => resolve(response(url, release(makePayload(5)))); });
  };
  const a = send(checkFeed);
  const b = send(checkFeed);
  await until(async () => requested, value => value === 1);
  const result = await send({kind: "edit", action: "global", data: {profile: "lite"}});
  assert.equal(result.value.state.profile, "lite");
  await send(configure(otherFeed));
  settle();
  assert.equal((await a).code, "feedChanged");
  assert.equal((await b).code, "feedChanged");
  assert.equal(requested, 1);
  assert.equal((await send(read)).value.filter.version, 0);
  assert.equal((await send(read)).value.filter.feed.url, otherFeed);
});

test("a corrupt active pack cannot make the management UI unusable after restart", async () => {
  const {send, shared} = harness();
  await send(trust);
  await send(install(makePayload(1)));
  await send(install(makePayload(2)));
  shared.storage[recordKey].filter.active = "corrupt";
  const restarted = harness(shared);
  const restored = (await restarted.send(read)).value.filter;
  assert.equal(restored.version, 1);
  assert.equal(restored.highestVersion, 2);
  assert.equal(restored.recovery, "recoveredPrevious");
  assert.equal((await restarted.send(install(makePayload(2)))).code, "oldRelease");

  shared.storage[recordKey].filter.active = "corrupt again";
  const bundled = (await harness(shared).send(read)).value.filter;
  assert.equal(bundled.version, 0);
  assert.equal(bundled.highestVersion, 2);
  assert.equal(bundled.recovery, "recoveredBundled");
});

test("signed domain lists cannot widen sensitive built-in endpoint scopes", () => {
  const catalogue = ShieldFilterPacks.catalogue({
    ads: ["facebook.com", "analytics.another.test"],
    trackers: ["facebook.net", "plausible.io", "tracking.plausible.io", "onetrust.io", "service.onetrust.io"]
  });
  assert.deepEqual(catalogue.ads.filter(host => !ShieldPolicy.destinations.ads.includes(host)), ["analytics.another.test"]);
  assert.deepEqual(catalogue.trackers, ShieldPolicy.destinations.trackers);
});
