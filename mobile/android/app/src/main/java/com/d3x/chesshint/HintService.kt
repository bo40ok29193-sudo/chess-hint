package com.d3x.chesshint

import android.app.Notification
import android.app.NotificationChannel
import android.app.NotificationManager
import android.app.PendingIntent
import android.app.Service
import android.content.Intent
import android.content.SharedPreferences
import android.content.pm.ServiceInfo
import android.graphics.PixelFormat
import android.graphics.Rect
import android.hardware.display.DisplayManager
import android.hardware.display.VirtualDisplay
import android.media.Image
import android.media.ImageReader
import android.media.projection.MediaProjection
import android.media.projection.MediaProjectionManager
import android.os.Build
import android.os.Handler
import android.os.HandlerThread
import android.os.IBinder
import android.os.Looper
import android.os.SystemClock
import android.provider.Settings
import android.util.DisplayMetrics
import android.util.Log
import android.view.Gravity
import android.view.MotionEvent
import android.view.View
import android.view.WindowManager
import android.widget.FrameLayout
import java.io.File
import java.util.Locale
import kotlin.math.roundToInt

class HintService : Service() {

    companion object {
        const val ACTION_START = "com.d3x.chesshint.action.START"
        const val ACTION_STOP = "com.d3x.chesshint.action.STOP"
        const val EXTRA_RESULT_CODE = "result_code"
        const val EXTRA_RESULT_DATA = "result_data"

        private const val TAG = "ChessHint"
        private const val CHANNEL_ID = "chess_hint"
        private const val NOTIFICATION_ID = 4101
        private const val PREFS = "chess_hint"
        private const val PREF_RECT = "board_norm"
        private const val PREF_WHITE_BOTTOM = "white_bottom"
        private const val PREF_FEN = "fen"
        private const val TEMPLATES_FILE = "templates.bin"
        private const val HINT_MS = 3400L
    }

    private val mainHandler = Handler(Looper.getMainLooper())
    private val stateLock = Any()

    private lateinit var windowManager: WindowManager
    private lateinit var prefs: SharedPreferences

    private var panelWindow: FrameLayout? = null
    private var panel: ControlPanel? = null
    private var panelParams: WindowManager.LayoutParams? = null

    private var hintView: HintView? = null
    private var hintParams: WindowManager.LayoutParams? = null

    private var calibrationView: CalibrationView? = null
    private var calibrationParams: WindowManager.LayoutParams? = null

    private var engine: EngineHost? = null

    private val recognizer = Recognizer()
    private var position = ChessCore.startPosition()

    @Volatile
    private var boardNorm: FloatArray? = null

    @Volatile
    private var templatesReady = false

    @Volatile
    private var whiteBottom = true

    private var lastBoard: CharArray? = null
    private var stableCount = 0
    private var moveFailures = 0

    private var captureThread: HandlerThread? = null
    private var captureHandler: Handler? = null
    private var projection: MediaProjection? = null
    private var virtualDisplay: VirtualDisplay? = null
    private var imageReader: ImageReader? = null

    private var frameWidth = 0
    private var frameHeight = 0
    private var captureMs = 420L
    private var movetimeMs = 900

    @Volatile
    private var capturePausedUntil = 0L

    private var analysisToken = 0
    private var analysisFen = ""
    private var infoByIndex = HashMap<Int, Hint>()
    private var currentHints: List<Hint> = emptyList()
    private var hintPersistent = false

    private val hideHintRunnable = Runnable {
        hintView?.let {
            it.hintVisible = false
            it.invalidate()
        }
    }

    override fun onCreate() {
        super.onCreate()
        createChannel()
        windowManager = getSystemService(WINDOW_SERVICE) as WindowManager
        prefs = getSharedPreferences(PREFS, MODE_PRIVATE)

        captureMs = prefs.getLong("capture_ms", 420L)
        movetimeMs = prefs.getInt("movetime", 900)

        val templatesFile = File(filesDir, TEMPLATES_FILE)
        templatesReady = recognizer.load(templatesFile)

        val stored = prefs.getString(PREF_RECT, null)
        boardNorm = stored?.split(',')?.mapNotNull { it.trim().toFloatOrNull() }?.toFloatArray()
            ?.takeIf { it.size == 4 }
        whiteBottom = if (templatesReady) recognizer.whiteBottom else prefs.getBoolean(PREF_WHITE_BOTTOM, true)
        recognizer.setOrientation(whiteBottom)

        prefs.getString(PREF_FEN, null)?.let { fen ->
            ChessCore.parseFen(fen)?.let { position = it }
        }

        captureThread = HandlerThread("chess-hint-capture").also { it.start() }
        captureHandler = Handler(captureThread!!.looper)
    }

    override fun onStartCommand(intent: Intent?, flags: Int, startId: Int): Int {
        if (intent?.action == ACTION_STOP) {
            stopSelf()
            return START_NOT_STICKY
        }

        startForegroundNow()

        if (!Settings.canDrawOverlays(this)) {
            Log.w(TAG, "overlay permission missing")
            stopSelf()
            return START_NOT_STICKY
        }

        val resultCode = intent?.getIntExtra(EXTRA_RESULT_CODE, 0) ?: 0
        @Suppress("DEPRECATION")
        val resultData = intent?.getParcelableExtra<Intent>(EXTRA_RESULT_DATA)
        if (resultData == null) {
            Log.w(TAG, "projection data missing")
            stopSelf()
            return START_NOT_STICKY
        }

        if (!ensureOverlays()) {
            stopSelf()
            return START_NOT_STICKY
        }

        startProjection(resultCode, resultData)
        return START_NOT_STICKY
    }

    private fun startForegroundNow() {
        val stopIntent = PendingIntent.getService(
            this,
            1,
            Intent(this, HintService::class.java).setAction(ACTION_STOP),
            PendingIntent.FLAG_IMMUTABLE or PendingIntent.FLAG_UPDATE_CURRENT,
        )

        val notification = Notification.Builder(this, CHANNEL_ID)
            .setSmallIcon(R.drawable.ic_stat)
            .setContentTitle("Chess Hint")
            .setContentText("Подсказки лучшего хода активны")
            .setOngoing(true)
            .setContentIntent(
                PendingIntent.getActivity(
                    this,
                    2,
                    Intent(this, MainActivity::class.java),
                    PendingIntent.FLAG_IMMUTABLE or PendingIntent.FLAG_UPDATE_CURRENT,
                ),
            )
            .addAction(
                Notification.Action.Builder(
                    android.graphics.drawable.Icon.createWithResource(this, R.drawable.ic_stat),
                    "Стоп",
                    stopIntent,
                ).build(),
            )
            .build()

        if (Build.VERSION.SDK_INT >= 30) {
            startForeground(
                NOTIFICATION_ID,
                notification,
                ServiceInfo.FOREGROUND_SERVICE_TYPE_MEDIA_PROJECTION,
            )
        } else {
            startForeground(NOTIFICATION_ID, notification)
        }
    }

    private fun createChannel() {
        val manager = getSystemService(NOTIFICATION_SERVICE) as NotificationManager
        val channel = NotificationChannel(
            CHANNEL_ID,
            "Chess Hint",
            NotificationManager.IMPORTANCE_LOW,
        ).apply {
            description = "Строка состояния захвата экрана"
            setShowBadge(false)
        }
        manager.createNotificationChannel(channel)
    }

    // ------------------------------------------------------------- overlays

    private fun ensureOverlays(): Boolean {
        if (panelWindow != null) return true
        return try {
            hintView = HintView(this)
            hintParams = WindowManager.LayoutParams(
                WindowManager.LayoutParams.MATCH_PARENT,
                WindowManager.LayoutParams.MATCH_PARENT,
                WindowManager.LayoutParams.TYPE_APPLICATION_OVERLAY,
                WindowManager.LayoutParams.FLAG_NOT_FOCUSABLE or
                    WindowManager.LayoutParams.FLAG_NOT_TOUCHABLE or
                    WindowManager.LayoutParams.FLAG_NOT_TOUCH_MODAL or
                    WindowManager.LayoutParams.FLAG_LAYOUT_IN_SCREEN or
                    WindowManager.LayoutParams.FLAG_LAYOUT_NO_LIMITS,
                PixelFormat.TRANSLUCENT,
            ).apply {
                gravity = Gravity.TOP or Gravity.START
            }
            windowManager.addView(hintView, hintParams)

            val wrapper = FrameLayout(this)
            val control = ControlPanel(this)
            control.onCalibrate = { startCalibration() }
            control.onReset = { resetPosition() }
            control.onFlip = { flipOrientation() }
            control.onHintToggle = { togglePersistentHint() }
            control.onStop = { stopSelf() }
            wrapper.addView(
                control,
                FrameLayout.LayoutParams(
                    FrameLayout.LayoutParams.WRAP_CONTENT,
                    FrameLayout.LayoutParams.WRAP_CONTENT,
                ),
            )

            val engineHost = EngineHost(this) { token, line -> onEngineLine(token, line) }
            wrapper.addView(
                engineHost.view,
                FrameLayout.LayoutParams(1, 1),
            )
            engine = engineHost

            panelParams = WindowManager.LayoutParams(
                WindowManager.LayoutParams.WRAP_CONTENT,
                WindowManager.LayoutParams.WRAP_CONTENT,
                WindowManager.LayoutParams.TYPE_APPLICATION_OVERLAY,
                WindowManager.LayoutParams.FLAG_NOT_FOCUSABLE or
                    WindowManager.LayoutParams.FLAG_LAYOUT_IN_SCREEN,
                PixelFormat.TRANSLUCENT,
            ).apply {
                gravity = Gravity.TOP or Gravity.START
                x = dp(8f)
                y = dp(86f)
            }

            windowManager.addView(wrapper, panelParams)
            panelWindow = wrapper
            panel = control

            attachDrag(control.statusView, wrapper, panelParams!!)

            when {
                templatesReady && boardNorm != null -> setStatusNow("Захват включён. Жду ход…")
                templatesReady -> setStatusNow("Нажмите ◎ и обведите доску на начальной позиции")
                else -> setStatusNow("Нажмите ◎ и обведите доску на начальной позиции")
            }
            true
        } catch (t: Throwable) {
            Log.e(TAG, "overlay setup failed", t)
            false
        }
    }

    private fun attachDrag(handle: View, target: View, params: WindowManager.LayoutParams) {
        var startX = 0
        var startY = 0
        var downRawX = 0f
        var downRawY = 0f
        handle.setOnTouchListener { _, event ->
            when (event.actionMasked) {
                MotionEvent.ACTION_DOWN -> {
                    downRawX = event.rawX
                    downRawY = event.rawY
                    startX = params.x
                    startY = params.y
                    true
                }
                MotionEvent.ACTION_MOVE -> {
                    params.x = (startX + (event.rawX - downRawX)).roundToInt()
                    params.y = (startY + (event.rawY - downRawY)).roundToInt()
                    runCatching { windowManager.updateViewLayout(target, params) }
                    true
                }
                MotionEvent.ACTION_UP, MotionEvent.ACTION_CANCEL -> true
                else -> false
            }
        }
    }

    private fun startCalibration() {
        if (calibrationView != null) return
        if (imageReader == null) {
            setStatusNow("Сначала включите захват экрана")
            return
        }
        capturePausedUntil = Long.MAX_VALUE
        hideHint()

        val view = CalibrationView(this).apply {
            setInitial(boardNorm)
            onCancel = { finishCalibration(null) }
            onDone = { norm -> finishCalibration(norm) }
        }
        val params = WindowManager.LayoutParams(
            WindowManager.LayoutParams.MATCH_PARENT,
            WindowManager.LayoutParams.MATCH_PARENT,
            WindowManager.LayoutParams.TYPE_APPLICATION_OVERLAY,
            WindowManager.LayoutParams.FLAG_NOT_FOCUSABLE or
                WindowManager.LayoutParams.FLAG_LAYOUT_IN_SCREEN or
                WindowManager.LayoutParams.FLAG_LAYOUT_NO_LIMITS,
            PixelFormat.TRANSLUCENT,
        ).apply {
            gravity = Gravity.TOP or Gravity.START
        }
        try {
            windowManager.addView(view, params)
            calibrationView = view
            calibrationParams = params
        } catch (t: Throwable) {
            Log.e(TAG, "calibration overlay failed", t)
            capturePausedUntil = 0
            setStatusNow("Нет разрешения на оверлей")
        }
    }

    private fun finishCalibration(norm: FloatArray?) {
        val view = calibrationView ?: return
        runCatching { windowManager.removeView(view) }
        calibrationView = null
        calibrationParams = null

        if (norm == null) {
            capturePausedUntil = 0
            setStatusNow("Калибровка отменена")
            return
        }

        setStatusNow("Считываю доску…")
        mainHandler.postDelayed({
            captureHandler?.post {
                val frame = grabFreshFrame()
                if (frame == null) {
                    mainHandler.post {
                        capturePausedUntil = 0
                        setStatusNow("Не удалось получить кадр")
                    }
                    return@post
                }
                val rect = rectFromNorm(norm, frame.width, frame.height)
                val error = synchronized(recognizer) {
                    recognizer.calibrate(frame, rect)
                }
                mainHandler.post {
                    capturePausedUntil = 0
                    if (error == null) {
                        templatesReady = true
                        boardNorm = norm
                        whiteBottom = recognizer.whiteBottom
                        prefs.edit()
                            .putString(PREF_RECT, norm.joinToString(","))
                            .putBoolean(PREF_WHITE_BOTTOM, whiteBottom)
                            .apply()
                        recognizer.save(File(filesDir, TEMPLATES_FILE))
                        lastBoard = null
                        stableCount = 0
                        moveFailures = 0
                        synchronized(stateLock) {
                            position = ChessCore.startPosition()
                            saveFenLocked()
                        }
                        setStatusNow("Готово. Жду ход…")
                        analyze()
                    } else {
                        setStatusNow("Калибровка: $error")
                    }
                }
            }
        }, 240L)
    }

    private fun grabFreshFrame(): Frame? {
        val reader = imageReader ?: return null
        runCatching { reader.acquireLatestImage()?.close() }
        try {
            Thread.sleep(160L)
        } catch (_: InterruptedException) {
            Thread.currentThread().interrupt()
        }
        val image = try {
            reader.acquireLatestImage()
        } catch (t: Throwable) {
            null
        } ?: return null
        return try {
            imageToFrame(image)
        } finally {
            image.close()
        }
    }

    private fun rectFromNorm(norm: FloatArray, width: Int, height: Int): Rect {
        val left = (norm[0] * width).roundToInt().coerceIn(0, width - 8)
        val top = (norm[1] * height).roundToInt().coerceIn(0, height - 8)
        val right = (norm[2] * width).roundToInt().coerceIn(left + 8, width)
        val bottom = (norm[3] * height).roundToInt().coerceIn(top + 8, height)
        return Rect(left, top, right, bottom)
    }

    // ------------------------------------------------------------ projection

    private fun startProjection(resultCode: Int, data: Intent) {
        if (projection != null) {
            setStatusNow("Захват уже включён")
            return
        }
        val manager = getSystemService(MEDIA_PROJECTION_SERVICE) as MediaProjectionManager
        val mediaProjection = try {
            manager.getMediaProjection(resultCode, data)
        } catch (t: Throwable) {
            Log.e(TAG, "getMediaProjection failed", t)
            null
        }
        if (mediaProjection == null) {
            setStatusNow("Нет доступа к экрану")
            stopSelf()
            return
        }

        mediaProjection.registerCallback(
            object : MediaProjection.Callback() {
                override fun onStop() {
                    mainHandler.post { stopSelf() }
                }
            },
            mainHandler,
        )
        projection = mediaProjection

        val metrics = DisplayMetrics()
        @Suppress("DEPRECATION")
        windowManager.defaultDisplay.getRealMetrics(metrics)
        frameWidth = (metrics.widthPixels / 2).coerceAtLeast(320)
        frameHeight = (metrics.heightPixels / 2).coerceAtLeast(320)

        imageReader = ImageReader.newInstance(
            frameWidth,
            frameHeight,
            PixelFormat.RGBA_8888,
            3,
        )

        virtualDisplay = mediaProjection.createVirtualDisplay(
            "chess-hint",
            frameWidth,
            frameHeight,
            metrics.densityDpi,
            DisplayManager.VIRTUAL_DISPLAY_FLAG_AUTO_MIRROR,
            imageReader!!.surface,
            null,
            captureHandler,
        )

        captureHandler?.removeCallbacksAndMessages(null)
        captureHandler?.post(captureRunnable)

        if (templatesReady && boardNorm != null) {
            setStatusNow("Захват включён. Жду ход…")
            analyze()
        } else {
            setStatusNow("Нажмите ◎ и обведите доску на начальной позиции")
        }
    }

    private val captureRunnable = object : Runnable {
        override fun run() {
            try {
                captureStep()
            } catch (t: Throwable) {
                Log.e(TAG, "capture step failed", t)
            }
            captureHandler?.postDelayed(this, captureMs)
        }
    }

    private fun captureStep() {
        if (SystemClock.uptimeMillis() < capturePausedUntil) return
        if (!templatesReady) return
        val norm = boardNorm ?: return
        val reader = imageReader ?: return

        val image = try {
            reader.acquireLatestImage()
        } catch (t: Throwable) {
            null
        } ?: return
        val frame = try {
            imageToFrame(image)
        } finally {
            image.close()
        }

        val rect = rectFromNorm(norm, frame.width, frame.height)
        val recognized = synchronized(recognizer) {
            recognizer.classify(frame, rect)
        }
        handleRecognized(recognized)
    }

    private fun imageToFrame(image: Image): Frame {
        val plane = image.planes[0]
        val buffer = plane.buffer
        val width = image.width
        val height = image.height
        val rowStride = plane.rowStride
        val pixelStride = plane.pixelStride
        val argb = IntArray(width * height)
        var out = 0
        for (y in 0 until height) {
            var index = y * rowStride
            for (x in 0 until width) {
                val r = buffer.get(index).toInt() and 0xFF
                val g = buffer.get(index + 1).toInt() and 0xFF
                val b = buffer.get(index + 2).toInt() and 0xFF
                argb[out++] = (0xFF shl 24) or (r shl 16) or (g shl 8) or b
                index += pixelStride
            }
        }
        return Frame(width, height, argb)
    }

    private fun handleRecognized(recognized: Recognizer.Recognized) {
        if (!recognized.valid || recognized.pieces < 2) return
        if (!ChessCore.hasBothKings(recognized.board)) return

        val previous = lastBoard
        if (previous != null && previous.contentEquals(recognized.board)) {
            stableCount++
        } else {
            lastBoard = recognized.board.copyOf()
            stableCount = 1
        }
        val need = if (recognized.unknown == 0) 2 else 3
        if (stableCount < need) return

        var move: String? = null
        var reset = false
        synchronized(stateLock) {
            if (ChessCore.boardEquals(recognized.board, position.board)) {
                moveFailures = 0
                return
            }
            if (ChessCore.boardEquals(recognized.board, ChessCore.startBoard())) {
                position = ChessCore.startPosition()
                saveFenLocked()
                moveFailures = 0
                reset = true
                return@synchronized
            }
            val uci = ChessCore.applyBoardDiff(position, recognized.board)
            if (uci != null) {
                moveFailures = 0
                saveFenLocked()
                move = uci
            } else {
                moveFailures++
            }
        }

        if (reset) {
            setStatus("Новая партия — сброс")
            mainHandler.post { analyze() }
            return
        }
        if (move != null) {
            setStatus("Ход $move")
            mainHandler.post { analyze() }
        } else if (moveFailures == 3) {
            setStatus("Позиция не сходится — ↻ или ◎")
        }
    }

    // ---------------------------------------------------------------- engine

    private fun analyze() {
        mainHandler.post {
            val fen = synchronized(stateLock) { position.fen() }
            analysisToken++
            analysisFen = fen
            infoByIndex = HashMap()
            currentHints = emptyList()
            hideHint()
            setStatusNow("Анализ…")
            engine?.send("stop")
            engine?.analyze(analysisToken, fen, movetimeMs)
        }
    }

    private fun onEngineLine(token: Int, line: String) {
        mainHandler.post { handleEngineLine(token, line) }
    }

    private fun handleEngineLine(token: Int, line: String) {
        if (token != analysisToken) return
        when {
            line.startsWith("info") -> parseInfo(line)
            line.startsWith("bestmove") -> {
                val parts = line.split(' ')
                val move = parts.getOrNull(1) ?: return
                if (move == "(none)" || move.isEmpty()) return
                val currentFen = synchronized(stateLock) { position.fen() }
                if (currentFen != analysisFen) return

                val list = infoByIndex.values.sortedBy { it.index }.toList()
                currentHints = if (list.isEmpty()) listOf(Hint(1, move, "", 0)) else list
                val first = currentHints.first()
                setStatusNow(
                    buildString {
                        append(first.uci)
                        if (first.scoreText.isNotEmpty()) append("  ").append(first.scoreText)
                        if (first.depth > 0) append("  d").append(first.depth)
                    },
                )
                displayHint()
            }
            line.startsWith("uciok") -> {
                engine?.send("setoption name MultiPV value 1")
                engine?.send("isready")
            }
        }
    }

    private fun parseInfo(line: String) {
        val tokens = line.split(' ')
        var i = 0
        var depth = 0
        var index = 1
        var score = ""
        var pv = ""
        while (i < tokens.size) {
            when (tokens[i]) {
                "depth" -> {
                    depth = tokens.getOrNull(i + 1)?.toIntOrNull() ?: depth
                    i++
                }
                "multipv" -> {
                    index = tokens.getOrNull(i + 1)?.toIntOrNull() ?: index
                    i++
                }
                "score" -> {
                    val kind = tokens.getOrNull(i + 1)
                    val value = tokens.getOrNull(i + 2)?.toIntOrNull() ?: 0
                    score = when (kind) {
                        "cp" -> String.format(Locale.US, "%+.2f", value / 100.0)
                        "mate" -> if (value >= 0) "#$value" else "#$value"
                        else -> score
                    }
                    i += 2
                }
                "pv" -> {
                    pv = tokens.getOrNull(i + 1) ?: pv
                    i = tokens.size
                }
            }
            i++
        }
        if (pv.isEmpty()) return
        infoByIndex[index] = Hint(index, pv, score.ifEmpty { "?" }, depth)
    }

    private fun displayHint() {
        val view = hintView ?: return
        view.board = boardNorm
        view.whiteBottom = whiteBottom
        view.hints = currentHints
        view.hintVisible = true
        view.invalidate()

        if (!hintPersistent) {
            capturePausedUntil = SystemClock.uptimeMillis() + HINT_MS + 250L
            mainHandler.removeCallbacks(hideHintRunnable)
            mainHandler.postDelayed(hideHintRunnable, HINT_MS)
        }
    }

    private fun hideHint() {
        mainHandler.removeCallbacks(hideHintRunnable)
        hintView?.let {
            it.hintVisible = false
            it.invalidate()
        }
    }

    private fun togglePersistentHint() {
        if (!hintPersistent) {
            if (currentHints.isEmpty()) {
                setStatusNow("Нет подсказки — подождите анализ")
                return
            }
            hintPersistent = true
            capturePausedUntil = Long.MAX_VALUE
            displayHint()
            setStatusNow("Стрелки закреплены")
        } else {
            hintPersistent = false
            capturePausedUntil = 0
            hideHint()
            setStatusNow("Стрелки скрыты")
        }
    }

    // ------------------------------------------------------------- position

    private fun resetPosition() {
        mainHandler.post {
            synchronized(stateLock) {
                position = ChessCore.startPosition()
                saveFenLocked()
            }
            lastBoard = null
            stableCount = 0
            moveFailures = 0
            hideHint()
            setStatusNow("Позиция сброшена")
            analyze()
        }
    }

    private fun flipOrientation() {
        mainHandler.post {
            whiteBottom = !whiteBottom
            recognizer.setOrientation(whiteBottom)
            prefs.edit().putBoolean(PREF_WHITE_BOTTOM, whiteBottom).apply()
            lastBoard = null
            stableCount = 0
            moveFailures = 0
            hintView?.whiteBottom = whiteBottom
            hintView?.invalidate()
            resetAfterOrientationChange()
        }
    }

    private fun resetAfterOrientationChange() {
        synchronized(stateLock) {
            position = ChessCore.startPosition()
            saveFenLocked()
        }
        currentHints = emptyList()
        hideHint()
        setStatusNow("Ориентация: ${if (whiteBottom) "белые снизу" else "белые сверху"}")
        analyze()
    }

    private fun saveFenLocked() {
        prefs.edit().putString(PREF_FEN, position.fen()).apply()
    }

    private fun setStatus(text: String) {
        mainHandler.post { setStatusNow(text) }
    }

    private fun setStatusNow(text: String) {
        panel?.statusView?.text = text
    }

    // --------------------------------------------------------------- lifecycle

    override fun onDestroy() {
        captureHandler?.removeCallbacksAndMessages(null)
        hideHint()
        runCatching { projection?.stop() }
        runCatching { virtualDisplay?.release() }
        runCatching { imageReader?.close() }
        captureThread?.quitSafely()

        calibrationView?.let { runCatching { windowManager.removeView(it) } }
        calibrationView = null
        hintView?.let { runCatching { windowManager.removeView(it) } }
        hintView = null
        panelWindow?.let { runCatching { windowManager.removeView(it) } }
        panelWindow = null

        engine?.destroy()
        engine = null

        super.onDestroy()
    }

    override fun onBind(intent: Intent?): IBinder? = null
}
