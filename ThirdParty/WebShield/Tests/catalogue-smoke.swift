import AppKit
import Network
import WebKit

struct CatalogueFailure: Error, CustomStringConvertible {
    let description: String
    init(_ description: String) { self.description = description }
}

@MainActor
final class CatalogueRunner: NSObject, NSApplicationDelegate {
    var controller: WKWebExtensionController!
    var manager: WKWebView!
    var site: WKWebView!

    func applicationDidFinishLaunching(_ notification: Notification) {
        Task {
            do {
                try await run()
                exit(0)
            } catch {
                print("FAIL: \(error)")
                exit(1)
            }
        }
    }

    func run() async throws {
        let args = CommandLine.arguments
        guard args.count == 4, let portNumber = UInt16(args[3]),
              let port = NWEndpoint.Port(rawValue: portNumber) else { throw CatalogueFailure("Invalid arguments") }
        let store = WKWebsiteDataStore.nonPersistent()
        var proxy = ProxyConfiguration(httpCONNECTProxy: .hostPort(host: "127.0.0.1", port: port))
        proxy.allowFailover = false
        store.proxyConfigurations = [proxy]
        let settings = WKWebExtensionController.Configuration.nonPersistent()
        settings.defaultWebsiteDataStore = store
        controller = WKWebExtensionController(configuration: settings)
        let bundle = try await WKWebExtension(resourceBaseURL: URL(fileURLWithPath: args[1]))
        let context = WKWebExtensionContext(for: bundle)
        for permission in bundle.requestedPermissions { context.setPermissionStatus(.grantedExplicitly, for: permission) }
        for pattern in bundle.requestedPermissionMatchPatterns { context.setPermissionStatus(.grantedExplicitly, for: pattern) }
        try controller.load(context)
        guard let extensionConfiguration = context.webViewConfiguration else { throw CatalogueFailure("No extension configuration") }
        manager = WKWebView(frame: .zero, configuration: extensionConfiguration)
        let websiteConfiguration = WKWebViewConfiguration()
        websiteConfiguration.webExtensionController = controller
        websiteConfiguration.websiteDataStore = store
        site = WKWebView(frame: CGRect(x: 0, y: 0, width: 800, height: 600), configuration: websiteConfiguration)
        manager.load(URLRequest(url: context.baseURL.appendingPathComponent("manager.html")))
        _ = try await wait(for: manager, """
          document.querySelector('#network-status')?.textContent ? true : null
          """)

        let data = try Data(contentsOf: URL(fileURLWithPath: args[2]))
        guard let fixture = try JSONSerialization.jsonObject(with: data) as? [String: Any],
              let variants = fixture["variants"] as? [[String: Any]],
              let expected = fixture["expected"] as? [[String: Any]] else { throw CatalogueFailure("Invalid fixture") }
        let blocked = Set(expected.filter { $0["blocked"] as? Bool == true }.compactMap { $0["id"] as? String })
        let allowed = Set(expected.filter { $0["blocked"] as? Bool == false }.compactMap { $0["id"] as? String })
        guard !blocked.isEmpty, !allowed.isEmpty else { throw CatalogueFailure("Empty expectation") }

        for (index, variant) in variants.enumerated() {
            guard let name = variant["name"] as? String, let rules = variant["rules"] as? [[String: Any]] else {
                throw CatalogueFailure("Invalid candidate")
            }
            let count = try await manager.callAsyncJavaScript("""
              const api = browser.declarativeNetRequest;
              const existing = await api.getDynamicRules();
              await api.updateDynamicRules({removeRuleIds: existing.map(rule => rule.id), addRules: rules});
              return (await api.getDynamicRules()).length;
              """, arguments: ["rules": rules], in: nil, contentWorld: .page)
            let merchant = try await results(host: "merchant-fixture.test", run: index)
            let misses = blocked.filter { merchant[$0] == true }.sorted()
            let falsePositives = allowed.filter { merchant[$0] != true }.sorted()
            if name == "unfiltered" && (merchant.count != expected.count || merchant.values.contains(false)) {
                throw CatalogueFailure("Unfiltered control could not load all fixtures")
            }
            if name == "endpoint candidate" && (!misses.isEmpty || !falsePositives.isEmpty) {
                throw CatalogueFailure("The selected candidate regressed the catalogue fixture")
            }
            if name == "endpoint candidate with a site exception" {
                let analytics = blocked.subtracting(["google-ad", "yads", "index-ad"])
                guard analytics.allSatisfy({merchant[$0] == true}), falsePositives.isEmpty,
                      blocked.subtracting(analytics).allSatisfy({merchant[$0] == false}) else {
                    throw CatalogueFailure("The site exception affected the wrong resource")
                }
                let other = try await results(host: "other-fixture.test", run: index)
                guard blocked.allSatisfy({other[$0] == false}), allowed.allSatisfy({other[$0] == true}) else {
                    throw CatalogueFailure("The site exception leaked to a different site")
                }
                print("\(name): rules=\(count ?? "?"), allowed trackers=\(analytics.count), other site unchanged")
            } else {
                print("\(name): rules=\(count ?? "?"), missed=\(misses), overblocked=\(falsePositives)")
            }
        }
        guard context.errors.isEmpty else { throw CatalogueFailure("WebKit errors: \(context.errors)") }
    }

    func results(host: String, run: Int) async throws -> [String: Bool] {
        site.load(URLRequest(url: URL(string: "http://\(host)/suite?run=\(run)")!, cachePolicy: .reloadIgnoringLocalCacheData))
        let value = try await wait(for: site, """
          location.hostname === '\(host)' && location.search === '?run=\(run)' ? window.fixtureResults ?? null : null
          """)
        guard let results = value as? [String: Bool] else { throw CatalogueFailure("Invalid fixture results") }
        return results
    }

    func wait(for view: WKWebView, _ script: String) async throws -> Any {
        for _ in 0..<80 {
            if let value = try? await view.evaluateJavaScript(script), !(value is NSNull) { return value }
            try await Task.sleep(for: .milliseconds(100))
        }
        throw CatalogueFailure("No fixture results at \(String(describing: view.url)): \(script)")
    }
}

MainActor.assumeIsolated {
    let app = NSApplication.shared
    let runner = CatalogueRunner()
    app.delegate = runner
    DispatchQueue.main.asyncAfter(deadline: .now() + 55) { print("TIMEOUT"); exit(1) }
    app.run()
}
