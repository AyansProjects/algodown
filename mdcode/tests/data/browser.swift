// Local smoke test for the generated ES module and the output shown by WebKit.
import AppKit
import WebKit

final class Reader: NSObject, WKNavigationDelegate {
    func webView(_ view: WKWebView, didFinish navigation: WKNavigation!) {
        readOutput(view)
    }
    private func readOutput(_ view: WKWebView) {
        view.evaluateJavaScript("document.readyState === 'complete' ? document.getElementById('output').textContent : null") { value, error in
            if value is NSNull && error == nil {
                DispatchQueue.main.asyncAfter(deadline: .now() + 0.05) { self.readOutput(view) }
                return
            }
            if let text = value as? String, error == nil {
                FileHandle.standardOutput.write(Data(text.utf8))
                exit(0)
            }
            exit(1)
        }
    }
}

let app = NSApplication.shared
app.setActivationPolicy(.prohibited)
let reader = Reader()
let view = WKWebView(frame: NSRect(x: 0, y: 0, width: 900, height: 600))
view.navigationDelegate = reader
view.load(URLRequest(url: URL(string: CommandLine.arguments[1])!))
DispatchQueue.main.asyncAfter(deadline: .now() + 30) { exit(2) }
app.run()
