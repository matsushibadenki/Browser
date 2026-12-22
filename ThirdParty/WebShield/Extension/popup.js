"use strict";

const {$, t, element, button, select, send, announce} = UI;
const Policy = ShieldPolicy;
const Repairs = ShieldRepairs;
let state, tab, url, domain, repairUndo;
let privateMode = false;
let busy = false;
let canRun = false;
let observed = [];
const scope = select([["page", t("page")], ["site", t("site")]], "page", t("pick"));

async function update(action, data, notice = "updated", errorTarget = "#status") {
  if (busy || privateMode) return false;
  busy = true;
  try {
    ({state, repairUndo} = await send({kind: "edit", action, data, private: privateMode}));
    render();
    announce(notice);
    return true;
  } catch (error) {
    if (["repairChanged", "undoUnavailable"].includes(error.message)) {
      try { ({state, repairUndo} = await send({kind: "read"})); } catch { /* Keep the last visible state. */ }
    }
    announce(error.message, errorTarget, true);
    render();
    return false;
  } finally {
    busy = false;
  }
}

function render() {
  const key = Policy.pageKey(url);
  const page = state.pages[key];
  const site = Object.hasOwn(state.sites, domain) ? state.sites[domain] : null;
  const resolved = Policy.resolve(state, domain);
  const isPaused = state.pages[Policy.pauseKey(url)]?.paused === true;
  $("#panel").hidden = false;
  $("#domain").textContent = domain;
  $("#site-state").textContent = isPaused ? t("paused") : t(resolved.profile);
  $("#source").textContent = resolved.source && resolved.source !== domain ? resolved.source : "";
  $("#profiles").setAttribute("aria-label", t("profile"));
  $("#profiles").replaceChildren(...["lite", "standard", "strict", "off"].map(profile => {
    const node = button(t(profile), null);
    node.setAttribute("aria-pressed", String(profile === resolved.profile && !isPaused));
    node.disabled = privateMode;
    node.onclick = () => update("site", {host: domain, profile});
    return node;
  }));
  $("#inherit").disabled = privateMode || (!site?.profile && !Object.keys(site?.controls || {}).length);
  $("#controls").replaceChildren(...Policy.features.map(feature => {
    const label = element("label");
    const input = element("input");
    input.type = "checkbox";
    input.checked = resolved.controls[feature];
    input.disabled = privateMode || isPaused;
    input.onchange = () => update("site", {host: domain, feature, value: input.checked});
    label.append(input, element("span", {text: t(feature)}));
    return label;
  }));
  const navigation = element("div", {className: "external-control"});
  const navigationLabel = element("label");
  const confirmExternal = element("input");
  confirmExternal.id = "confirm-external";
  confirmExternal.type = "checkbox";
  confirmExternal.checked = site?.confirmExternal === true;
  confirmExternal.disabled = privateMode || isPaused || !canRun;
  navigationLabel.title = t(privateMode ? "privateMode" : canRun ? "confirmExternalHint" : "denied");
  confirmExternal.onchange = () => update("site", {host: domain, confirmExternal: confirmExternal.checked});
  navigationLabel.append(confirmExternal, element("span", {text: t("confirmExternal")}));
  const exceptions = button(t("navigationAllows"), "edit", "quiet icon-only");
  exceptions.disabled = privateMode;
  exceptions.onclick = async () => {
    try {
      const url = new URL(browser.runtime.getURL("manager.html"));
      url.searchParams.set("site", domain);
      await browser.tabs.create({url: url.href});
      window.close();
    } catch { announce("applyFailed", "#status", true); }
  };
  navigation.append(navigationLabel, exceptions);
  $("#controls").append(navigation);
  $("#pick").disabled = privateMode || !canRun || isPaused || (scope.value === "page" && key.length > 512);
  $("#network-panel").hidden = privateMode || !canRun;
  $("#pause").textContent = t(isPaused ? "resume" : "pause");
  $("#pause").disabled = privateMode || key.length > 512;
  $("#repair").disabled = privateMode || Repairs.candidates(state, url).length === 0;
  const canUndo = !privateMode && Repairs.appliesTo(repairUndo, url);
  $("#repair-history").hidden = !canUndo;
  $("#repair-summary").textContent = canUndo ? repairLabel(repairUndo.target) : "";
  $("#bookmark").disabled = privateMode;
  const selectors = [];
  for (const [name, policy] of Object.entries(state.sites)) {
    if (Policy.isDomain(domain, name)) selectors.push(...policy.hidden.map(selector => ({host: name, selector})));
  }
  selectors.push(...(page?.hidden || []).map(selector => ({key, selector})));
  $("#hidden-panel").hidden = !selectors.length && page?.cosmetic == null;
  $("#selectors").replaceChildren(...selectors.map(data => {
    const row = element("div", {className: "connection"});
    const label = element("span", {text: data.selector});
    label.title = data.key ? t("page") : data.host;
    const remove = button(t("remove"), "trash", "quiet icon-only");
    remove.disabled = privateMode;
    remove.onclick = () => update("selector", {...data, remove: true});
    row.append(label, remove);
    return row;
  }));
  if (page?.cosmetic != null) {
    const inherited = button(t("inherit"), "refresh", "quiet small");
    inherited.disabled = privateMode;
    inherited.onclick = () => update("page", {key, cosmetic: null});
    $("#selectors").prepend(inherited);
  }
  renderNetwork();
}

function renderNetwork() {
  const list = $("#connections");
  if (!observed.length) {
    list.replaceChildren(element("p", {text: t("noNetwork"), className: "muted"}));
    return;
  }
  list.replaceChildren(...observed.map(item => {
    const row = element("div", {className: "connection"});
    const text = element("div");
    text.append(element("div", {text: item.host}),
      element("div", {className: "connection-type muted", text: item.types.join(" · ")}));
    const existing = state.rules.find(rule => rule.site === domain && rule.domain === item.host && rule.type === "any");
    const block = button(t(existing?.action === "block" ? "remove" : "block"),
      existing?.action === "block" ? "x" : "plus", "quiet icon-only");
    block.onclick = () => existing?.action === "block"
      ? update("deleteRule", {id: existing.id})
      : update("rule", {site: domain, domain: item.host, action: "block", type: "any"});
    row.append(text, block);
    return row;
  }));
}

function repairLabel(target) {
  if (target.kind === "page") return t("repairShowAds");
  if (target.kind === "rule") return t("repairAllowRule", target.domain);
  return t({scripts: "repairAllowScripts", ads: "repairAllowAds", trackers: "repairAllowTrackers"}[target.feature]);
}

function renderRepairOptions() {
  const options = Repairs.candidates(state, url);
  $("#apply-repair").disabled = true;
  $("#repair-options").replaceChildren(...options.map(target => {
    const row = element("label", {className: "repair-option"});
    const radio = element("input");
    radio.type = "radio";
    radio.name = "repair";
    radio.value = target.id;
    const description = element("span");
    const applies = t(target.kind === "page" ? "page" : "site");
    description.append(element("span", {text: repairLabel(target)}), element("span", {
      className: "muted", text: target.kind === "rule" ? `${applies} · ${t(target.type)}` : applies
    }));
    row.append(radio, description);
    return row;
  }));
  if (!options.length) $("#repair-options").append(element("p", {text: t("repairEmpty"), className: "muted"}));
}

UI.translate();
$("#repair-title + .info").setAttribute("aria-label", t("repairHint"));
$("#scope").append(scope);
scope.onchange = () => { if (state) render(); };
$("#manager").onclick = async () => {
  try { await browser.tabs.create({url: browser.runtime.getURL("manager.html")}); window.close(); }
  catch { announce("applyFailed", "#status", true); }
};
$("#reload").onclick = async () => {
  try { await browser.tabs.reload(tab.id); window.close(); }
  catch { announce("applyFailed", "#status", true); }
};
$("#inherit").onclick = () => update("site", {host: domain, profile: ""});
$("#pause").onclick = () => {
  const key = Policy.pageKey(url);
  return update("page", {key, paused: !state.pages[Policy.pauseKey(url)]?.paused});
};
$("#bookmark").onclick = () => update("bookmark", {url: url.href, title: tab.title?.trim().slice(0, 160), sheet: ""});
$("#repair").onclick = () => {
  renderRepairOptions();
  announce("", "#repair-status");
  $("#repair-dialog").showModal();
};
$("#repair-form").onchange = event => {
  if (event.target.name === "repair") $("#apply-repair").disabled = false;
};
$("#repair-form").onsubmit = async event => {
  event.preventDefault();
  const selected = $("#repair-form input[name='repair']:checked")?.value;
  if (!selected || busy) return;
  $("#apply-repair").disabled = true;
  const completed = await update("repair", {id: selected, tab: tab.id, key: Policy.pageKey(url)},
    "repairApplied", "#repair-status");
  if (completed) $("#repair-dialog").close();
  else renderRepairOptions();
};
$("#cancel-repair").onclick = () => $("#repair-dialog").close();
$("#undo-repair").onclick = () => {
  if (!Repairs.appliesTo(repairUndo, url)) return;
  return update("undoRepair", {id: repairUndo.id, tab: tab.id, key: Policy.pageKey(url)}, "repairUndone");
};
$("#network-panel").ontoggle = async () => {
  if (!$("#network-panel").open || privateMode || !canRun) return;
  try {
    const result = await browser.tabs.sendMessage(tab.id, {kind: "observe"}, {frameId: 0});
    if (result?.url === Policy.pageKey(url)) observed = result.results.filter(item => Policy.host(item.host));
    renderNetwork();
  } catch { announce("denied", "#status", true); }
};
$("#pick").onclick = async () => {
  const key = Policy.pageKey(url);
  try {
    await send({kind: "authorizePicker", key, scope: scope.value, tab: tab.id, private: privateMode});
    const started = await browser.tabs.sendMessage(tab.id, {
      kind: "pick", label: t("pickHint"), saved: t("updated"), failed: t("applyFailed"), scope: scope.value, key
    }, {frameId: 0});
    if (!started) throw new Error("denied");
    window.close();
  } catch {
    announce("denied", "#status", true);
  }
};

(async () => {
  $("#bookmark").disabled = true;
  try {
    [tab] = await browser.tabs.query({active: true, currentWindow: true});
    privateMode = tab?.incognito === true;
    url = Policy.webURL(tab?.url);
    domain = url && Policy.host(url.hostname);
    if (!domain) {
      $("#unavailable").textContent = t(tab?.url ? "noTab" : "denied");
      $("#unavailable").hidden = false;
      return;
    }
    ({state, repairUndo} = await send({kind: "read"}));
    if (!privateMode) {
      try {
        const result = await browser.tabs.sendMessage(tab.id, {kind: "observe"}, {frameId: 0});
        canRun = result?.url === Policy.pageKey(url);
      } catch { /* Injection requires site permission and a newly loaded document. */ }
    }
    render();
    if (privateMode) announce("privateMode");
  } catch (error) {
    announce(error.message || "applyFailed", "#status", true);
  }
})();
