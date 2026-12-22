const {test} = require("node:test");
const assert = require("node:assert/strict");
const {harness} = require("./background-harness.cjs");
require("../Extension/policy.js");
require("../Extension/repairs.js");

const Policy = globalThis.ShieldPolicy;
const Repairs = globalThis.ShieldRepairs;
const key = "https://example.com/dashboard";
const otherPage = "https://example.com/checkout";
const read = {kind: "read"};
const edit = (action, data = {}) => ({kind: "edit", action, data});
const select = (id, page = key, tab = 3) => edit("repair", {id, key: page, tab});
const undo = (id, page = key, tab = 3) => edit("undoRepair", {id, key: page, tab});
const rule = (site = "", action = "block") => ({
  site, action, domain: "cdn.example.net", type: "script"
});
function profile() {
  const app = harness();
  app.shared.tabs = {3: {id: 3, url: key, incognito: false}, 4: {id: 4, url: "https://example.net", incognito: false}};
  return app;
}

test("repair previews list effective local changes and skip a rule already allowed on the current site", () => {
  const state = Policy.initial();
  state.profile = "off";
  state.rules = [
    {...rule(), id: "global-block"},
    {...rule("example.com", "allow"), id: "site-allow"}
  ];
  assert.deepEqual(Repairs.candidates(state, new URL(key)), []);
  const options = Repairs.candidates(state, new URL("https://example.net"));
  assert.deepEqual(options, [{id: "rule:global-block", kind: "rule", host: "example.net",
    domain: "cdn.example.net", type: "script"}]);
  state.profile = "strict";
  state.pages[key] = {paused: false, cosmetic: false, hidden: []};
  assert.deepEqual(Repairs.candidates(state, new URL(key)).map(item => item.id), ["scripts", "ads", "trackers"]);
  const before = structuredClone(state);
  Repairs.candidates(state, new URL(key));
  assert.deepEqual(state, before);
});

test("a site repair persists across restart, preserves other settings and restores inherited values", async () => {
  const {send, shared} = profile();
  assert.equal((await send(edit("global", {profile: "strict"}))).ok, true);
  const changed = (await send(select("scripts"))).value;
  assert.deepEqual(changed.state.sites["example.com"].controls, {scripts: false});
  const {send: restarted} = harness(shared);
  const persisted = (await restarted(read)).value;
  assert.equal(persisted.repairUndo.id, changed.repairUndo.id);

  const unrelated = await restarted(edit("site", {host: "example.com", feature: "ads", value: false}));
  assert.equal(unrelated.value.repairUndo.id, persisted.repairUndo.id);
  shared.tabs[3].url = otherPage;
  const restored = (await restarted(undo(persisted.repairUndo.id, otherPage))).value;
  assert.equal(restored.repairUndo, null);
  assert.deepEqual(restored.state.sites["example.com"].controls, {ads: false});
  assert.equal(Policy.resolve(restored.state, "example.com").controls.scripts, true);
});

test("a page repair restores only that page and leaves later hidden elements in place", async () => {
  const {send, shared} = profile();
  const repaired = (await send(select("cosmetic"))).value;
  assert.equal(repaired.state.pages[key].cosmetic, false);
  assert.equal(repaired.state.pages[otherPage], undefined);
  await send(edit("selector", {key, selector: "#widget"}));
  shared.tabs[3].url = otherPage;
  assert.equal((await send(undo(repaired.repairUndo.id, otherPage))).code, "undoUnavailable");
  shared.tabs[3].url = key;
  const restored = (await send(undo(repaired.repairUndo.id))).value;
  assert.equal(restored.state.pages[key].cosmetic, null);
  assert.deepEqual(restored.state.pages[key].hidden, ["#widget"]);
});

test("network repair adds a site and resource specific allow rule without removing the global block", async () => {
  const {send} = profile();
  const original = (await send(edit("rule", rule()))).value.state.rules[0];
  const repaired = (await send(select(`rule:${original.id}`))).value;
  assert.deepEqual(repaired.state.rules[0], original);
  const allow = repaired.state.rules[1];
  assert.equal(allow.site, "example.com");
  assert.equal(allow.domain, original.domain);
  assert.equal(allow.type, original.type);
  assert.equal(allow.action, "allow");
  assert.equal((await send(undo(repaired.repairUndo.id, "https://example.net/", 4))).code, "undoUnavailable");
  assert.deepEqual((await send(undo(repaired.repairUndo.id))).value.state.rules, [original]);
});

test("undoing a repair restores the id and type of an existing site rule", async () => {
  const {send} = profile();
  const original = (await send(edit("rule", rule("example.com")))).value.state.rules[0];
  const repaired = (await send(select(`rule:${original.id}`))).value;
  assert.deepEqual(repaired.state.rules, [{...original, action: "allow"}]);
  assert.deepEqual((await send(undo(repaired.repairUndo.id))).value.state.rules, [original]);
});

test("a newer edit to the affected setting invalidates undo and a changed tab cannot apply a stale preview", async () => {
  const {send, shared} = profile();
  await send(edit("global", {profile: "strict"}));
  shared.tabs[3].url = otherPage;
  assert.equal((await send(select("scripts"))).code, "repairChanged");
  assert.equal((await send(read)).value.repairUndo, null);

  shared.tabs[3].url = key;
  const repaired = (await send(select("scripts"))).value;
  const changed = (await send(edit("site", {host: "example.com", feature: "scripts", value: true}))).value;
  assert.equal(changed.repairUndo, null);
  assert.equal((await send(undo(repaired.repairUndo.id))).code, "undoUnavailable");
});

test("interrupted and rejected repairs keep previous settings and their valid undo", async () => {
  const {send, shared} = profile();
  await send(edit("global", {profile: "strict"}));
  const earlier = (await send(select("cosmetic"))).value;
  shared.rejectSave = true;
  assert.equal((await send(select("scripts"))).code, "applyFailed");
  shared.rejectUpdate = true;
  assert.equal((await send(select("scripts"))).code, "applyFailed");
  const current = (await send(read)).value;
  assert.equal(current.repairUndo.id, earlier.repairUndo.id);
  assert.equal(Policy.resolve(current.state, "example.com").controls.scripts, true);
  assert.equal((await send(undo(earlier.repairUndo.id))).value.state.pages[key], undefined);
});
