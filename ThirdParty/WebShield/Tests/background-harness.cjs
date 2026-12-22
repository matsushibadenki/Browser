const {webcrypto, randomUUID} = require("node:crypto");
const {runInNewContext} = require("node:vm");
const {readFileSync} = require("node:fs");
const {join} = require("node:path");

const extension = ["policy.js", "repairs.js", "filter-packs.js", "filter-updates.js", "background.js"]
  .map(name => readFileSync(join(__dirname, "..", "Extension", name), "utf8"));
const recordKey = "webShieldSettings";
const extensionPage = "test-extension://webshield/manager.html";
const event = () => ({addListener() {}});

function harness(shared = {storage: {}, rules: []}, limit = 5000) {
  let onMessage, onAlarm;
  shared.alarms ??= {};
  const browser = {
    alarms: {
      get: async name => shared.alarms[name],
      create: async (name, {when}) => { shared.alarms[name] = {name, scheduledTime: when}; },
      clear: async name => { delete shared.alarms[name]; },
      onAlarm: {addListener: listener => { onAlarm = listener; }}
    },
    declarativeNetRequest: {
      MAX_NUMBER_OF_DYNAMIC_RULES: limit,
      getDynamicRules: async () => structuredClone(shared.rules),
      updateDynamicRules: async ({removeRuleIds, addRules}) => {
        if (shared.rejectUpdate) {
          shared.rejectUpdate = false;
          throw new Error("Simulated Safari error");
        }
        shared.rules = [...shared.rules.filter(rule => !removeRuleIds.includes(rule.id)), ...structuredClone(addRules)];
      }
    },
    storage: {
      local: {
        get: async key => ({[key]: structuredClone(shared.storage[key])}),
        set: async values => {
          if (shared.rejectSave && !values[recordKey].pending) {
            shared.rejectSave = false;
            throw new Error("Simulated interrupted write");
          }
          Object.assign(shared.storage, structuredClone(values));
        }
      }
    },
    runtime: {
      getURL: file => `test-extension://webshield/${file}`,
      onMessage: {addListener: listener => { onMessage = listener; }},
      onInstalled: event(),
      onStartup: event()
    },
    tabs: {
      get: async id => structuredClone(shared.tabs?.[id]),
      onRemoved: event()
    }
  };
  class Clock extends Date {
    static now() { return shared.now ?? Date.now(); }
  }
  const realm = {browser, URL, structuredClone, TextEncoder, TextDecoder, atob, btoa, AbortSignal, Date: Clock,
    fetch: (...args) => shared.fetch(...args),
    crypto: {subtle: webcrypto.subtle, randomUUID}, console: {error() {}}};
  for (const code of extension) runInNewContext(code, realm);
  const send = (message, sender = {url: extensionPage, tab: {incognito: false}}) =>
    new Promise((resolve, reject) => {
      if (!onMessage(message, sender, result => resolve(structuredClone(result)))) reject(new Error("Rejected sender"));
    });
  const fire = name => {
    delete shared.alarms[name];
    onAlarm({name});
  };
  return {send, shared, fire, transport: realm.ShieldFilterUpdates};
}

module.exports = {harness, recordKey};
