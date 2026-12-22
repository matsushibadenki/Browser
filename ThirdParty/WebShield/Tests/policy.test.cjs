const {test} = require("node:test");
const assert = require("node:assert/strict");
require("../Extension/policy.js");
const Policy = globalThis.ShieldPolicy;

const site = (profile = "", sheet = "", controls = {}, hidden = []) => ({profile, sheet, controls, hidden});

test("sheet defaults require a site link and explicit subdomain controls take precedence", () => {
  const state = Policy.initial();
  state.sheets.push({id: "research", name: "Research", profile: "strict"});
  state.bookmarks.push({id: "bookmark1", sheet: "research", title: "Example", url: "https://example.com"});
  assert.equal(Policy.resolve(state, "example.com").profile, "standard");
  state.sites["example.com"] = site("", "research");
  state.sites["docs.example.com"] = site("", "", {scripts: false});
  assert.equal(Policy.resolve(state, "www.example.com").controls.scripts, true);
  assert.equal(Policy.resolve(state, "docs.example.com").controls.scripts, false);
  assert.equal(Policy.resolve(state, "else-example.com").profile, "standard");
});

test("allowing third-party scripts in a strict site preserves enabled ad and tracker rules", () => {
  const state = Policy.initial();
  state.sites["example.com"] = site("strict");
  state.sites["docs.example.com"] = site("", "", {scripts: false});
  const rules = Policy.networkRules(state);
  const child = rules.filter(rule => rule.condition.domains?.[0] === "docs.example.com");
  const exception = child.find(rule => rule.action.type === "allow" && rule.condition.urlFilter === "*");
  const tracker = child.find(rule => rule.condition.urlFilter === "||google-analytics.com^");
  assert.ok(exception && tracker);
  assert.ok(tracker.priority > exception.priority);
  assert.equal(tracker.action.type, "block");
  assert.deepEqual(tracker.condition.resourceTypes, ["script"]);
});

test("a page pause uses origin and full path and holds across query and case variants", () => {
  const state = Policy.initial();
  const original = new URL("https://example.com/Docs/v1.2");
  state.pages[Policy.pauseKey(original)] = {paused: true, cosmetic: null, hidden: []};
  const rule = Policy.networkRules(state).find(entry => entry.action.type === "allowAllRequests");
  const match = new RegExp(rule.condition.regexFilter, "i");
  assert.equal(match.test("https://example.com/Docs/v1.2?q=1#first"), true);
  assert.equal(match.test("https://example.com/docs/v1.2-extra"), false);
  assert.equal(match.test("https://example.com/docs/v102"), false);
  assert.equal(match.test("https://another.example.com/docs/v1.2"), false);
  assert.deepEqual(Policy.pageStyle(state, original), []);
  assert.ok(Policy.pageStyle(state, new URL("https://example.com/Docs/v1.2-extra")).length);
});

test("page-only custom selectors are scoped to the case-sensitive URL path", () => {
  const state = Policy.initial();
  state.profile = "off";
  state.sites["example.com"] = site("", "", {}, [".banner"]);
  const url = new URL("https://example.com/Docs?one=1");
  state.pages[Policy.pageKey(url)] = {paused: false, cosmetic: null, hidden: [".card"]};
  assert.deepEqual(Policy.pageStyle(state, new URL("https://example.com/Docs?one=2")), [".banner", ".card"]);
  assert.deepEqual(Policy.pageStyle(state, new URL("https://example.com/docs")), [".banner"]);
  assert.deepEqual(Policy.pageStyle(state, new URL("https://notexample.com/Docs")), []);
});

test("external navigation checks compare normalized hostnames and honor page pauses", () => {
  const state = Policy.initial();
  const source = new URL("https://example.com/docs/start");
  assert.equal(Policy.confirmsExternalNavigation(state, source), false);
  state.sites["example.com"] = {...site("strict"), confirmExternal: true};
  assert.equal(Policy.confirmsExternalNavigation(state, source), true);
  assert.equal(Policy.confirmsExternalNavigation(state, new URL("https://news.example.com/")), false);
  assert.equal(Policy.externalDestination("../account", source.href, source), "");
  assert.equal(Policy.externalDestination("http://EXAMPLE.COM.:8080/other", source.href, source), "");
  assert.equal(Policy.externalDestination("//login.example.com/sign-in", source.href, source), "login.example.com");
  assert.equal(Policy.externalDestination("https://例子.测试/", source.href, source), "xn--fsqu00a.xn--0zwm56d");
  assert.equal(Policy.externalDestination("mailto:support@example.net", source.href, source), "");
  state.pages[Policy.pauseKey(source)] = {paused: true, cosmetic: null, hidden: []};
  assert.equal(Policy.confirmsExternalNavigation(state, source), false);
  assert.equal(Policy.confirmsExternalNavigation(state, new URL("https://example.com/account")), true);
});

test("bundled tracking rules distinguish pixels from sign-in, consent, and embedded dashboards", () => {
  const rules = Policy.networkRules(Policy.initial());
  const blockedEndpoint = (url, resource) => rules.some(rule =>
    rule.condition.resourceTypes.includes(resource) && rule.condition.regexFilter &&
    new RegExp(rule.condition.regexFilter).test(url));

  assert.equal(blockedEndpoint("https://connect.facebook.net/ja_JP/fbevents.js?v=1", "script"), true);
  assert.equal(blockedEndpoint("https://connect.facebook.net/signals/config/12345", "script"), true);
  assert.equal(blockedEndpoint("https://connect.facebook.net/en_US/sdk.js", "script"), false);
  assert.equal(blockedEndpoint("https://www.facebook.com/tr?id=12345", "image"), true);
  assert.equal(blockedEndpoint("https://www.facebook.com/plugins/login_button.php", "sub_frame"), false);
  assert.equal(blockedEndpoint("https://plausible.io/js/pa-site.js", "script"), true);
  assert.equal(blockedEndpoint("https://plausible.io/api/event", "xmlhttprequest"), true);
  assert.equal(blockedEndpoint("https://plausible.io/api/event?source=test", "ping"), true);
  assert.equal(blockedEndpoint("https://plausible.io/api/event-results", "xmlhttprequest"), false);
  assert.equal(blockedEndpoint("https://plausible.io/share/example.org?auth=demo", "sub_frame"), false);
  assert.equal(blockedEndpoint("https://plausible.io.evil.test/api/event", "xmlhttprequest"), false);
  assert.equal(rules.some(rule => rule.condition.urlFilter === "||onetrust.io^"), false);
  assert.equal(rules.some(rule => rule.condition.urlFilter === "||js-sec.indexww.com^"), true);
});

test("site exceptions stay limited to endpoints and manual rules can override the bundle", () => {
  const state = Policy.initial();
  state.sites["example.com"] = site("", "", {trackers: false});
  state.rules.push({id: "test-policy", site: "example.com", domain: "plausible.io", type: "sub_frame", action: "block"});
  const rules = Policy.networkRules(state);
  const dashboard = rules.find(rule => rule.condition.urlFilter === "||plausible.io^");
  const event = rules.find(rule => rule.action.type === "allow" && rule.condition.regexFilter?.includes("/api/event"));
  assert.deepEqual(dashboard?.condition.domains, ["example.com"]);
  assert.deepEqual(dashboard?.condition.resourceTypes, ["sub_frame"]);
  assert.equal(dashboard?.action.type, "block");
  assert.deepEqual(event?.condition.domains, ["example.com"]);
  assert.ok(dashboard.priority > event.priority);
});
