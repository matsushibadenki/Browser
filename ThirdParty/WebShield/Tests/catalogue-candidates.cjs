const fixture = require("./catalogue-fixtures.json");
const prior = require("./catalogue-0.4.json");
require("../Extension/policy.js");
const policy = globalThis.ShieldPolicy;
const current = policy.destinations;
const broad = {ads: current.ads, trackers: [...current.trackers, "onetrust.io"]};
const state = policy.initial();
const scoped = structuredClone(state);
scoped.sites["merchant-fixture.test"] = {profile: "", sheet: "", hidden: [], controls: {trackers: false}};

function fixtureRules(rules) {
  return rules.map(rule => {
    const condition = {...rule.condition};
    for (const [host, alias] of Object.entries(fixture.hosts)) {
      if (condition.urlFilter === `||${host}^`) condition.urlFilter = `||${alias}^`;
      if (condition.regexFilter) {
        const escape = domain => domain.replaceAll(".", "\\.");
        condition.regexFilter = condition.regexFilter.replace(escape(host), () => escape(alias));
      }
    }
    return {...rule, condition};
  });
}

const stringify = variants => variants.map(([name, rules]) => ({name, rules: fixtureRules(rules)}));
const variants = stringify([
  ["unfiltered", []],
  ["0.4.0", policy.networkRules(state, prior, {})],
  ["domain-wide candidate", policy.networkRules(state, broad, {})],
  ["endpoint candidate", policy.networkRules(state)],
  ["endpoint candidate with a site exception", policy.networkRules(scoped)]
]);
const expected = fixture.resources.map(([id, , , , blocked]) => ({id, blocked}));
process.stdout.write(JSON.stringify({variants, expected}));
