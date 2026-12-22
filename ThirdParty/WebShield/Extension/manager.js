"use strict";

const {$, t, element, button, select, profiles, labelFor, send, announce} = UI;
const Policy = ShieldPolicy;
const views = [["all", "bookmark"], ["unsorted", "layers"], ["sites", "shield"], ["pages", "grid"],
  ["rules", "network"], ["filters", "refresh"]];
let model, search = "", view = "all", privateMode = false, saving = false, checking = false;
const selected = new Set();
let dialogSave;

const lockedButton = (label, glyph, callback, className) => {
  const item = button(t(label), glyph, className);
  item.disabled = privateMode;
  item.onclick = callback;
  return item;
};

function input(value, max, placeholder = "") {
  const node = element("input");
  node.type = "text";
  node.value = value;
  node.maxLength = max;
  node.placeholder = placeholder;
  return node;
}

function sheetOptions(empty = "unsorted") {
  return [["", t(empty)], ...model.state.sheets.map(sheet => [sheet.id, sheet.name])];
}

function pill(profile) {
  return element("span", {className: `pill ${profile}`, text: t(profile)});
}

function info(message) {
  const item = element("span", {className: "info"});
  item.innerHTML = UI.icon("info");
  item.tabIndex = 0;
  item.title = t(message);
  item.setAttribute("aria-label", t(message));
  return item;
}

async function write(message, status, notice) {
  if (privateMode || saving) return false;
  saving = true;
  try {
    model = await send({...message, private: privateMode});
    render();
    announce(notice);
    return true;
  } catch (error) {
    announce(error.message, status, true);
    if (status === "#status") render();
    return false;
  } finally {
    saving = false;
  }
}

function edit(action, data, status = "#status") {
  return write({kind: "edit", action, data}, status, action === "importBookmarks" || action === "restore" ? "imported" : "updated");
}

function changeFilter(action, data = {}, status = "#status") {
  return write({kind: "filter", action, ...data}, status, action === "install" ? "imported" : "updated");
}

function modal(title, fields, onSave) {
  $("#dialog-title").textContent = t(title);
  $("#dialog-fields").replaceChildren(...fields);
  announce("", "#dialog-status");
  dialogSave = onSave;
  $("#dialog").showModal();
}

function bookmarkDialog(item = {}) {
  const name = input(item.title || "", 160);
  const url = input(item.url || "", 4000, "example.com");
  url.required = true;
  const sheet = select(sheetOptions(), item.sheet ?? (currentSheet()?.id ?? ""), t("sheet"));
  const link = element("input");
  link.type = "checkbox";
  const linkLabel = element("label", {className: "checkbox"});
  linkLabel.append(link, element("span", {text: t("linkSheet")}));
  linkLabel.hidden = !sheet.value;
  sheet.onchange = () => { linkLabel.hidden = !sheet.value; if (!sheet.value) link.checked = false; };
  modal(item.id ? "edit" : "add", [
    labelFor(t("title"), name), labelFor(t("url"), url), labelFor(t("sheet"), sheet), linkLabel
  ], () => edit("bookmark", {id: item.id, title: name.value.trim(), url: url.value,
    sheet: sheet.value, linkSheet: link.checked}, "#dialog-status"));
}

function sheetDialog(item = {}) {
  const name = input(item.name || "", 80);
  name.required = true;
  const profile = profiles(item.profile || model.state.profile);
  modal(item.id ? "edit" : "newSheet", [labelFor(t("title"), name), labelFor(t("profile"), profile)], async () => {
    const saved = await edit("sheet", {id: item.id, name: name.value, profile: profile.value}, "#dialog-status");
    if (saved && !item.id) navigate(model.state.sheets.at(-1).id);
    return saved;
  });
}

function siteDialog(name = "") {
  const existing = Object.hasOwn(model.state.sites, name) ? model.state.sites[name] : null;
  const hostname = input(name, 253, "example.com");
  hostname.required = true;
  hostname.readOnly = Boolean(name);
  const profile = select([["", t("inherit")], ...Object.keys(Policy.profiles).map(key => [key, t(key)])], existing ? existing.profile : model.state.profile);
  const sheet = select(sheetOptions("inherit"), existing?.sheet || "");
  const confirmExternal = element("input");
  confirmExternal.type = "checkbox";
  confirmExternal.checked = existing?.confirmExternal === true;
  const navigation = element("label", {className: "checkbox"});
  navigation.title = t("confirmExternalHint");
  navigation.append(confirmExternal, element("span", {text: t("confirmExternal")}));
  const allowed = element("textarea");
  allowed.value = (existing?.navigationAllows || []).join("\n");
  allowed.rows = 4;
  allowed.maxLength = Policy.limits.navigationAllows * 254;
  allowed.placeholder = "login.example.com";
  allowed.title = t("navigationAllowsHint");
  const allowedField = labelFor(t("navigationAllows"), allowed);
  allowedField.append(info("navigationAllowsHint"));
  modal(name ? "edit" : "newSite", [labelFor(t("host"), hostname), labelFor(t("sheet"), sheet),
    labelFor(t("profile"), profile), navigation, allowedField], () => {
    const source = Policy.host(hostname.value);
    const navigationAllows = [...new Set(allowed.value.split(/[\r\n]+/).map(line => line.trim()).filter(Boolean).map(Policy.host))];
    if (!source || navigationAllows.includes("") || navigationAllows.includes(source)) {
      announce("invalid", "#dialog-status", true);
      return false;
    }
    const data = {host: source, sheet: sheet.value, confirmExternal: confirmExternal.checked, navigationAllows};
    if (!existing || profile.value !== existing.profile) data.profile = profile.value;
    return edit("site", data, "#dialog-status");
  });
}

function ruleDialog() {
  const target = input("", 253, "example.com");
  target.required = true;
  const hostname = input("", 253, t("allSites"));
  const action = select([["block", t("block")], ["allow", t("allow")]], "block");
  const type = select(Policy.resourceChoices.map(key => [key, t(key)]), "any");
  modal("newRule", [labelFor(t("destination"), target), labelFor(t("host"), hostname),
    labelFor(t("resource"), type), labelFor(t("action"), action)], () =>
    edit("rule", {domain: target.value, site: hostname.value.trim(), action: action.value, type: type.value}, "#dialog-status"));
}

function publisherDialog() {
  const id = input("", 64, "example.org");
  id.required = true;
  const key = element("textarea");
  key.rows = 5;
  key.required = true;
  key.maxLength = 1000;
  key.placeholder = "-----BEGIN PUBLIC KEY-----";
  modal("trustSource", [labelFor(t("filterSourceID"), id), labelFor(t("filterPublicKey"), key)], async () => {
    const source = id.value.trim();
    let fingerprint;
    try {
      ({fingerprint} = await ShieldFilterPacks.register(source, key.value));
    } catch {
      announce("invalidKey", "#dialog-status", true);
      return false;
    }
    if (!window.confirm(`${t("trustFingerprint")}\n\n${fingerprint}`)) return false;
    return changeFilter("trust", {source, publicKey: key.value}, "#dialog-status");
  });
}

function feedDialog() {
  const current = model.filter.feed;
  const address = input(current?.url || "", 2048, "https://example.org/webshield-update.json");
  address.type = "url";
  address.title = t("feedHint");
  const automatic = element("input");
  automatic.type = "checkbox";
  automatic.checked = current?.automatic === true;
  const option = element("label", {className: "checkbox"});
  option.append(automatic, element("span", {text: t("feedAutomatic")}));
  function availability() {
    automatic.disabled = !address.value.trim();
    if (automatic.disabled) automatic.checked = false;
  }
  address.oninput = availability;
  availability();
  modal("feedSettings", [labelFor(t("feedURL"), address), option], () =>
    changeFilter("feed", {url: address.value.trim(), automatic: automatic.checked}, "#dialog-status"));
}

async function checkNow() {
  if (checking || privateMode) return;
  checking = true;
  render();
  try {
    await send({kind: "checkFilter", private: privateMode});
    if (!saving) model = await send({kind: "read"});
  } catch (error) {
    if (view === "filters") announce(error.message, "#status", true);
  } finally {
    checking = false;
    if (view === "filters") render();
  }
}

function currentSheet() {
  return model.state.sheets.find(sheet => sheet.id === view);
}

function navigate(next) {
  view = next;
  search = "";
  selected.clear();
  announce(privateMode ? "privateMode" : "");
  render();
}

function navigation() {
  const navItem = (id, text, glyph) => {
    const item = button("", glyph);
    item.append(element("span", {text}));
    if (view === id) item.setAttribute("aria-current", "page");
    item.onclick = () => navigate(id);
    return item;
  };
  $("#views").replaceChildren(...views.map(([id, icon]) => navItem(id, t(id), icon)));
  $("#sheet-list").replaceChildren(...model.state.sheets.map(sheet => navItem(sheet.id, sheet.name, "grid")));
}

function table(headers) {
  const scroll = element("div", {className: "table-scroll"});
  const grid = element("table");
  grid.setAttribute("role", "table");
  const head = grid.createTHead().insertRow();
  for (const header of headers) {
    const cell = element("th");
    cell.scope = "col";
    if (typeof header === "string") cell.textContent = t(header);
    else cell.append(header);
    head.append(cell);
  }
  const body = grid.createTBody();
  scroll.append(grid);
  return {scroll, body};
}

function row(body, values) {
  const line = body.insertRow();
  for (const value of values) {
    const cell = line.insertCell();
    if (value instanceof Node) cell.append(value);
    else if (value !== undefined) cell.textContent = value;
  }
}

function empty(key, glyph, action) {
  const blank = element("div", {className: "empty-state"});
  blank.innerHTML = UI.icon(glyph);
  blank.append(element("p", {text: t(key)}));
  if (action && !privateMode) blank.append(action);
  return blank;
}

function bookmarks(panel) {
  const toolbar = element("div", {className: "panel-top"});
  const searchField = element("label", {className: "search"});
  searchField.innerHTML = UI.icon("search");
  const filter = element("input");
  filter.type = "search";
  filter.value = search;
  filter.placeholder = t("search");
  filter.setAttribute("aria-label", t("search"));
  searchField.append(filter);
  const bulk = element("div", {className: "actions"});
  toolbar.append(searchField, bulk);
  const bodyHolder = element("div");
  panel.append(toolbar, bodyHolder);

  const items = model.state.bookmarks.filter(item => view === "all" ||
    (view === "unsorted" ? !item.sheet : item.sheet === view));

  function draw() {
    const query = search.trim().toLocaleLowerCase();
    const matches = items.filter(item => `${item.title} ${item.url}`.toLocaleLowerCase().includes(query));
    for (const id of selected) if (!matches.some(item => item.id === id)) selected.delete(id);
    $("#subheading").textContent = t("count", matches.length);
    bulk.replaceChildren();
    if (selected.size) {
      const move = select([["#", t("move")], ...sheetOptions()], "#", t("move"));
      move.disabled = privateMode;
      move.onchange = async () => {
        const ids = [...selected];
        selected.clear();
        if (!await edit("moveBookmarks", {ids, sheet: move.value})) { ids.forEach(id => selected.add(id)); draw(); }
      };
      const remove = lockedButton("remove", "trash", async () => {
        if (!window.confirm(t("confirmItems"))) return;
        const ids = [...selected];
        selected.clear();
        if (!await edit("deleteBookmarks", {ids})) { ids.forEach(id => selected.add(id)); draw(); }
      }, "quiet icon-only danger");
      bulk.append(element("span", {className: "muted", text: t("selected", selected.size)}), move, remove);
    }
    if (!matches.length) {
      bodyHolder.replaceChildren(empty(items.length ? "searchEmpty" : "empty", "bookmark",
        items.length ? null : lockedButton("add", "plus", () => bookmarkDialog())));
      return;
    }

    const all = element("input");
    all.type = "checkbox";
    all.setAttribute("aria-label", t("selectAll"));
    all.checked = matches.every(item => selected.has(item.id));
    all.indeterminate = selected.size > 0 && !all.checked;
    all.disabled = privateMode;
    all.onchange = () => {
      if (all.checked) matches.forEach(item => selected.add(item.id));
      else selected.clear();
      draw();
      bodyHolder.querySelector("th input")?.focus();
    };
    const {scroll, body} = table([all, "bookmarks", "sheet", "profile", "ads", "trackers", "scripts", ""]);
    scroll.classList.add("bookmark-table");
    for (const item of matches) {
      const url = Policy.webURL(item.url);
      const name = Policy.host(url.hostname);
      const setting = Policy.resolve(model.state, name);
      const checkbox = element("input");
      checkbox.type = "checkbox";
      checkbox.setAttribute("aria-label", item.title);
      checkbox.checked = selected.has(item.id);
      checkbox.disabled = privateMode;
      checkbox.onchange = () => {
        if (checkbox.checked) selected.add(item.id);
        else selected.delete(item.id);
        draw();
        [...bodyHolder.querySelectorAll("td input")].find(box => box.getAttribute("aria-label") === item.title)?.focus();
      };
      const link = element("a", {text: item.title});
      link.href = url.href;
      link.target = "_blank";
      link.rel = "noopener noreferrer";
      const secondary = element("span", {className: "secondary", text: url.hostname + (url.pathname === "/" ? "" : url.pathname)});
      const title = element("div", {className: "item-link"});
      title.append(link, secondary);
      const sheet = select(sheetOptions(), item.sheet, t("sheet"));
      sheet.disabled = privateMode;
      sheet.onchange = () => edit("moveBookmarks", {ids: [item.id], sheet: sheet.value});
      const paused = model.state.pages[Policy.pauseKey(url)]?.paused;
      const profile = button(t(paused ? "paused" : setting.profile), null, `pill ${paused ? "off" : setting.profile}`);
      profile.disabled = privateMode || !name;
      profile.onclick = () => siteDialog(name);
      const control = feature => {
        const toggle = element("input");
        toggle.type = "checkbox";
        toggle.checked = setting.controls[feature];
        toggle.disabled = privateMode || !name;
        toggle.setAttribute("aria-label", `${item.title} · ${t(feature)}`);
        toggle.onchange = () => edit("site", {host: name, feature, value: toggle.checked});
        return toggle;
      };
      row(body, [checkbox, title, sheet, profile, control("ads"), control("trackers"), control("scripts"),
        lockedButton("edit", "edit", () => bookmarkDialog(item), "quiet icon-only")]);
      for (const [index, key] of [[2, "sheet"], [3, "profile"], [4, "ads"], [5, "trackers"], [6, "scripts"]]) {
        const cell = body.lastElementChild.cells[index];
        cell.prepend(element("span", {className: "mobile-label", text: t(key)}));
      }
    }
    bodyHolder.replaceChildren(scroll);
  }
  filter.oninput = () => { search = filter.value; draw(); };
  draw();
}

function inventory(panel) {
  const {state} = model;
  if (view === "rules") {
    if (!state.rules.length) return panel.append(empty("emptyRules", "network", lockedButton("newRule", "plus", ruleDialog)));
    const {scroll, body} = table(["destination", "host", "resource", "action", ""]);
    for (const item of state.rules) {
      row(body, [item.domain, item.site || t("allSites"), t(item.type), pill(item.action),
        lockedButton("remove", "trash", () => edit("deleteRule", {id: item.id}), "quiet icon-only danger")]);
    }
    return panel.append(scroll);
  }
  if (view === "pages") {
    const pages = Object.entries(state.pages).sort();
    if (!pages.length) return panel.append(empty("emptyPages", "grid"));
    const {scroll, body} = table(["url", "profile", "cosmetic", "selectors", ""]);
    for (const [key, page] of pages) {
      const address = page.original || key;
      const link = element("a", {text: address, className: "multi-line"});
      link.href = address;
      link.target = "_blank";
      link.rel = "noopener noreferrer";
      const cosmetic = select([["", t("inherit")], ["true", t("on")], ["false", t("off")]],
        page.cosmetic == null ? "" : String(page.cosmetic), t("cosmetic"));
      cosmetic.disabled = privateMode || page.paused;
      cosmetic.onchange = () => edit("page", {key, cosmetic: cosmetic.value === "" ? null : cosmetic.value === "true"});
      row(body, [link, page.paused ? pill("paused") : pill("inherit"), cosmetic, String(page.hidden.length),
        lockedButton("remove", "trash", () => {
          if (window.confirm(t("confirmPage"))) edit("deletePage", {key});
        }, "quiet icon-only danger")]);
    }
    return panel.append(scroll);
  }
  const sites = Object.entries(state.sites).sort();
  if (!sites.length) return panel.append(empty("emptySites", "shield", lockedButton("newSite", "plus", () => siteDialog())));
  const {scroll, body} = table(["host", "sheet", "profile", "features", "confirmExternal", ""]);
  for (const [name, site] of sites) {
    const controls = element("div", {className: "actions"});
    for (const feature of Policy.features) {
      const field = select([["", t("inherit")], ["true", t("on")], ["false", t("off")]],
        Object.hasOwn(site.controls, feature) ? String(site.controls[feature]) : "", t(feature));
      field.disabled = privateMode;
      field.onchange = () => edit("site", {host: name, feature, value: field.value === "" ? null : field.value === "true"});
      controls.append(labelFor(t(feature), field));
    }
    const operations = element("div", {className: "actions"});
    const confirmExternal = element("input");
    confirmExternal.type = "checkbox";
    confirmExternal.checked = site.confirmExternal === true;
    confirmExternal.disabled = privateMode;
    confirmExternal.setAttribute("aria-label", `${name} · ${t("confirmExternal")}`);
    confirmExternal.onchange = () => edit("site", {host: name, confirmExternal: confirmExternal.checked});
    operations.append(lockedButton("edit", "edit", () => siteDialog(name), "quiet icon-only"),
      lockedButton("remove", "trash", () => {
        if (window.confirm(t("confirmSite"))) edit("deleteSite", {host: name});
      }, "quiet icon-only danger"));
    row(body, [name, state.sheets.find(sheet => sheet.id === site.sheet)?.name || t("inherit"),
      pill(Policy.resolve(state, name).profile), controls, confirmExternal, operations]);
  }
  panel.append(scroll);
}

function filterPanel(panel) {
  const {filter} = model;
  panel.classList.add("filter-panel");
  const active = element("section", {className: "filter-section"});
  const counts = element("div", {className: "actions"});
  for (const key of ["ads", "trackers"]) {
    const counter = element("div", {className: "filter-count"});
    counter.append(element("div", {text: t(key), className: "muted"}),
      element("strong", {text: t("filterDomains", filter[key])}));
    counts.append(counter);
  }
  active.append(element("h2", {text: filter.version ? t("appliedVersion", filter.version) : t("bundledFilters")}), counts);
  if (filter.reduced) active.append(element("p", {text: t("reducedFilters"), className: "muted"}));
  if (filter.recovery) active.append(element("p", {text: t(filter.recovery), className: "muted"}));
  const publisher = element("section", {className: "filter-section"});
  const actions = element("div", {className: "actions"});
  if (filter.source) {
    publisher.append(element("h2", {text: t("filterSource")}), element("div", {text: filter.source.id}));
    const fingerprint = element("div", {className: "filter-fingerprint"});
    fingerprint.append(element("span", {className: "muted", text: t("fingerprint")}),
      element("code", {text: filter.source.fingerprint}));
    publisher.append(fingerprint);
    actions.append(lockedButton("installFilter", "plus", () => pickFile("filter"), "primary"));
    if (filter.canRollback) actions.append(lockedButton("rollbackFilter", "refresh", () => {
      if (window.confirm(t("confirmRollback"))) changeFilter("rollback");
    }));
    actions.append(lockedButton("clearSource", "trash", () => {
      if (window.confirm(t("confirmClearSource"))) changeFilter("clear");
    }, "quiet danger"));
  } else {
    publisher.append(element("h2", {text: t("filterSource")}));
    actions.append(lockedButton("trustSource", "plus", publisherDialog, "primary"));
  }
  publisher.append(actions);
  panel.append(active, publisher);
  if (!filter.source) return;

  const updates = element("section", {className: "filter-section"});
  updates.append(element("h2", {text: t("feedSettings")}));
  if (filter.feed) {
    const address = element("div", {className: "filter-url", text: filter.feed.url});
    updates.append(address);
    if (filter.feed.automatic) updates.append(element("p", {
      className: "muted", text: t(filter.alarmAvailable ? "feedAutomatic" : "scheduleFailed")
    }));
  } else updates.append(element("p", {className: "muted", text: t("feedNotSet")}));
  const options = element("div", {className: "actions"});
  if (filter.feed) {
    const check = lockedButton(checking ? "checkingFeed" : "checkNow", "refresh", checkNow, "primary");
    check.disabled ||= checking;
    options.append(check);
  }
  options.append(lockedButton("feedSettings", "edit", feedDialog));
  updates.append(options);
  if (filter.lastCheck) {
    const {at, result} = filter.lastCheck;
    const details = element("div", {className: "filter-check", text:
      `${t("lastCheck")} · ${new Date(at).toLocaleString(document.documentElement.lang)}`});
    details.append(element("p", {
      text: t(result), className: ["feedApplied", "feedCurrent"].includes(result) ? "muted" : "filter-error"
    }));
    updates.append(details);
  }
  panel.append(updates);
}

function render() {
  if (!model) return;
  if (!views.some(([id]) => id === view) && !currentSheet()) view = "all";
  navigation();
  const sheet = currentSheet();
  const isInventory = ["sites", "pages", "rules", "filters"].includes(view);
  const heading = $("#heading");
  heading.textContent = sheet?.name || t(view === "all" ? "bookmarks" : view);
  document.title = `${heading.textContent} · WebShield`;
  const global = profiles(model.state.profile);
  global.disabled = privateMode;
  global.onchange = () => edit("global", {profile: global.value});
  $("#default-field").replaceChildren(labelFor(t("global"), global));
  $("#network-status").textContent = t("ruleCount", model.ruleCount);
  $("#subheading").textContent = "";
  const actions = $("#heading-actions");
  actions.replaceChildren();
  if (isInventory) {
    actions.append(info({rules: "ruleHint", pages: "pageHint", sites: "siteHint", filters: "filterUpdateHint"}[view]));
    const primary = view === "rules" ? lockedButton("newRule", "plus", ruleDialog, "primary")
      : view === "sites" ? lockedButton("newSite", "plus", () => siteDialog(), "primary") : null;
    if (primary) actions.append(primary);
  } else {
    if (sheet) {
      actions.append(info("sheetPolicy"), pill(sheet.profile),
        lockedButton("edit", "edit", () => sheetDialog(sheet), "quiet icon-only"),
        lockedButton("remove", "trash", async () => {
          if (window.confirm(t("confirmSheet")) && await edit("deleteSheet", {id: sheet.id})) navigate("all");
        }, "quiet icon-only danger"));
    }
    actions.append(lockedButton("add", "plus", () => bookmarkDialog(), "primary"));
  }
  const panel = element("section", {className: "panel"});
  $("#collection").replaceChildren(panel);
  if (view === "filters") filterPanel(panel);
  else if (isInventory) inventory(panel);
  else bookmarks(panel);
}

UI.translate();
$("#new-sheet").onclick = () => sheetDialog();
$("#dialog-close").onclick = $("#dialog-cancel").onclick = () => $("#dialog").close();
$("#dialog-form").onsubmit = async event => {
  event.preventDefault();
  const submit = $("#dialog-save");
  submit.disabled = true;
  try { if (await dialogSave?.()) $("#dialog").close(); }
  finally { submit.disabled = false; }
};
$("#export-json").onclick = () => {
  if (!model) return;
  const data = new Blob([JSON.stringify(model.state, null, 2)], {type: "application/json"});
  const link = element("a");
  link.href = URL.createObjectURL(data);
  link.download = "WebShield-backup.json";
  link.click();
  setTimeout(() => URL.revokeObjectURL(link.href), 1000);
};

const file = $("#file");
function pickFile(type) {
  file.value = "";
  file.accept = type === "html" ? ".html,.htm,text/html" : ".json,application/json";
  file.dataset.kind = type;
  file.click();
}
$("#import-html").onclick = () => pickFile("html");
$("#import-json").onclick = () => pickFile("json");
file.onchange = async () => {
  if (privateMode || !file.files[0]) return;
  const source = file.files[0];
  const fileLimit = file.dataset.kind === "filter" ? model.filter.maxBytes : 4 * 1024 * 1024;
  if (source.size > fileLimit) return announce("limit", "#status", true);
  try {
    if (file.dataset.kind === "filter") {
      const text = new TextDecoder("utf-8", {fatal: true}).decode(await source.arrayBuffer());
      await changeFilter("install", {release: text});
      return;
    }
    const text = await source.text();
    if (file.dataset.kind === "json") {
      const state = JSON.parse(text);
      if (window.confirm(t("confirmRestore"))) await edit("restore", {state});
      return;
    }
    const contents = element("template");
    contents.innerHTML = text;
    const items = Array.from(contents.content.querySelectorAll("a[href]"), anchor => ({
      url: anchor.getAttribute("href"), title: anchor.textContent
    }));
    if (!items.some(item => Policy.webURL(item.url))) return announce("invalid", "#status", true);
    await edit("importBookmarks", {items, sheet: currentSheet()?.id || ""});
  } catch {
    announce("invalid", "#status", true);
  }
};

browser.storage.onChanged.addListener((changes, area) => {
  const updated = changes.webShieldSettings?.newValue;
  if (area !== "local" || !updated?.state || updated.pending || saving || !model) return;
  send({kind: "read"}).then(latest => { model = latest; render(); }).catch(() => {});
});

(async () => {
  try {
    const tab = await browser.tabs.getCurrent();
    privateMode = tab?.incognito === true || browser.extension?.inIncognitoContext === true;
    model = await send({kind: "read"});
    for (const name of ["#new-sheet", "#import-html", "#import-json"]) $(name).disabled = privateMode;
    if (privateMode) announce("privateMode");
    const targetSite = new URLSearchParams(location.search).get("site");
    if (targetSite && Policy.host(targetSite) === targetSite) {
      view = "sites";
      render();
      if (!privateMode) siteDialog(targetSite);
    } else render();
  } catch (error) {
    announce(error.message, "#status", true);
  }
})();
