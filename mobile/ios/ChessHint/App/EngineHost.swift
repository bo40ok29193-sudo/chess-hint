import Foundation
import WebKit

/// Stockfish 10 (asm.js) внутри WKWebView.
/// Страница engine/index.html отдаёт UCI-строки через messageHandler "engine".
final class EngineHost: NSObject, WKScriptMessageHandler, WKNavigationDelegate {

    var onLine: ((Int, String) -> Void)?
    var onReady: (() -> Void)?

    let webView: WKWebView
    private var booted = false

    override init() {
        let configuration = WKWebViewConfiguration()
        configuration.allowsInlineMediaPlayback = true
        webView = WKWebView(
            frame: CGRect(x: 0, y: 0, width: 1, height: 1),
            configuration: configuration
        )
        super.init()

        webView.configuration.userContentController.add(
            WeakScriptMessageHandler(self),
            name: "engine"
        )
        webView.navigationDelegate = self
        webView.isOpaque = false
        webView.backgroundColor = .clear
        webView.scrollView.isScrollEnabled = false
        webView.isUserInteractionEnabled = false

        let url = Bundle.main.url(forResource: "index", withExtension: "html", subdirectory: "Engine")
            ?? Bundle.main.url(forResource: "index", withExtension: "html")
        guard let url else {
            NSLog("ChessHint: engine/index.html not found in bundle")
            return
        }
        webView.loadFileURL(url, allowingReadAccessTo: url.deletingLastPathComponent())
    }

    deinit {
        webView.configuration.userContentController.removeScriptMessageHandler(forName: "engine")
    }

    func analyze(token: Int, fen: String, movetimeMs: Int) {
        evaluate("startAnalysis(\(token), \(jsString(fen)), \(movetimeMs));")
    }

    func send(_ command: String) {
        evaluate("sendCmd(\(jsString(command)));")
    }

    // MARK: - WKNavigationDelegate

    func webView(_ webView: WKWebView, didFinish navigation: WKNavigation!) {
        guard !booted else { return }
        booted = true
        send("uci")
        send("setoption name MultiPV value 1")
        send("isready")
        send("ucinewgame")
        onReady?()
    }

    // MARK: - WKScriptMessageHandler

    func userContentController(_ userContentController: WKUserContentController,
                               didReceive message: WKScriptMessage) {
        guard let body = message.body as? [String: Any],
              let line = body["line"] as? String else { return }
        let token = (body["token"] as? NSNumber)?.intValue ?? 0
        onLine?(token, line)
    }

    // MARK: - Приватное

    private func evaluate(_ script: String) {
        DispatchQueue.main.async { [weak self] in
            self?.webView.evaluateJavaScript(script, completionHandler: nil)
        }
    }

    private func jsString(_ value: String) -> String {
        let payload: [String] = [value]
        guard let data = try? JSONSerialization.data(withJSONObject: payload, options: []),
              let wrapper = String(data: data, encoding: .utf8),
              wrapper.count >= 2 else {
            return "\"\""
        }
        return String(wrapper.dropFirst().dropLast())
    }
}

/// Разрывает цикл WKUserContentController → handler → EngineHost.
private final class WeakScriptMessageHandler: NSObject, WKScriptMessageHandler {
    private weak var target: WKScriptMessageHandler?

    init(_ target: WKScriptMessageHandler) {
        self.target = target
    }

    func userContentController(_ userContentController: WKUserContentController,
                               didReceive message: WKScriptMessage) {
        target?.userContentController(userContentController, didReceive: message)
    }
}
