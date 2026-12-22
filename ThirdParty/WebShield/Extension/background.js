"use strict";

const Policy = globalThis.ShieldPolicy;
const Repairs = globalThis.ShieldRepairs;
const FilterPacks = globalThis.ShieldFilterPacks;
const FilterUpdates = globalThis.ShieldFilterUpdates;
const storageKey = "webShieldSettings";
const dnr = browser.declarativeNetRequest;
const loading = {state: null, filter: null, payload: null, rules: [], reduced: false, alarmAvailable: true, repairUndo: null};
let operations = Promise.resolve();
let inFlight;

function serial(work) {
  const job = operations.then(work);
  operations = job.catch(() => {});
  return job;
}

function requireValue(condition, code = "invalid") {
  if (!condition) throw new Error(code);
}

function validText(value, max) {
  return typeof value === "string" && value.trim().length > 0 && value.length <= max;
}

const idOK = value => typeof value === "string" && /^[a-z0-9-]{6,64}$/.test(value);
const unique = values => new Set(values).size === values.length;
const isRecord = value => value !== null && typeof value === "object" && !Array.isArray(value);

function validate(state) {
  requireValue(isRecord(state) && state.version === 1 && Policy.validProfile(state.profile));
  requireValue(Array.isArray(state.sheets) && Array.isArray(state.bookmarks) && Array.isArray(state.rules) &&
    isRecord(state.sites) && isRecord(state.pages));
  for (const [name, limit] of Object.entries(Policy.limits)) {
    if (name === "selectors" || name === "navigationAllows") continue;
    requireValue(Object.keys(state[name]).length <= limit, "limit");
  }
  for (const sheet of state.sheets) {
    requireValue(isRecord(sheet) && idOK(sheet.id) && validText(sheet.name, 80) && Policy.validProfile(sheet.profile));
  }
  requireValue(unique(state.sheets.map(item => item.id)));
  const sheetIDs = new Set(state.sheets.map(item => item.id));
  const referencesSheet = value => value === "" || sheetIDs.has(value);
  for (const item of state.bookmarks) {
    requireValue(isRecord(item) && idOK(item.id) && validText(item.title, 160) &&
      Policy.webURL(item.url) && referencesSheet(item.sheet));
  }
  requireValue(unique(state.bookmarks.map(item => item.id)));
  requireValue(unique(state.bookmarks.map(item => JSON.stringify([item.sheet, item.url]))), "duplicate");
  for (const [key, site] of Object.entries(state.sites)) {
    requireValue(Policy.host(key) === key && key.length && isRecord(site));
    requireValue(referencesSheet(site.sheet) && (site.profile === "" || Policy.validProfile(site.profile)) &&
      isRecord(site.controls) && Object.entries(site.controls).every(([k, v]) => Policy.features.includes(k) && typeof v === "boolean"));
    requireValue(site.confirmExternal === undefined || typeof site.confirmExternal === "boolean");
    if (site.navigationAllows !== undefined) {
      requireValue(Array.isArray(site.navigationAllows));
      requireValue(site.navigationAllows.length <= Policy.limits.navigationAllows, "limit");
      requireValue(site.navigationAllows.every(name => name && name !== key && Policy.host(name) === name) &&
        unique(site.navigationAllows));
    }
    validateSelectors(site.hidden);
  }
  for (const [key, page] of Object.entries(state.pages)) {
    const url = Policy.webURL(key);
    requireValue(url && Policy.pageKey(url) === key && key.length <= 512 && isRecord(page));
    requireValue(typeof page.paused === "boolean" && (!page.paused || key === Policy.pauseKey(url)) &&
      (page.cosmetic === null || typeof page.cosmetic === "boolean"));
    if (page.original !== undefined) {
      const original = Policy.webURL(page.original);
      requireValue(page.paused && original && Policy.pageKey(original) === page.original && Policy.pauseKey(original) === key);
    }
    validateSelectors(page.hidden);
  }
  for (const rule of state.rules) {
    requireValue(isRecord(rule) && idOK(rule.id) && rule.domain && Policy.host(rule.domain) === rule.domain &&
      (rule.site === "" || Policy.host(rule.site) === rule.site) &&
      ["block", "allow"].includes(rule.action) && Policy.resourceChoices.includes(rule.type));
  }
  requireValue(unique(state.rules.map(item => item.id)));
  requireValue(unique(state.rules.map(item => JSON.stringify([item.site, item.domain, item.type]))), "duplicate");
}

function validateSelectors(values) {
  requireValue(Array.isArray(values) && values.length <= Policy.limits.selectors &&
    values.every(value => validText(value, 512) && !/[{};\r\n]/.test(value)));
}

function compile(state, payload, allowReduced) {
  const maximum = dnr.MAX_NUMBER_OF_DYNAMIC_RULES || dnr.MAX_NUMBER_OF_DYNAMIC_AND_SESSION_RULES || 5000;
  let rules = Policy.networkRules(state, FilterPacks.catalogue(payload));
  const reduced = !payload && allowReduced && rules.length > maximum;
  if (reduced) rules = Policy.networkRules(state, Policy.originalDestinations);
  requireValue(rules.length <= maximum, "ruleLimit");
  return {rules, reduced};
}

async function applyRules(target, previous) {
  const desired = new Map(target.map(item => [item.id, item]));
  const matches = (left, right) => {
    if (!right || left.priority !== right.priority || left.action.type !== right.action.type) return false;
    const keys = Object.keys(right.condition);
    return keys.length === Object.keys(left.condition).length && keys.every(key => {
      const a = left.condition[key];
      const b = right.condition[key];
      return Array.isArray(b) ? Array.isArray(a) && a.length === b.length && b.every(item => a.includes(item)) : a === b;
    });
  };
  const kept = new Set(previous.filter(item => matches(item, desired.get(item.id))).map(item => item.id));
  const removeRuleIds = previous.filter(item => !kept.has(item.id)).map(item => item.id);
  const addRules = target.filter(item => !kept.has(item.id));
  if (removeRuleIds.length || addRules.length) await dnr.updateDynamicRules({removeRuleIds, addRules});
}

async function load(force = false) {
  if (loading.state && !force) return loading.state;
  const record = (await browser.storage.local.get(storageKey))[storageKey];
  // The committed state remains authoritative after an interrupted write.
  const state = record?.state ?? Policy.initial();
  const filter = record?.filter ?? FilterPacks.initial();
  const repairUndo = Repairs.isCurrent(state, record?.repairUndo) ? record.repairUndo : null;
  const candidates = [filter];
  if (filter.active) {
    const {previous, ...rest} = filter;
    if (previous) candidates.push({...rest, active: previous, recovery: "recoveredPrevious"});
    candidates.push({...rest, active: null, recovery: "recoveredBundled"});
  }
  let failure;
  for (const candidate of candidates) {
    let payload, prepared;
    try {
      payload = candidate.active ? (await FilterPacks.verify(candidate.active, candidate.source)).payload : null;
      prepared = compile(state, payload, true);
      await applyRules(prepared.rules, await dnr.getDynamicRules());
    } catch (error) {
      failure = error;
      continue;
    }
    if (!record || record.pending || candidate !== filter) {
      await browser.storage.local.set({[storageKey]: {state, filter: candidate, repairUndo}});
    }
    Object.assign(loading, {state, filter: candidate, payload, repairUndo, ...prepared});
    await syncFilterAlarm();
    return state;
  }
  throw failure;
}

async function commit(previous, next, {
  filter = loading.filter, payload = loading.payload, allowReduced = loading.reduced, repairUndo = loading.repairUndo
} = {}) {
  validate(next);
  if (!Repairs.isCurrent(next, repairUndo)) repairUndo = null;
  if (loading.filter === filter && loading.repairUndo === repairUndo &&
    JSON.stringify(previous) === JSON.stringify(next)) return previous;
  const prepared = compile(next, payload, allowReduced);
  const committed = {state: next, filter, repairUndo};
  if (JSON.stringify(loading.rules) === JSON.stringify(prepared.rules)) {
    await browser.storage.local.set({[storageKey]: committed});
  } else {
    await browser.storage.local.set({
      [storageKey]: {state: previous, filter: loading.filter, repairUndo: loading.repairUndo, pending: true}
    });
    try {
      await applyRules(prepared.rules, loading.rules);
      await browser.storage.local.set({[storageKey]: committed});
    } catch (error) {
      loading.state = null;
      try { await load(true); } catch (rollbackError) { console.error(rollbackError); }
      throw error;
    }
  }
  Object.assign(loading, {...committed, payload, ...prepared});
  return next;
}

function snapshot(state) {
  const {source, highestVersion, previous, feed, lastCheck, recovery} = loading.filter;
  const catalogue = loading.reduced ? Policy.originalDestinations : FilterPacks.catalogue(loading.payload);
  return {
    state, ruleCount: loading.rules.length,
    repairUndo: loading.repairUndo && {id: loading.repairUndo.id, target: loading.repairUndo.target},
    filter: {
      source: source && {id: source.id, fingerprint: source.fingerprint},
      highestVersion, version: loading.payload?.version ?? 0,
      ads: catalogue.ads.length, trackers: catalogue.trackers.length,
      canRollback: previous !== undefined, reduced: loading.reduced, maxBytes: FilterPacks.maxBytes,
      feed: feed && {url: feed.url, automatic: feed.automatic},
      lastCheck, recovery, alarmAvailable: loading.alarmAvailable
    }
  };
}

async function updateFilter(state, message) {
  const filter = loading.filter;
  switch (message.action) {
    case "trust": {
      requireValue(!filter.source);
      const source = await FilterPacks.register(message.source, message.publicKey);
      return commit(state, state, {filter: {...FilterPacks.initial(), source}, payload: null});
    }
    case "install": {
      const {release, payload} = await FilterPacks.verify(message.release, filter.source);
      requireValue(payload.version > filter.highestVersion, "oldRelease");
      const {recovery, ...rest} = filter;
      return commit(state, state, {
        filter: {...rest, active: release, previous: filter.active, highestVersion: payload.version}, payload
      });
    }
    case "rollback": {
      requireValue(filter.previous !== undefined);
      const {previous, recovery, ...rest} = filter;
      const payload = previous ? (await FilterPacks.verify(previous, filter.source)).payload : null;
      return commit(state, state, {filter: {...rest, active: previous}, payload, allowReduced: true});
    }
    case "feed": {
      requireValue(filter.source, "sourceRequired");
      const url = FilterUpdates.feedURL(message.url);
      requireValue(message.url === "" || url, "invalidFeed");
      requireValue(typeof message.automatic === "boolean" && (!message.automatic || url), "invalidFeed");
      if ((!url && !filter.feed) || (filter.feed?.url === url && filter.feed.automatic === message.automatic)) return state;
      const {feed, lastCheck, ...rest} = filter;
      if (url) {
        rest.feed = {url, automatic: message.automatic, id: crypto.randomUUID()};
        if (feed?.url === url && lastCheck) rest.lastCheck = lastCheck;
      }
      await commit(state, state, {filter: rest});
      await syncFilterAlarm();
      return state;
    }
    case "clear":
      await commit(state, state, {filter: FilterPacks.initial(), payload: null, allowReduced: true});
      await syncFilterAlarm();
      return state;
    default:
      throw new Error("invalid");
  }
}

async function syncFilterAlarm(reserve = false) {
  const {feed, lastCheck} = loading.filter;
  const {alarmName, interval} = FilterUpdates;
  try {
    const current = await browser.alarms.get(alarmName);
    if (!feed?.automatic) {
      if (current) await browser.alarms.clear(alarmName);
    } else {
      const now = Date.now();
      const when = reserve ? now + interval : Math.max(now + 60000, (lastCheck?.at ?? 0) + interval);
      if (!current || Math.abs(current.scheduledTime - when) > 5000) {
        await browser.alarms.create(alarmName, {when});
      }
    }
    loading.alarmAvailable = true;
  } catch {
    loading.alarmAvailable = false;
  }
}

function errorCode(error) {
  const codes = ["invalid", "limit", "duplicate", "ruleLimit", "privateMode", "sourceRequired", "invalidKey",
    "invalidPack", "wrongSource", "badSignature", "oldRelease", "invalidFeed", "feedRequired",
    "feedChanged", "feedHttp", "feedNetwork", "feedTimeout", "repairChanged", "undoUnavailable"];
  return codes.includes(error?.message) ? error.message : "applyFailed";
}

async function runFilterCheck(feed, source) {
  let verified, result;
  try {
    const text = await FilterUpdates.download(feed.url);
    verified = await FilterPacks.verify(text, source);
  } catch (error) {
    result = errorCode(error);
  }
  return serial(async () => {
    const state = await load();
    const filter = loading.filter;
    requireValue(filter.feed?.id === feed.id, "feedChanged");
    const at = Date.now();
    if (verified) {
      const {release, payload} = verified;
      if (payload.version > filter.highestVersion) {
        try {
          const {recovery, ...rest} = filter;
          await commit(state, state, {
            filter: {...rest, active: release, previous: filter.active,
              highestVersion: payload.version, lastCheck: {at, result: "feedApplied"}}, payload
          });
        } catch (error) {
          result = errorCode(error);
        }
      } else {
        result = payload.version === filter.highestVersion ? "feedCurrent" : "oldRelease";
      }
    }
    if (result) await commit(state, state, {filter: {...loading.filter, lastCheck: {at, result}}});
    await syncFilterAlarm();
    return snapshot(state);
  });
}

async function checkFilter(automatic = false) {
  const job = await serial(async () => {
    await load();
    const {feed, source, lastCheck} = loading.filter;
    if (automatic && (!feed?.automatic || (lastCheck && Date.now() - lastCheck.at < FilterUpdates.interval))) {
      await syncFilterAlarm();
      return null;
    }
    requireValue(feed && source, "feedRequired");
    if (inFlight?.id === feed.id) return inFlight;
    if (feed.automatic) await syncFilterAlarm(true);
    const request = {id: feed.id, promise: null};
    // Keep the network wait outside the settings queue. Only the latest configuration can apply a result.
    request.promise = runFilterCheck(feed, source).finally(() => {
      if (inFlight === request) inFlight = null;
    });
    inFlight = request;
    return request;
  });
  return job?.promise;
}

function siteAt(state, name) {
  requireValue(Policy.host(name) === name && name.length);
  if (!Object.hasOwn(state.sites, name)) {
    Object.defineProperty(state.sites, name, {
      value: {profile: "", sheet: "", controls: {}, hidden: []}, configurable: true, enumerable: true, writable: true
    });
  }
  return state.sites[name];
}

function pageAt(state, key) {
  const url = Policy.webURL(key);
  requireValue(url && Policy.pageKey(url) === key && key.length <= 512);
  state.pages[key] ??= {paused: false, cosmetic: null, hidden: []};
  return state.pages[key];
}

function prune(state) {
  for (const [name, site] of Object.entries(state.sites)) {
    if (!site.profile && !site.sheet && !Object.keys(site.controls).length && !site.hidden.length &&
      !site.confirmExternal && !site.navigationAllows?.length) delete state.sites[name];
  }
  for (const [key, page] of Object.entries(state.pages)) {
    if (!page.paused && page.cosmetic === null && !page.hidden.length) delete state.pages[key];
  }
}

function edit(state, message) {
  const {action, data = {}} = message;
  switch (action) {
    case "global":
      state.profile = data.profile;
      break;
    case "site": {
      const site = siteAt(state, data.host);
      if (data.profile !== undefined) {
        site.profile = data.profile;
        site.controls = {};
      }
      if (data.sheet !== undefined) site.sheet = data.sheet;
      if (data.confirmExternal !== undefined) {
        requireValue(typeof data.confirmExternal === "boolean");
        if (data.confirmExternal) site.confirmExternal = true;
        else delete site.confirmExternal;
      }
      if (data.navigationAllows !== undefined) {
        requireValue(Array.isArray(data.navigationAllows));
        if (data.navigationAllows.length === 0) delete site.navigationAllows;
        else site.navigationAllows = data.navigationAllows;
      }
      if (data.feature !== undefined) {
        requireValue(Policy.features.includes(data.feature) && (typeof data.value === "boolean" || data.value === null));
        if (data.value === null) delete site.controls[data.feature];
        else site.controls[data.feature] = data.value;
      }
      break;
    }
    case "deleteSite":
      requireValue(Policy.host(data.host) === data.host);
      delete state.sites[data.host];
      break;
    case "deletePage":
      requireValue(Policy.webURL(data.key));
      delete state.pages[data.key];
      break;
    case "page": {
      const url = Policy.webURL(data.key);
      requireValue(url && Policy.pageKey(url) === data.key);
      if (data.paused !== undefined) {
        const page = pageAt(state, Policy.pauseKey(url));
        page.paused = data.paused;
        if (data.paused) page.original = data.key;
        else delete page.original;
      }
      if (data.cosmetic !== undefined) pageAt(state, data.key).cosmetic = data.cosmetic;
      break;
    }
    case "selector": {
      const target = data.key ? pageAt(state, data.key) : siteAt(state, data.host);
      if (data.remove) target.hidden = target.hidden.filter(value => value !== data.selector);
      else if (!target.hidden.includes(data.selector)) target.hidden.push(data.selector);
      break;
    }
    case "sheet": {
      requireValue(validText(data.name, 80));
      const sheet = state.sheets.find(item => item.id === data.id);
      if (sheet) Object.assign(sheet, {name: data.name.trim(), profile: data.profile});
      else state.sheets.push({id: crypto.randomUUID(), name: data.name.trim(), profile: data.profile});
      break;
    }
    case "deleteSheet":
      state.sheets = state.sheets.filter(item => item.id !== data.id);
      for (const item of [...state.bookmarks, ...Object.values(state.sites)]) {
        if (item.sheet === data.id) item.sheet = "";
      }
      break;
    case "bookmark": {
      const url = Policy.webURL(data.url, true);
      requireValue(url && validText(data.title || url.hostname, 160));
      const bookmark = {title: (data.title || url.hostname).trim(), url: url.href, sheet: data.sheet || ""};
      const item = state.bookmarks.find(entry => entry.id === data.id);
      if (item) Object.assign(item, bookmark);
      else state.bookmarks.push({id: crypto.randomUUID(), ...bookmark});
      if (data.linkSheet && bookmark.sheet) siteAt(state, Policy.host(url.hostname)).sheet = bookmark.sheet;
      break;
    }
    case "deleteBookmarks":
      requireValue(Array.isArray(data.ids));
      state.bookmarks = state.bookmarks.filter(item => !data.ids.includes(item.id));
      break;
    case "moveBookmarks":
      requireValue(Array.isArray(data.ids));
      for (const item of state.bookmarks) if (data.ids.includes(item.id)) item.sheet = data.sheet;
      break;
    case "rule": {
      const rule = {domain: Policy.host(data.domain), site: data.site ? Policy.host(data.site) : "",
        action: data.action, type: data.type};
      requireValue(!data.site || rule.site);
      const item = state.rules.find(entry => entry.domain === rule.domain && entry.site === rule.site && entry.type === rule.type);
      if (item) Object.assign(item, rule);
      else state.rules.push({id: crypto.randomUUID(), ...rule});
      break;
    }
    case "deleteRule":
      state.rules = state.rules.filter(item => item.id !== data.id);
      break;
    case "importBookmarks": {
      requireValue(Array.isArray(data.items) && data.items.length <= Policy.limits.bookmarks, "limit");
      const existing = new Set(state.bookmarks.filter(item => item.sheet === data.sheet).map(item => item.url));
      for (const item of data.items) {
        const url = Policy.webURL(item.url);
        if (!url || existing.has(url.href)) continue;
        const title = (typeof item.title === "string" ? item.title.trim() : "") || url.hostname;
        state.bookmarks.push({id: crypto.randomUUID(), url: url.href, title: title.slice(0, 160), sheet: data.sheet});
        existing.add(url.href);
      }
      break;
    }
    case "restore":
      validate(data.state);
      return data.state;
    default:
      throw new Error("invalid");
  }
  prune(state);
  return state;
}

async function repairPage(state, action, data) {
  requireValue(Number.isInteger(data?.tab), "repairChanged");
  const tab = await browser.tabs.get(data.tab).catch(() => null);
  const url = Policy.webURL(tab?.url);
  requireValue(url && !tab.incognito && Policy.pageKey(url) === data.key, "repairChanged");

  if (action === "undoRepair") {
    const record = loading.repairUndo;
    requireValue(record?.id === data.id && Repairs.appliesTo(record, url) && Repairs.isCurrent(state, record),
      "undoUnavailable");
    const revert = record.revert ?? {action: "deleteRule", data: {id: record.ruleId}};
    return commit(state, edit(structuredClone(state), revert), {repairUndo: null});
  }

  const target = Repairs.candidates(state, url).find(option => option.id === data.id);
  requireValue(target, "repairChanged");
  const {change, revert} = Repairs.plan(state, target);
  const next = edit(structuredClone(state), change);
  const repairUndo = {id: crypto.randomUUID(), target, revert};
  if (target.kind === "rule") repairUndo.ruleId = Repairs.exactRule(next, target).id;
  return commit(state, next, {repairUndo});
}

function ownPage(sender) {
  const source = sender.url?.split(/[?#]/, 1)[0];
  return ["manager.html", "popup.html"].some(file => source === browser.runtime.getURL(file));
}

async function handleMessage(message, sender) {
  if (message.kind === "picked") {
    const url = Policy.webURL(message.url);
    const source = Policy.webURL(sender.url);
    requireValue(sender.frameId === 0 && sender.tab && !sender.tab.incognito && url && source &&
      url.origin === source.origin && Policy.pageKey(url) === message.key && ["page", "site"].includes(message.scope));
    const authKey = `picker:${sender.tab.id}`;
    const authorized = (await browser.storage.session.get(authKey))[authKey];
    requireValue(authorized && authorized.key === message.key && authorized.scope === message.scope &&
      authorized.expires >= Date.now());
    await browser.storage.session.remove(authKey);
    const state = await load();
    const data = {host: Policy.host(url.hostname), key: message.scope === "page" ? message.key : "",
      selector: message.selector};
    await commit(state, edit(structuredClone(state), {action: "selector", data}));
    return true;
  }
  if (message.kind === "pagePolicy") {
    const location = Policy.webURL(sender.url);
    const requested = Policy.webURL(message.url);
    requireValue(sender.frameId === 0 && location && requested && location.origin === requested.origin);
    const state = loading.state ?? (await browser.storage.local.get(storageKey))[storageKey]?.state ?? Policy.initial();
    const host = Policy.host(requested.hostname);
    return {
      selectors: Policy.pageStyle(state, requested),
      confirmExternal: Policy.confirmsExternalNavigation(state, requested),
      navigationAllows: Object.hasOwn(state.sites, host) ? state.sites[host].navigationAllows ?? [] : []
    };
  }
  const state = await load();
  if (message.kind === "read") return snapshot(state);
  if (message.kind === "authorizePicker") {
    requireValue(!message.private);
    const tab = await browser.tabs.get(message.tab);
    const url = Policy.webURL(tab.url);
    requireValue(url && !tab.incognito && Policy.pageKey(url) === message.key && ["page", "site"].includes(message.scope));
    await browser.storage.session.set({[`picker:${tab.id}`]: {
      key: message.key, scope: message.scope, expires: Date.now() + 61000
    }});
    return true;
  }
  requireValue(message.kind === "edit" || message.kind === "filter");
  requireValue(!sender.tab?.incognito && !message.private, "privateMode");
  if (message.kind === "filter") return snapshot(await updateFilter(state, message));
  if (message.action === "repair" || message.action === "undoRepair") {
    return snapshot(await repairPage(state, message.action, message.data));
  }
  const restoring = message.action === "restore";
  return snapshot(await commit(state, edit(structuredClone(state), message), {
    allowReduced: restoring || loading.reduced,
    repairUndo: restoring ? null : loading.repairUndo
  }));
}

browser.runtime.onMessage.addListener((message, sender, reply) => {
  if (!message || typeof message !== "object") return false;
  if (!ownPage(sender) && !["pagePolicy", "picked"].includes(message.kind)) return false;
  const operation = message.kind === "checkFilter"
    ? (sender.tab?.incognito || message.private ? Promise.reject(new Error("privateMode")) : checkFilter())
    : serial(() => handleMessage(message, sender));
  operation.then(value => reply({ok: true, value}), error => {
    const code = errorCode(error);
    if (code === "applyFailed") console.error(error);
    reply({ok: false, code});
  });
  return true;
});

const reconcile = () => serial(() => load(true)).catch(error => console.error(error));
browser.runtime.onInstalled.addListener(reconcile);
browser.runtime.onStartup.addListener(reconcile);
browser.alarms.onAlarm.addListener(alarm => {
  if (alarm.name === FilterUpdates.alarmName) {
    return checkFilter(true).catch(error => {
      if (errorCode(error) !== "feedChanged") console.error("WebShield update check failed", errorCode(error));
    });
  }
});

browser.tabs.onRemoved.addListener(id => browser.storage.session.remove(`picker:${id}`).catch(() => {}));
