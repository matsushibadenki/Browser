(() => {
  "use strict";

  const pageCSS = new CSSStyleSheet();
  document.adoptedStyleSheets = [...document.adoptedStyleSheets, pageCSS];
  let refreshID = 0;
  let choosing = false;
  let confirmExternal = false;
  let navigationAllows = new Set();

  async function refresh() {
    const version = ++refreshID;
    try {
      const response = await browser.runtime.sendMessage({kind: "pagePolicy", url: location.href});
      if (version !== refreshID || !response?.ok) return;
      confirmExternal = response.value.confirmExternal;
      navigationAllows = new Set(response.value.navigationAllows);
      pageCSS.replaceSync("");
      for (const selector of response.value.selectors) {
        if (typeof selector !== "string" || /[{};\r\n]/.test(selector)) continue;
        try { pageCSS.insertRule(`${selector} { display: none !important; }`, pageCSS.cssRules.length); }
        catch { /* A selector may be unsupported by the browser. */ }
      }
    } catch { /* The document may outlive the extension. */ }
  }

  browser.storage.onChanged.addListener((changes, area) => {
    if (area === "local" && changes.webShieldSettings && !changes.webShieldSettings.newValue?.pending) refresh();
  });
  window.navigation?.addEventListener("currententrychange", refresh);
  window.addEventListener("popstate", refresh);
  window.addEventListener("pageshow", event => { if (event.persisted) refresh(); });
  refresh();

  function confirmDestination(event, rawURL) {
    const destination = ShieldPolicy.externalDestination(rawURL, document.baseURI, location);
    if (!destination || navigationAllows.has(destination)) return;
    const deliberate = event.isTrusted && (event.type !== "submit" || navigator.userActivation?.isActive !== false);
    if (deliberate && window.confirm(browser.i18n.getMessage("confirmExternalNavigation", destination))) return;
    event.preventDefault();
    event.stopImmediatePropagation();
  }

  function guardLink(event) {
    if (!confirmExternal || !event.cancelable || event.defaultPrevented ||
      (event.type === "click" ? event.button !== 0 : event.button !== 1)) return;
    const link = event.composedPath().find(node => node instanceof Element && node.matches("a, area"));
    const href = link?.getAttribute("href") ?? link?.getAttributeNS("http://www.w3.org/1999/xlink", "href");
    confirmDestination(event, href);
  }

  window.addEventListener("click", guardLink, true);
  window.addEventListener("auxclick", guardLink, true);
  window.addEventListener("submit", event => {
    if (!confirmExternal || !event.cancelable || event.defaultPrevented || !(event.target instanceof HTMLFormElement)) return;
    const form = event.target;
    const submitter = event.submitter;
    const method = (submitter?.getAttribute("formmethod") ?? form.getAttribute("method"))?.toLowerCase();
    if (method === "dialog") return;
    const action = (submitter?.getAttribute("formaction") ?? form.getAttribute("action"))?.trim();
    if (action) confirmDestination(event, action);
  }, true);

  function selectorFor(target) {
    const parts = [];
    for (let node = target; node && node !== document.body; node = node.parentElement) {
      const id = node.id ? `#${CSS.escape(node.id)}` : "";
      const tag = CSS.escape(node.localName);
      if (id && !/[{};]/.test(id) && document.querySelectorAll(id).length === 1) {
        parts.unshift(id);
        return parts.join(" > ");
      }
      const siblings = Array.from(node.parentElement?.children || []).filter(item => item.localName === node.localName);
      parts.unshift(siblings.length > 1 ? `${tag}:nth-of-type(${siblings.indexOf(node) + 1})` : tag);
    }
    return parts.length ? ["body", ...parts].join(" > ") : "";
  }

  function startPicker(label) {
    if (choosing || !document.body) return Promise.resolve("");
    choosing = true;
    return new Promise(resolve => {
      const overlay = document.createElement("div");
      // The host and its overlay are visually isolated from the visited page.
      const shadow = overlay.attachShadow({mode: "closed"});
      const css = new CSSStyleSheet();
      css.replaceSync(`
        :host { all: initial !important; position: fixed !important; inset: 0 !important;
          z-index: 2147483647 !important; width: auto !important; height: auto !important;
          pointer-events: auto !important; cursor: crosshair !important; }
        .label { position: fixed; left: 50%; top: 16px; transform: translateX(-50%);
          max-width: calc(100vw - 32px); padding: 9px 16px; border-radius: 9px;
          color: white; background: #143e32; font: 600 13px system-ui; box-shadow: 0 4px 22px #0003;
          pointer-events: none; }
        .box { position: fixed; background: #57d4a440; outline: 2px solid #1f9b72; pointer-events: none; }
        .box[hidden] { display: none; }
      `);
      shadow.adoptedStyleSheets = [css];
      const box = document.createElement("div");
      box.className = "box";
      box.hidden = true;
      const tip = document.createElement("div");
      tip.className = "label";
      tip.textContent = label;
      shadow.append(box, tip);
      document.documentElement.append(overlay);

      function targetAt(event) {
        return document.elementsFromPoint(event.clientX, event.clientY)
          .find(element => element !== overlay && element !== document.body && element !== document.documentElement);
      }

      function finish(selector) {
        if (!choosing) return;
        choosing = false;
        clearTimeout(timeout);
        document.removeEventListener("keydown", stop, true);
        overlay.remove();
        resolve(selector);
      }
      function stop(event) {
        if (event.key === "Escape" && event.isTrusted) {
          event.stopImmediatePropagation();
          finish("");
        }
      }

      overlay.addEventListener("pointermove", event => {
        const target = targetAt(event);
        box.hidden = !target;
        if (!target) return;
        const rect = target.getBoundingClientRect();
        Object.assign(box.style, {left: `${rect.left}px`, top: `${rect.top}px`,
          width: `${rect.width}px`, height: `${rect.height}px`});
      });
      overlay.addEventListener("click", event => {
        if (!event.isTrusted) return;
        event.preventDefault();
        event.stopImmediatePropagation();
        const target = targetAt(event);
        if (target) finish(selectorFor(target));
      });
      document.addEventListener("keydown", stop, true);
      const timeout = setTimeout(() => finish(""), 60000);
    });
  }

  function pickerFeedback(text) {
    const host = document.createElement("div");
    const shadow = host.attachShadow({mode: "closed"});
    const css = new CSSStyleSheet();
    css.replaceSync(`
      :host { all: initial !important; position: fixed !important; left: 16px !important; top: 16px !important;
        z-index: 2147483647 !important; pointer-events: none !important; }
      div { padding: 8px 12px; border-radius: 8px; color: white; background: #143e32; font: 600 13px system-ui; }
    `);
    shadow.adoptedStyleSheets = [css];
    const badge = document.createElement("div");
    badge.setAttribute("role", "status");
    badge.textContent = text;
    shadow.append(badge);
    document.documentElement.append(host);
    setTimeout(() => host.remove(), 2200);
  }

  function observations() {
    const domain = location.hostname;
    const groups = new Map();
    for (const entry of performance.getEntriesByType("resource")) {
      let url;
      try { url = new URL(entry.name); } catch { continue; }
      if (!["http:", "https:"].includes(url.protocol) || url.hostname === domain) continue;
      const types = groups.get(url.hostname) || new Set();
      types.add(entry.initiatorType);
      groups.set(url.hostname, types);
      if (groups.size >= 80) break;
    }
    return [...groups].map(([host, types]) => ({host, types: [...types]}));
  }

  browser.runtime.onMessage.addListener((message, sender, reply) => {
    if (sender.id !== browser.runtime.id) return false;
    if (message?.kind === "observe") {
      reply({url: location.origin + location.pathname, results: observations()});
      return false;
    }
    if (message?.kind === "pick") {
      if (location.origin + location.pathname !== message.key) {
        reply(false);
        return false;
      }
      if (choosing || !document.body) {
        reply(false);
        return false;
      }
      startPicker(message.label).then(async selector => {
        if (!selector || location.origin + location.pathname !== message.key) return;
        try {
          const response = await browser.runtime.sendMessage({
            kind: "picked", url: location.href, key: message.key, selector, scope: message.scope
          });
          pickerFeedback(response?.ok ? message.saved : message.failed);
        } catch { pickerFeedback(message.failed); }
      });
      reply(true);
    }
    return false;
  });
})();
