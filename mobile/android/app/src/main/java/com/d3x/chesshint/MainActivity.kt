package com.d3x.chesshint

import android.Manifest
import android.app.Activity
import android.content.Intent
import android.content.pm.PackageManager
import android.media.projection.MediaProjectionManager
import android.net.Uri
import android.os.Build
import android.os.Bundle
import android.provider.Settings
import android.view.Gravity
import android.view.ViewGroup
import android.widget.LinearLayout
import android.widget.ScrollView
import android.widget.TextView
import android.widget.Toast

class MainActivity : Activity() {

    private lateinit var overlayStatus: TextView
    private lateinit var captureStatus: TextView

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        buildUi()

        if (Build.VERSION.SDK_INT >= 33 &&
            checkSelfPermission(Manifest.permission.POST_NOTIFICATIONS) != PackageManager.PERMISSION_GRANTED
        ) {
            requestPermissions(arrayOf(Manifest.permission.POST_NOTIFICATIONS), 701)
        }
    }

    override fun onResume() {
        super.onResume()
        refreshPermissions()
    }

    private fun buildUi() {
        val root = LinearLayout(this).apply {
            orientation = LinearLayout.VERTICAL
            setPadding(dp(22f), dp(28f), dp(22f), dp(28f))
        }

        val scroll = ScrollView(this).apply {
            setBackgroundColor(0xFF101214.toInt())
            addView(root)
        }
        setContentView(scroll)

        root.addView(
            TextView(this).apply {
                text = "Chess Hint"
                textSize = 30f
                setTextColor(0xFFFFE9D0.toInt())
                letterSpacing = 0.02f
            },
        )
        root.addView(
            TextView(this).apply {
                text = "Подсказка лучшего хода поверх любой шахматной доски"
                textSize = 14f
                setTextColor(0xFF9AA0A6.toInt())
                setPadding(0, dp(4f), 0, dp(22f))
            },
        )

        val permissionCard = card()
        permissionCard.addView(sectionTitle("1 · Доступ"))
        overlayStatus = label("Оверлей: проверяю…", 14f, 0xFFE8E8E8.toInt())
        captureStatus = label("Захват: выключен", 14f, 0xFFE8E8E8.toInt())
        permissionCard.addView(overlayStatus)
        permissionCard.addView(captureStatus)
        permissionCard.addView(
            actionButton("Разрешить оверлей", false) {
                openOverlaySettings()
            },
        )
        permissionCard.addView(
            actionButton("Запустить захват экрана", true) {
                startCaptureFlow()
            },
        )
        permissionCard.addView(
            actionButton("Остановить", false) {
                stopService(Intent(this, HintService::class.java))
                captureStatus.text = "Захват: выключен"
                Toast.makeText(this, "Служба остановлена", Toast.LENGTH_SHORT).show()
            },
        )
        root.addView(permissionCard)

        val stepsCard = card()
        stepsCard.addView(sectionTitle("2 · Порядок"))
        stepsCard.addView(
            label(
                "1. Откройте шахматы (chess.com, lichess, любой клиент) и поставьте доску в начальную позицию.\n\n" +
                    "2. Здесь нажмите «Запустить захват экрана» и разрешите запись.\n\n" +
                    "3. Вернитесь в игру. На экране появится плавающая панель. Нажмите ◎ и обведите ровно поле 8×8 — без рамок, часов и панелей.\n\n" +
                    "4. Когда соперник сделает ход, панель покажет ответ. Стрелка появится на доске примерно на 3 секунды, затем исчезнет и захват продолжит следить за партией.\n\n" +
                    "5. ◉ закрепляет стрелки на экране. Пока они закреплены, новые ходы не распознаются — нажмите ◉ ещё раз, чтобы продолжить.\n\n" +
                    "6. Сменили тему или набор фигур — калибруйте заново на начальной позиции.",
                13.5f,
                0xFFC9CDD2.toInt(),
            ),
        )
        stepsCard.addView(
            label(
                "Панель не должна перекрывать доску: перетащите её за строку состояния.\n\n" +
                    "Приложение распознаёт доску по пикселям. Это не модификация игры и не доступ к её данным — только чтение экрана.",
                12.5f,
                0xFF8D939A.toInt(),
            ),
        )
        root.addView(stepsCard)

        root.addView(
            label(
                "Движок: Stockfish 10 (asm.js, GPLv3), работает локально.\n" +
                    "Версия 1.0 · desktop-версия: chess-hint",
                11.5f,
                0xFF6F757C.toInt(),
            ).apply {
                setPadding(0, dp(18f), 0, 0)
            },
        )
    }

    private fun card(): LinearLayout = LinearLayout(this).apply {
        orientation = LinearLayout.VERTICAL
        background = roundedDrawable(0xFF171A1E.toInt(), dp(18f).toFloat(), 0x1FFFFFFF, dp(1f))
        setPadding(dp(16f), dp(14f), dp(16f), dp(16f))
        layoutParams = LinearLayout.LayoutParams(
            ViewGroup.LayoutParams.MATCH_PARENT,
            ViewGroup.LayoutParams.WRAP_CONTENT,
        ).also { it.bottomMargin = dp(14f) }
    }

    private fun sectionTitle(text: String): TextView = label(text, 11f, 0xFFFF9F43.toInt()).apply {
        letterSpacing = 0.12f
        setPadding(0, 0, 0, dp(8f))
    }

    private fun label(text: String, size: Float, color: Int): TextView = TextView(this).apply {
        this.text = text
        textSize = size
        setTextColor(color)
        setLineSpacing(dp(3f).toFloat(), 1f)
    }

    private fun actionButton(text: String, filled: Boolean, action: () -> Unit): TextView =
        TextView(this).apply {
            this.text = text
            textSize = 15f
            gravity = Gravity.CENTER
            setTextColor(if (filled) 0xFF141414.toInt() else 0xFFFFD9A0.toInt())
            background = if (filled) {
                roundedDrawable(0xFFFF9F43.toInt(), dp(14f).toFloat())
            } else {
                roundedDrawable(0x14FFFFFF, dp(14f).toFloat(), 0x33FFFFFF, dp(1f))
            }
            setPadding(dp(16f), dp(13f), dp(16f), dp(13f))
            isClickable = true
            isFocusable = true
            setOnClickListener { action() }
            layoutParams = LinearLayout.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT,
                ViewGroup.LayoutParams.WRAP_CONTENT,
            ).also { it.topMargin = dp(10f) }
        }

    private fun refreshPermissions() {
        val overlay = Settings.canDrawOverlays(this)
        overlayStatus.text = if (overlay) "Оверлей: разрешён" else "Оверлей: нет разрешения"
        overlayStatus.setTextColor(if (overlay) 0xFF9BE29B.toInt() else 0xFFFFB4A9.toInt())
    }

    private fun openOverlaySettings() {
        if (Settings.canDrawOverlays(this)) {
            Toast.makeText(this, "Оверлей уже разрешён", Toast.LENGTH_SHORT).show()
            return
        }
        val intent = Intent(
            Settings.ACTION_MANAGE_OVERLAY_PERMISSION,
            Uri.parse("package:$packageName"),
        )
        startActivity(intent)
    }

    private fun startCaptureFlow() {
        if (!Settings.canDrawOverlays(this)) {
            Toast.makeText(this, "Сначала разрешите оверлей", Toast.LENGTH_SHORT).show()
            openOverlaySettings()
            return
        }
        val manager = getSystemService(MEDIA_PROJECTION_SERVICE) as MediaProjectionManager
        startActivityForResult(manager.createScreenCaptureIntent(), 1001)
    }

    override fun onActivityResult(requestCode: Int, resultCode: Int, data: Intent?) {
        super.onActivityResult(requestCode, resultCode, data)
        if (requestCode != 1001) return
        if (resultCode != RESULT_OK || data == null) {
            Toast.makeText(this, "Захват отменён", Toast.LENGTH_SHORT).show()
            return
        }

        val service = Intent(this, HintService::class.java).apply {
            action = HintService.ACTION_START
            putExtra(HintService.EXTRA_RESULT_CODE, resultCode)
            putExtra(HintService.EXTRA_RESULT_DATA, data)
        }
        if (Build.VERSION.SDK_INT >= 26) {
            startForegroundService(service)
        } else {
            startService(service)
        }
        captureStatus.text = "Захват: включён"
        captureStatus.setTextColor(0xFF9BE29B.toInt())
        Toast.makeText(
            this,
            "Захват включён. Откройте шахматы и нажмите ◎ на панели",
            Toast.LENGTH_LONG,
        ).show()
    }
}
