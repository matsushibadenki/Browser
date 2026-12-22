import AppKit
import WebKit

struct CheckFailure: Error, CustomStringConvertible {
    let description: String
    init(_ description: String) { self.description = description }
}

@MainActor
final class Tab: NSObject, WKWebExtensionTab {
    let view: WKWebView
    weak var browserWindow: FixtureWindow?
    init(_ view: WKWebView) { self.view = view }
    func url(for context: WKWebExtensionContext) -> URL? { view.url }
    func webView(for context: WKWebExtensionContext) -> WKWebView? { view }
    func window(for context: WKWebExtensionContext) -> (any WKWebExtensionWindow)? { browserWindow }
}

@MainActor
final class FixtureWindow: NSObject, WKWebExtensionWindow {
    var items: [Tab] = []
    var selectedTab: Tab?
    func tabs(for context: WKWebExtensionContext) -> [any WKWebExtensionTab] { items }
    func activeTab(for context: WKWebExtensionContext) -> (any WKWebExtensionTab)? { selectedTab }
}

@MainActor
final class Runner: NSObject, NSApplicationDelegate, WKUIDelegate, WKWebExtensionControllerDelegate {
    let site = "http://localhost:18796"
    var controller: WKWebExtensionController!
    var context: WKWebExtensionContext!
    var website: WKWebView!
    var manager: WKWebView!
    var window: NSWindow!
    var pageTab: Tab!
    var managerTab: Tab!
    let fixtureWindow = FixtureWindow()
    var confirmations: [String] = []
    var newTabs = 0

    func webExtensionController(_ controller: WKWebExtensionController,
                                openWindowsFor context: WKWebExtensionContext) -> [any WKWebExtensionWindow] {
        [fixtureWindow]
    }

    func webExtensionController(_ controller: WKWebExtensionController,
                                focusedWindowFor context: WKWebExtensionContext) -> (any WKWebExtensionWindow)? {
        fixtureWindow
    }

    func applicationDidFinishLaunching(_ notification: Notification) {
        Task { @MainActor in
            do {
                try await run()
                exit(0)
            } catch {
                print("FAIL: \(error) \(String(describing: context?.errors))")
                exit(1)
            }
        }
    }

    func webView(_ webView: WKWebView, runJavaScriptConfirmPanelWithMessage message: String,
                 initiatedByFrame frame: WKFrameInfo, completionHandler: @escaping (Bool) -> Void) {
        confirmations.append(message)
        completionHandler(false)
    }

    func webView(_ webView: WKWebView, createWebViewWith configuration: WKWebViewConfiguration,
                 for navigationAction: WKNavigationAction, windowFeatures: WKWindowFeatures) -> WKWebView? {
        newTabs += 1
        return nil
    }

    func run() async throws {
        let arguments = CommandLine.arguments
        let resources = URL(fileURLWithPath: arguments[1])
        let directory = URL(fileURLWithPath: arguments[2], isDirectory: true)
        let package = try await WKWebExtension(resourceBaseURL: resources)
        controller = WKWebExtensionController(configuration: .nonPersistent())
        controller.delegate = self
        context = WKWebExtensionContext(for: package)
        for permission in package.requestedPermissions { context.setPermissionStatus(.grantedExplicitly, for: permission) }
        for pattern in package.requestedPermissionMatchPatterns { context.setPermissionStatus(.grantedExplicitly, for: pattern) }
        try controller.load(context)

        guard let extensionConfiguration = context.webViewConfiguration else { throw CheckFailure("No extension configuration") }
        manager = WKWebView(frame: CGRect(x: 0, y: 0, width: 1130, height: 685), configuration: extensionConfiguration)
        let configuration = WKWebViewConfiguration()
        configuration.webExtensionController = controller
        website = WKWebView(frame: CGRect(x: 0, y: 0, width: 800, height: 510), configuration: configuration)
        website.uiDelegate = self
        pageTab = Tab(website)
        managerTab = Tab(manager)
        fixtureWindow.items = [pageTab, managerTab]
        fixtureWindow.selectedTab = managerTab
        pageTab.browserWindow = fixtureWindow
        managerTab.browserWindow = fixtureWindow
        controller.didOpenWindow(fixtureWindow)
        controller.didFocusWindow(fixtureWindow)
        controller.didOpenTab(pageTab)
        controller.didOpenTab(managerTab)

        window = NSWindow(contentRect: manager.frame, styleMask: [.titled, .closable], backing: .buffered, defer: false)
        window.contentView = manager
        window.orderFront(nil)
        try await load(manager, context.baseURL.appendingPathComponent("manager.html"))
        try await check(manager, "document.querySelector('#network-status').textContent.includes('80')")
        let network = try await manager.callAsyncJavaScript("""
          const dnr = browser.declarativeNetRequest;
          const rules = await dnr.getDynamicRules();
          return {
            limit: dnr.MAX_NUMBER_OF_DYNAMIC_RULES || dnr.MAX_NUMBER_OF_DYNAMIC_AND_SESSION_RULES || 0,
            ads: rules.some(rule => rule.condition.urlFilter === '||yads.c.yimg.jp^'),
            analytics: rules.some(rule => rule.condition.urlFilter === '||cdn.usefathom.com^')
          };
          """, arguments: [:], in: nil, contentWorld: .page) as? [String: Any]
        guard network?["ads"] as? Bool == true, network?["analytics"] as? Bool == true else {
            throw CheckFailure("Expanded catalogue was not loaded")
        }
        print("Active bundled rules: 80; limit exposed by WebKit: \(network?["limit"] ?? "unknown")")

        try await load(website, URL(string: site + "/checkout")!)
        try await check(website, "window.adResourceLoaded === true && window.accountReady && window.checkoutReady && window.deliveryReady")

        let pem = try String(contentsOf: directory.appendingPathComponent("public.pem"), encoding: .utf8)
        let first = try String(contentsOf: directory.appendingPathComponent("release-1.json"), encoding: .utf8)
        let second = try String(contentsOf: directory.appendingPathComponent("release-2.json"), encoding: .utf8)
        try await send(["kind": "filter", "action": "trust", "source": "test-publisher", "publicKey": pem])
        try await send(["kind": "filter", "action": "install", "release": first])
        try await load(website, URL(string: site + "/checkout?version=1")!)
        try await check(website, "window.adResourceLoaded !== true && window.accountReady && window.checkoutReady && window.deliveryReady")

        try await send(["kind": "edit", "action": "site", "data": ["host": "localhost", "feature": "ads", "value": false]])
        try await load(website, URL(string: site + "/checkout?site-allow")!)
        try await check(website, "window.adResourceLoaded === true && window.deliveryReady")
        try await load(website, URL(string: "http://[::1]:18796/checkout?other-site")!)
        try await check(website, "window.adResourceLoaded !== true && window.checkoutReady")
        let scoped = try await request(["kind": "read"])
        guard let scopedCount = scoped["ruleCount"] as? Int, scopedCount > 81 else { throw CheckFailure("Site override did not compile") }
        print("Rules with one site override: \(scopedCount)")
        try await send(["kind": "edit", "action": "site", "data": ["host": "localhost", "feature": "ads", "value": NSNull()]])
        try await send(["kind": "filter", "action": "install", "release": second])
        try await send(["kind": "edit", "action": "global", "data": ["profile": "lite"]])
        try await load(website, URL(string: site + "/checkout?version=2")!)
        try await check(website, "window.adResourceLoaded !== true && window.accountReady && window.checkoutReady && window.deliveryReady")

        let feed = "https://127.0.0.1:18796/update.json"
        _ = try await manager.evaluateJavaScript("document.querySelector('#views button:last-child').click()")
        try await check(manager, "document.querySelector('.filter-panel h2')?.textContent === UI.t('appliedVersion', 2)")
        _ = try await manager.evaluateJavaScript("""
          document.querySelector('.filter-section:last-child button:last-child').click();
          {
            const address = document.querySelector('#dialog-fields input[type=url]');
            address.value = '\(feed)';
            address.dispatchEvent(new Event('input'));
            document.querySelector('#dialog-fields input[type=checkbox]').checked = true;
            document.querySelector('#dialog-form').requestSubmit();
          }
          """)
        try await check(manager, "!document.querySelector('#dialog').open && document.querySelector('.filter-url')?.textContent === '\(feed)'")
        let alarm = try await manager.callAsyncJavaScript("""
          return (await browser.alarms.get('webShieldFilterUpdate'))?.scheduledTime > Date.now();
          """, arguments: [:], in: nil, contentWorld: .page)
        guard alarm as? Bool == true else { throw CheckFailure("Safari did not register the update alarm") }
        _ = try await manager.evaluateJavaScript("document.querySelector('.filter-section:last-child button.primary').click()")
        try await check(manager, "document.querySelector('.filter-error')?.textContent === UI.t('feedNetwork')")
        let checked = try await request(["kind": "read"])
        guard let delivery = checked["filter"] as? [String: Any],
              let status = delivery["lastCheck"] as? [String: Any],
              status["result"] as? String == "feedNetwork", delivery["version"] as? Int == 2 else {
            throw CheckFailure("Failed HTTPS check did not preserve version 2")
        }
        print("PASS: Safari registered the automatic check and preserved protection when HTTPS failed")
        window.setContentSize(CGSize(width: 320, height: 700))
        try await check(manager, "innerWidth === 320 && document.documentElement.scrollWidth <= innerWidth")

        try await send(["kind": "filter", "action": "rollback"])
        try await load(website, URL(string: site + "/checkout?rollback")!)
        try await check(website, "window.adResourceLoaded === true && window.accountReady && window.checkoutReady && window.deliveryReady")
        print("PASS: signed ad/tracker updates, site scripts remain available, rollback restores actual network behavior")

        window.contentView = website
        window.setContentSize(CGSize(width: 800, height: 510))
        window.makeKeyAndOrderFront(nil)
        try await saveExceptions(["127.0.0.1"])
        try await click("#account")
        try await check(website, "location.hostname === '127.0.0.1' && location.pathname === '/login'")
        try await load(website, URL(string: site + "/checkout?links")!)
        try await click("#checkout")
        try await check(website, "location.hostname === '127.0.0.1' && location.pathname === '/payment'")
        guard confirmations.isEmpty else { throw CheckFailure("An allowed login or payment prompted") }

        try await load(website, URL(string: site + "/checkout?unknown")!)
        try await click("#external")
        try await click("#newtab")
        guard confirmations.count == 2, confirmations.allSatisfy({$0.contains("news.localhost")}), newTabs == 0,
              website.url?.host == "localhost" else { throw CheckFailure("Unknown domain was not held at confirmation") }
        try await click("#internal")
        try await check(website, "location.hostname === 'localhost' && location.pathname === '/internal'")
        guard confirmations.count == 2 else { throw CheckFailure("Same host prompted") }

        try await saveExceptions([])
        try await click("#account")
        guard confirmations.count == 3, confirmations.last?.contains("127.0.0.1") == true,
              website.url?.host == "localhost" else { throw CheckFailure("Removing an exception did not restore confirmation") }

        try await send(["kind": "edit", "action": "page", "data": ["key": site + "/internal", "paused": true]])
        try await Task.sleep(for: .milliseconds(250))
        try await click("#account")
        try await check(website, "location.hostname === '127.0.0.1' && location.pathname === '/login'")
        guard confirmations.count == 3 else { throw CheckFailure("A paused page prompted") }
        print("PASS: allowed sign-in/payment, same host, unlisted subdomain and new tab, removal, page pause")
        try await verifyRepair(screenshot: arguments.count > 3 ? arguments[3] : nil)
        guard context.errors.isEmpty else { throw CheckFailure("WebKit extension errors recorded") }
    }

    func popup(width: CGFloat = 356) async throws -> WKWebView {
        guard let configuration = context.webViewConfiguration else { throw CheckFailure("Missing popup configuration") }
        let height: CGFloat = 520
        let view = WKWebView(frame: CGRect(x: 0, y: 0, width: width, height: height), configuration: configuration)
        window.contentView = view
        window.setContentSize(CGSize(width: width, height: height))
        try await load(view, context.baseURL.appendingPathComponent("popup.html"))
        try await check(view, "document.querySelector('#domain').textContent === 'localhost'")
        return view
    }

    func verifyRepair(screenshot: String?) async throws {
        fixtureWindow.selectedTab = pageTab
        controller.didActivateTab(pageTab, previousActiveTab: managerTab)
        try await send(["kind": "edit", "action": "global", "data": ["profile": "strict"]])
        try await send(["kind": "edit", "action": "site", "data": ["host": "localhost", "feature": "ads", "value": false]])
        try await load(website, URL(string: site + "/checkout?before-repair")!)
        try await check(website, "window.adResourceLoaded !== true && getComputedStyle(document.querySelector('#ad-slot')).display === 'none'")
        let panel = try await popup()
        _ = try await panel.evaluateJavaScript("document.querySelector('#repair').click()")
        try await check(panel, "document.querySelector('#repair-dialog').open && document.querySelector('#apply-repair').disabled")
        let preview = try await request(["kind": "read"])
        guard preview["repairUndo"] is NSNull else { throw CheckFailure("Preview changed settings") }
        _ = try await panel.evaluateJavaScript("document.querySelector('#cancel-repair').click()")
        try await check(panel, "!document.querySelector('#repair-dialog').open")
        _ = try await panel.evaluateJavaScript("""
          document.querySelector('#repair').click();
          document.querySelector('#repair-options input[value=scripts]').click();
          """)
        try await check(panel, "document.querySelector('#repair-options input:checked').value === 'scripts' && !document.querySelector('#apply-repair').disabled")
        if let screenshot {
            let image = try await panel.takeSnapshot(configuration: nil)
            guard let bitmap = image.tiffRepresentation.flatMap(NSBitmapImageRep.init(data:)),
                  let bytes = bitmap.representation(using: .png, properties: [:]) else {
                throw CheckFailure("Could not encode repair screenshot")
            }
            try bytes.write(to: URL(fileURLWithPath: screenshot))
        }
        _ = try await panel.evaluateJavaScript("document.querySelector('#apply-repair').click()")
        try await check(panel, "!document.querySelector('#repair-dialog').open && !document.querySelector('#repair-history').hidden")
        try await load(website, URL(string: site + "/checkout?script-restored")!)
        try await check(website, "window.adResourceLoaded === true && getComputedStyle(document.querySelector('#ad-slot')).display === 'none'")

        let reopened = try await popup(width: 320)
        try await check(reopened, "innerWidth === 320 && document.documentElement.scrollWidth <= innerWidth")
        try await check(reopened, "!document.querySelector('#repair-history').hidden")
        _ = try await reopened.evaluateJavaScript("document.querySelector('#undo-repair').click()")
        try await check(reopened, "document.querySelector('#repair-history').hidden")
        try await load(website, URL(string: site + "/checkout?script-reblocked")!)
        try await check(website, "window.adResourceLoaded !== true")

        try await send(["kind": "edit", "action": "global", "data": ["profile": "standard"]])
        try await send(["kind": "edit", "action": "rule", "data": [
            "site": "", "domain": "127.0.0.1", "type": "script", "action": "block"
        ]])
        let rulePanel = try await popup()
        _ = try await rulePanel.evaluateJavaScript("""
          document.querySelector('#repair').click();
          document.querySelector('#repair-options input[value^="rule:"]').click();
          document.querySelector('#apply-repair').click();
          """)
        try await check(rulePanel, "!document.querySelector('#repair-dialog').open && !document.querySelector('#repair-history').hidden")
        try await load(website, URL(string: site + "/checkout?rule-repaired")!)
        try await check(website, "window.adResourceLoaded === true")
        try await load(website, URL(string: "http://[::1]:18796/checkout?rule-remains")!)
        try await check(website, "window.adResourceLoaded !== true && window.checkoutReady")
        try await load(website, URL(string: site + "/checkout?rule-back")!)
        let undoPanel = try await popup()
        _ = try await undoPanel.evaluateJavaScript("document.querySelector('#undo-repair').click()")
        try await check(undoPanel, "document.querySelector('#repair-history').hidden")
        try await load(website, URL(string: site + "/checkout?rule-undone")!)
        try await check(website, "window.adResourceLoaded !== true")

        let cosmeticPanel = try await popup()
        _ = try await cosmeticPanel.evaluateJavaScript("""
          document.querySelector('#repair').click();
          document.querySelector('#repair-options input[value=cosmetic]').click();
          document.querySelector('#apply-repair').click();
          """)
        try await check(cosmeticPanel, "!document.querySelector('#repair-dialog').open && !document.querySelector('#repair-history').hidden")
        try await check(website, "getComputedStyle(document.querySelector('#ad-slot')).display !== 'none'")
        try await load(website, URL(string: site + "/login?cosmetic-isolation")!)
        try await check(website, "getComputedStyle(document.querySelector('#ad-slot')).display === 'none'")
        print("PASS: repair preview and cancel, targeted cosmetic/script/network changes, undo after reopening")
    }

    func saveExceptions(_ hosts: [String]) async throws {
        try await send(["kind": "edit", "action": "site", "data": [
            "host": "localhost", "confirmExternal": true, "navigationAllows": hosts
        ]])
        try await Task.sleep(for: .milliseconds(250))
    }

    func send(_ message: [String: Any]) async throws {
        _ = try await request(message)
    }

    func request(_ message: [String: Any]) async throws -> [String: Any] {
        let result = try await manager.callAsyncJavaScript(
            "return await browser.runtime.sendMessage(message);",
            arguments: ["message": message], in: nil, contentWorld: .page) as? [String: Any]
        guard result?["ok"] as? Bool == true, let value = result?["value"] as? [String: Any] else {
            throw CheckFailure("Extension message failed: \(String(describing: result?["code"]))")
        }
        return value
    }

    func load(_ view: WKWebView, _ url: URL) async throws {
        view.load(URLRequest(url: url, cachePolicy: .reloadIgnoringLocalCacheData))
        let address = (url.host?.lowercased() ?? "").trimmingCharacters(in: CharacterSet(charactersIn: "[]"))
        let path = url.path.isEmpty ? "/" : url.path
        let query = url.query.map { "?" + $0 } ?? ""
        try await Task.sleep(for: .milliseconds(260))
        try await check(view, "document.readyState === 'complete' && location.hostname.toLowerCase().replace(/[\\[\\]]/g, '') === '\(address)' && location.pathname === '\(path)' && location.search === '\(query)'")
    }

    func check(_ view: WKWebView, _ script: String) async throws {
        for _ in 0..<50 {
            if let result = try? await view.evaluateJavaScript(script), (result as? Bool) == true { return }
            try await Task.sleep(for: .milliseconds(80))
        }
        throw CheckFailure("Check failed at \(String(describing: view.url)): \(script)")
    }

    func click(_ selector: String) async throws {
        let result = try await website.evaluateJavaScript("""
          (() => {
            const rect = document.querySelector('\(selector)').getBoundingClientRect();
            return [rect.left + 8, rect.top + rect.height / 2];
          })()
          """)
        guard let target = result as? [NSNumber], target.count == 2 else { throw CheckFailure("No target \(selector)") }
        let point = NSPoint(x: target[0].doubleValue, y: website.bounds.height - target[1].doubleValue)
        for (type, pressure) in [(NSEvent.EventType.leftMouseDown, Float(1)), (.leftMouseUp, 0)] {
            guard let event = NSEvent.mouseEvent(with: type, location: point, modifierFlags: [],
                timestamp: ProcessInfo.processInfo.systemUptime, windowNumber: window.windowNumber,
                context: nil, eventNumber: 0, clickCount: 1, pressure: pressure) else { throw CheckFailure("No mouse event") }
            if type == .leftMouseDown { website.mouseDown(with: event) }
            else { website.mouseUp(with: event) }
            try await Task.sleep(for: .milliseconds(150))
        }
    }
}

MainActor.assumeIsolated {
    let app = NSApplication.shared
    let runner = Runner()
    app.delegate = runner
    DispatchQueue.main.asyncAfter(deadline: .now() + 50) { print("TIMEOUT"); exit(1) }
    app.run()
}
