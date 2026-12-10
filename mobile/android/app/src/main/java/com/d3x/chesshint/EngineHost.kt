package com.d3x.chesshint

import android.content.Context
import android.graphics.Color
import android.webkit.JavascriptInterface
import android.webkit.WebView
import android.webkit.WebViewClient
import org.json.JSONObject

/**
 * Stockfish 10 (однопоточный asm.js) внутри WebView.
 * JS-обвязка отдаёт UCI-строки через JavascriptInterface.
 *
 * До окончания загрузки страницы команды копятся в очереди, чтобы
 * первый же анализ не потерялся.
 */
class EngineHost(context: Context, private val onLine: (Int, String) -> Unit) {

    val view = WebView(context.applicationContext)
    private var booted = false
    private val pending = ArrayDeque<String>()

    init {
        view.setBackgroundColor(Color.TRANSPARENT)
        view.settings.apply {
            javaScriptEnabled = true
            allowFileAccess = true
            allowContentAccess = false
            domStorageEnabled = false
            mediaPlaybackRequiresUserGesture = false
            @Suppress("DEPRECATION")
            allowFileAccessFromFileURLs = true
            @Suppress("DEPRECATION")
            allowUniversalAccessFromFileURLs = true
        }
        view.isHorizontalScrollBarEnabled = false
        view.isVerticalScrollBarEnabled = false
        view.addJavascriptInterface(Bridge(), "Android")
        view.webViewClient = object : WebViewClient() {
            override fun onPageFinished(v: WebView, url: String?) {
                boot()
            }
        }
        view.loadUrl("file:///android_asset/engine/index.html")
    }

    private fun boot() {
        if (booted) return
        booted = true
        evaluate("sendCmd(\"uci\");")
        evaluate("sendCmd(\"setoption name MultiPV value 1\");")
        evaluate("sendCmd(\"isready\");")
        evaluate("sendCmd(\"ucinewgame\");")
        while (pending.isNotEmpty()) {
            evaluate(pending.removeFirst())
        }
    }

    fun send(command: String) {
        enqueue("sendCmd(${JSONObject.quote(command)});")
    }

    fun analyze(token: Int, fen: String, movetimeMs: Int) {
        enqueue("startAnalysis($token,${JSONObject.quote(fen)},$movetimeMs);")
    }

    private fun enqueue(script: String) {
        view.post {
            if (!booted) {
                pending.addLast(script)
            } else {
                evaluate(script)
            }
        }
    }

    private fun evaluate(script: String) {
        runCatching { view.evaluateJavascript(script, null) }
    }

    fun destroy() {
        view.post {
            runCatching { view.destroy() }
        }
    }

    inner class Bridge {
        @JavascriptInterface
        fun onLine(token: Int, line: String) {
            onLine(token, line)
        }
    }
}
