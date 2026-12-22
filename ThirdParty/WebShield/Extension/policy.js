(() => {
  "use strict";

  const profiles = {
    off:      {ads: false, trackers: false, scripts: false, cosmetic: false},
    lite:     {ads: false, trackers: true,  scripts: false, cosmetic: false},
    standard: {ads: true,  trackers: true,  scripts: false, cosmetic: true},
    strict:   {ads: true,  trackers: true,  scripts: true,  cosmetic: true}
  };
  const features = Object.keys(profiles.standard);
  const limits = {sheets: 50, bookmarks: 2000, rules: 250, selectors: 30, navigationAllows: 64, pages: 200, sites: 200};
  const originalDestinations = {
    ads: [
      "2mdn.net", "adform.net", "adnxs.com", "adroll.com", "adsrvr.org", "ads-twitter.com",
      "ads.yahoo.com", "adservice.google.com", "advertising.com", "amazon-adsystem.com",
      "bidswitch.net", "casalemedia.com", "contextweb.com", "criteo.com", "criteo.net",
      "doubleclick.net", "googlesyndication.com", "googleadservices.com", "inmobi.com",
      "lijit.com", "media.net", "openx.net", "outbrain.com", "pubmatic.com", "rubiconproject.com",
      "sharethrough.com", "smartadserver.com", "spotxchange.com", "taboola.com", "teads.tv",
      "triplelift.com", "yieldmo.com"
    ],
    trackers: [
      "ads.linkedin.com", "analytics.yahoo.com", "bat.bing.com", "bluekai.com", "branch.io",
      "clarity.ms", "clicktale.net", "connect.facebook.net", "demdex.net", "everesttech.net",
      "fullstory.com", "google-analytics.com", "googletagmanager.com", "heapanalytics.com",
      "hotjar.com", "hotjar.io", "imrworldwide.com", "mathtag.com", "mixpanel.com", "mouseflow.com",
      "newrelic.com", "nr-data.net", "omtrdc.net", "quantserve.com", "scorecardresearch.com",
      "segment.io", "segment.com", "statcounter.com", "webtrends.com"
    ]
  };
  const destinations = {
    ads: [
      ...originalDestinations.ads, "3lift.com", "ad.jp.ap.valuecommerce.com", "ad-stir.com",
      "ad-generation.jp", "ad.a8.net", "amz-ad.a8.net", "googletagservices.com", "js-sec.indexww.com",
      "microad.jp", "serving-sys.com", "yads.c.yimg.jp"
    ],
    trackers: [
      ...originalDestinations.trackers,
      "b-code.liadm.com", "cdn.usefathom.com", "gc.zgo.at", "plausible.io",
      "webantenna.info", "www.facebook.com"
    ]
  };
  const resources = ["sub_frame", "stylesheet", "image", "font", "xmlhttprequest", "ping", "media", "websocket", "other"];
  const scriptRequests = ["script", "xmlhttprequest"];
  const eventRequests = ["image", "xmlhttprequest", "ping", "other"];
  const trackingEndpoints = {
    "connect.facebook.net": [
      {path: "/[a-z][a-z]_[A-Z][A-Z]/fbevents\\.js([?].*)?$", types: scriptRequests},
      {path: "/signals/config/", types: scriptRequests}
    ],
    "plausible.io": [
      {path: "/js/", types: scriptRequests},
      {path: "/api/event/?([?].*)?$", types: eventRequests}
    ],
    "www.facebook.com": [
      {path: "/tr/?([?].*)?$", types: eventRequests}
    ]
  };
  // Signed domain lists cannot widen these endpoint rules or cover consent hosts by accident.
  const scopedDomains = [...Object.keys(trackingEndpoints), "onetrust.io"];
  const resourceChoices = ["any", "script", "image", "media", "font", "sub_frame", "xmlhttprequest", "websocket"];
  const pageSelectors = [".adsbygoogle", "[data-ad-client][data-ad-slot]", "[data-ad-format][data-ad-slot]"];

  const initial = () => ({
    version: 1, profile: "standard", sheets: [], bookmarks: [], sites: {}, pages: {}, rules: []
  });

  function webURL(value, assumeHTTPS = false) {
    if (typeof value !== "string" || value.length > 4000) return null;
    try {
      const input = value.trim();
      if (!input) return null;
      const url = new URL(assumeHTTPS && !input.includes("://") ? `https://${input}` : input);
      if (!["https:", "http:"].includes(url.protocol) || url.username || url.password) return null;
      return url;
    } catch {
      return null;
    }
  }

  function host(value) {
    if (typeof value !== "string") return "";
    const raw = value.trim().toLowerCase().replace(/\.$/, "");
    if (!raw || /[\s/:?#@%\\]/.test(raw)) return "";
    const url = webURL(raw, true);
    const name = url?.hostname || "";
    return name.length <= 253 && name.split(".").every(label => /^[a-z0-9](?:[a-z0-9-]{0,61}[a-z0-9])?$/.test(label)) ? name : "";
  }

  const pageKey = url => url.origin + url.pathname;
  // WebKit matches the top-frame URL of allowAllRequests case-insensitively.
  const pauseKey = url => pageKey(url).toLowerCase();
  const isDomain = (name, domain) => name === domain || name.endsWith(`.${domain}`);
  const validProfile = value => Object.hasOwn(profiles, value);
  const depth = name => name ? name.split(".").length : 0;

  function externalDestination(rawURL, base, source) {
    if (typeof rawURL !== "string") return "";
    try {
      const target = new URL(rawURL, base);
      if (!["https:", "http:"].includes(target.protocol)) return "";
      const destination = target.hostname.replace(/\.$/, "");
      return destination !== source.hostname.replace(/\.$/, "") ? destination : "";
    } catch {
      return "";
    }
  }

  function confirmsExternalNavigation(state, url) {
    const name = host(url.hostname);
    return !state.pages[pauseKey(url)]?.paused && Object.hasOwn(state.sites, name) &&
      state.sites[name].confirmExternal === true;
  }

  function resolve(state, name) {
    const parts = name ? name.split(".") : [];
    let profile = state.profile;
    let source = "";
    let controls = {...profiles[profile]};
    for (let index = parts.length - 1; index >= 0; index--) {
      const domain = parts.slice(index).join(".");
      const site = Object.hasOwn(state.sites, domain) ? state.sites[domain] : null;
      if (!site) continue;
      const sheet = state.sheets.find(item => item.id === site.sheet);
      if (site.profile || sheet?.profile) {
        profile = site.profile || sheet.profile;
        controls = {...profiles[profile]};
        source = domain;
      }
      if (Object.keys(site.controls).length) {
        controls = {...controls, ...site.controls};
        source = domain;
      }
    }
    return {profile, controls, source};
  }

  function pageStyle(state, url) {
    const name = host(url.hostname);
    const page = state.pages[pageKey(url)];
    if (state.pages[pauseKey(url)]?.paused) return [];
    const hidden = [];
    if (page?.cosmetic ?? resolve(state, name).controls.cosmetic) hidden.push(...pageSelectors);
    for (const [domain, site] of Object.entries(state.sites)) {
      if (isDomain(name, domain)) hidden.push(...site.hidden);
    }
    hidden.push(...(page?.hidden || []));
    return [...new Set(hidden)];
  }

  const regexEscape = value => value.replace(/[.*+?^${}()|[\]\\]/g, "\\$&");

  function networkRules(state, catalogue = destinations, endpoints = trackingEndpoints) {
    const result = [];
    function rule(type, priority, condition) {
      result.push({id: result.length + 1, priority, action: {type}, condition});
    }

    const sites = Object.keys(state.sites).sort((a, b) => depth(a) - depth(b) || a.localeCompare(b, "en"));
    for (const name of ["", ...sites]) {
      const priority = 1 + depth(name) * 3;
      const scope = name ? {domains: [name]} : {};
      const active = resolve(state, name).controls;
      const parent = name ? resolve(state, name.split(".").slice(1).join(".")).controls : profiles.off;
      const scriptsChanged = active.scripts !== parent.scripts;
      if (scriptsChanged) {
        rule(active.scripts ? "block" : "allow", priority, {
          ...scope, domainType: "thirdParty", resourceTypes: ["script"], urlFilter: "*"
        });
      }
      for (const [category, domains] of Object.entries(catalogue)) {
        const types = active[category] === parent[category] ? [] : [...resources];
        if (!active.scripts && (scriptsChanged ? active[category] : active[category] !== parent[category])) types.push("script");
        if (!types.length) continue;
        for (const domain of domains) {
          const action = active[category] ? "block" : "allow";
          const base = {...scope, domainType: "thirdParty"};
          const filters = category === "trackers" && Object.hasOwn(endpoints, domain) ? endpoints[domain] : null;
          if (!filters) {
            rule(action, priority + 1, {...base, resourceTypes: types, urlFilter: `||${domain}^`});
            continue;
          }
          const origin = `^https?://${regexEscape(domain)}\\.?(:[0-9]+)?`;
          for (const filter of filters) {
            const resourceTypes = types.filter(type => filter.types.includes(type));
            if (resourceTypes.length) rule(action, priority + 1, {
              ...base, resourceTypes, regexFilter: origin + filter.path, isUrlFilterCaseSensitive: true
            });
          }
        }
      }
    }

    for (const item of [...state.rules].sort((a, b) => a.id.localeCompare(b.id, "en"))) {
      const scope = item.site ? {domains: [item.site]} : {};
      rule(item.action, 1000 + depth(item.site) * 3 + (item.type === "any" ? 0 : 1), {
        ...scope,
        urlFilter: `||${item.domain}^`,
        resourceTypes: item.type === "any" ? ["script", ...resources] : [item.type]
      });
    }
    for (const [key, page] of Object.entries(state.pages).sort()) {
      if (page.paused) {
        // WebKit treats a main-frame allowAllRequests filter as a top-frame URL condition.
        rule("allowAllRequests", 2000, {regexFilter: `^${regexEscape(key)}([?#].*)?$`,
          resourceTypes: ["main_frame"]});
      }
    }
    return result;
  }

  globalThis.ShieldPolicy = {
    profiles, features, limits, destinations, originalDestinations, initial, webURL, host, pageKey, pauseKey, isDomain,
    validProfile, resolve, pageStyle, networkRules, resourceChoices, externalDestination, confirmsExternalNavigation,
    scopedDomains
  };
})();
