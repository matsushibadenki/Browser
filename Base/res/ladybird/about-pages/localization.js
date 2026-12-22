(() => {
    const data = document.getElementById("browser-interface-catalog");
    const catalog = JSON.parse(data?.textContent || "{}");
    document.documentElement.lang = data?.dataset.locale || "en";

    // English source strings are the fallback. Interpolate after translation so languages can reorder arguments.
    globalThis.browserText = (source, ...values) => {
        const message = Object.hasOwn(catalog, source) ? catalog[source] : source;
        return values.length ? message.replace(/\{(\d+)\}/g, (match, index) => values[index] ?? match) : message;
    };

    function localizeMarkup(parent) {
        for (const node of parent.childNodes) {
            if (node.nodeType === Node.TEXT_NODE) {
                const source = node.data.trim().replace(/\s+/g, " ");
                if (Object.hasOwn(catalog, source))
                    node.data = node.data.replace(/\S[\s\S]*\S|\S/, () => catalog[source]);
                continue;
            }
            if (node.nodeType !== Node.ELEMENT_NODE || node.matches("script, style, svg, pre, code, [translate=no]"))
                continue;

            for (const attribute of ["title", "placeholder", "aria-label", "alt", "data-title"]) {
                const source = node.getAttribute(attribute);
                if (source && Object.hasOwn(catalog, source))
                    node.setAttribute(attribute, catalog[source]);
            }
            localizeMarkup(node instanceof HTMLTemplateElement ? node.content : node);
        }
    }

    // Translate authored markup only. Text rendered from browser data is handled by its owning component.
    if (Object.keys(catalog).length)
        document.addEventListener("DOMContentLoaded", () => localizeMarkup(document.documentElement), { once: true });
})();
