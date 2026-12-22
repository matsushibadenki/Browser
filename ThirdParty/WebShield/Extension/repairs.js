(() => {
  "use strict";

  const Policy = globalThis.ShieldPolicy;

  function settingFor(state, host) {
    return Object.hasOwn(state.sites, host) ? state.sites[host] : null;
  }

  function exactRule(state, target) {
    return state.rules.find(rule => rule.site === target.host && rule.domain === target.domain && rule.type === target.type);
  }

  function candidates(state, url) {
    const host = Policy.host(url.hostname);
    const key = Policy.pageKey(url);
    if (!host || state.pages[Policy.pauseKey(url)]?.paused) return [];
    const controls = Policy.resolve(state, host).controls;
    const options = [];
    const cosmetic = state.pages[key]?.cosmetic ?? controls.cosmetic;
    if (cosmetic && key.length <= 512) options.push({id: "cosmetic", kind: "page", key});
    for (const feature of ["scripts", "ads", "trackers"]) {
      if (controls[feature]) options.push({id: feature, kind: "site", host, feature});
    }

    const effective = new Map();
    for (const rule of state.rules) {
      if (rule.site && !Policy.isDomain(host, rule.site)) continue;
      const signature = `${rule.domain}:${rule.type}`;
      const previous = effective.get(signature);
      if (!previous || rule.site.length > previous.site.length) effective.set(signature, rule);
    }
    const network = [...effective.values()].filter(rule => rule.action === "block")
      .sort((a, b) => a.domain.localeCompare(b.domain, "en") || a.type.localeCompare(b.type, "en"));
    for (const rule of network) {
      options.push({id: `rule:${rule.id}`, kind: "rule", host, domain: rule.domain, type: rule.type});
    }
    return options;
  }

  function plan(state, target) {
    const {kind, host, key, feature, domain, type} = target;
    if (kind === "page") {
      const prior = state.pages[key]?.cosmetic ?? null;
      return {
        change: {action: "page", data: {key, cosmetic: false}},
        revert: {action: "page", data: {key, cosmetic: prior}}
      };
    }
    if (kind === "site") {
      const prior = settingFor(state, host)?.controls[feature] ?? null;
      return {
        change: {action: "site", data: {host, feature, value: false}},
        revert: {action: "site", data: {host, feature, value: prior}}
      };
    }
    if (kind === "rule") {
      const data = {site: host, domain, type};
      const prior = exactRule(state, target);
      return {
        change: {action: "rule", data: {...data, action: "allow"}},
        revert: prior ? {action: "rule", data: {...data, action: prior.action}} : null
      };
    }
    return null;
  }

  function appliesTo(record, url) {
    if (!record) return false;
    const {target} = record;
    return target.kind === "page" ? target.key === Policy.pageKey(url) : target.host === Policy.host(url.hostname);
  }

  function isCurrent(state, record) {
    if (!record?.target) return false;
    const {target} = record;
    if (target.kind === "page") return state.pages[target.key]?.cosmetic === false;
    if (target.kind === "site") return settingFor(state, target.host)?.controls[target.feature] === false;
    if (target.kind === "rule") {
      const rule = exactRule(state, target);
      return rule?.id === record.ruleId && rule?.action === "allow";
    }
    return false;
  }

  globalThis.ShieldRepairs = {candidates, exactRule, plan, appliesTo, isCurrent};
})();
