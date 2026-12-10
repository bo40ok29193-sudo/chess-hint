package com.d3x.chesshint

import android.content.Context
import android.graphics.Canvas
import android.graphics.Color
import android.graphics.Paint
import android.graphics.Path
import android.graphics.PointF
import android.graphics.RectF
import android.graphics.drawable.GradientDrawable
import android.util.TypedValue
import android.view.Gravity
import android.view.MotionEvent
import android.view.View
import android.view.ViewGroup
import android.widget.FrameLayout
import android.widget.LinearLayout
import android.widget.TextView
import android.widget.Toast
import kotlin.math.atan2
import kotlin.math.hypot
import kotlin.math.min

data class Hint(
    val index: Int,
    val uci: String,
    val scoreText: String,
    val depth: Int,
)

fun Context.dp(value: Float): Int =
    TypedValue.applyDimension(TypedValue.COMPLEX_UNIT_DIP, value, resources.displayMetrics).toInt()

fun View.dp(value: Float): Int = context.dp(value)

fun roundedDrawable(fill: Int, radiusPx: Float, stroke: Int? = null, strokePx: Int = 1): GradientDrawable =
    GradientDrawable().apply {
        shape = GradientDrawable.RECTANGLE
        cornerRadius = radiusPx
        setColor(fill)
        if (stroke != null) setStroke(strokePx, stroke)
    }

class ControlPanel(context: Context) : LinearLayout(context) {

    val statusView: TextView
    var onCalibrate: (() -> Unit)? = null
    var onReset: (() -> Unit)? = null
    var onFlip: (() -> Unit)? = null
    var onHintToggle: (() -> Unit)? = null
    var onStop: (() -> Unit)? = null

    init {
        orientation = HORIZONTAL
        gravity = Gravity.CENTER_VERTICAL
        setPadding(dp(10f), dp(5f), dp(8f), dp(5f))
        background = roundedDrawable(0xE614171A.toInt(), dp(18f).toFloat(), 0x33FFFFFF, dp(1f))

        statusView = TextView(context).apply {
            layoutParams = LinearLayout.LayoutParams(dp(132f), LinearLayout.LayoutParams.WRAP_CONTENT)
            setTextColor(0xFFFFE9D0.toInt())
            textSize = 11.5f
            maxLines = 2
            ellipsize = android.text.TextUtils.TruncateAt.END
            text = "Chess Hint"
            setPadding(0, 0, dp(6f), 0)
        }
        addView(statusView)

        addButton("\u25CE", "Калибровка") { onCalibrate?.invoke() }
        addButton("\u21BA", "Сброс позиции") { onReset?.invoke() }
        addButton("\u21C5", "Перевернуть доску") { onFlip?.invoke() }
        addButton("\u25C9", "Стрелки") { onHintToggle?.invoke() }
        addButton("\u2715", "Остановить") { onStop?.invoke() }
    }

    private fun addButton(glyph: String, description: String, action: () -> Unit) {
        val button = TextView(context).apply {
            layoutParams = LinearLayout.LayoutParams(dp(30f), dp(30f)).also {
                it.marginStart = dp(2f)
            }
            gravity = Gravity.CENTER
            text = glyph
            textSize = 16f
            setTextColor(0xFFFFC878.toInt())
            background = roundedDrawable(0x22FFFFFF, dp(15f).toFloat(), 0x26FFFFFF, 1)
            contentDescription = description
            isClickable = true
            setOnClickListener { action() }
        }
        addView(button)
    }
}

class HintView(context: Context) : View(context) {

    var board: FloatArray? = null
    var whiteBottom: Boolean = true
    var hints: List<Hint> = emptyList()
    var hintVisible: Boolean = false

    private val arrowPaint = Paint(Paint.ANTI_ALIAS_FLAG)
    private val textPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
        color = Color.WHITE
        textSize = dp(13f).toFloat()
        typeface = android.graphics.Typeface.DEFAULT_BOLD
    }
    private val labelPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
        color = 0xCC101214.toInt()
    }

    private val palette = intArrayOf(
        0xFFFF9F43.toInt(),
        0xFF4FA3FF.toInt(),
        0xFFB06CFF.toInt(),
    )

    override fun onDraw(canvas: Canvas) {
        super.onDraw(canvas)
        if (!hintVisible || hints.isEmpty()) return
        val b = board ?: return
        if (b.size < 4) return

        val left = b[0] * width
        val top = b[1] * height
        val right = b[2] * width
        val bottom = b[3] * height
        if (right - left < dp(40f) || bottom - top < dp(40f)) return

        val cellW = (right - left) / 8f
        val cellH = (bottom - top) / 8f

        hints.take(3).forEachIndexed { i, hint ->
            val squares = uciSquares(hint.uci) ?: return@forEachIndexed
            val start = squareCenter(squares.first, left, top, cellW, cellH)
            val end = squareCenter(squares.second, left, top, cellW, cellH)
            drawArrow(canvas, start, end, cellW, cellH, palette[i % palette.size], i == 0)
        }

        val first = hints.first()
        val label = buildString {
            append(first.scoreText)
            if (first.depth > 0) {
                append("  d").append(first.depth)
            }
            append("  ").append(first.uci)
        }
        val padding = dp(8f).toFloat()
        val textHeight = textPaint.descent() - textPaint.ascent()
        val textWidth = textPaint.measureText(label)
        var boxTop = top - textHeight - padding * 2.2f
        if (boxTop < 0f) boxTop = top + padding
        val box = RectF(left + dp(2f), boxTop, left + textWidth + padding * 2f, boxTop + textHeight + padding * 1.4f)
        canvas.drawRoundRect(box, padding, padding, labelPaint)
        canvas.drawText(label, box.left + padding * 0.7f, box.top + padding * 0.7f - textPaint.ascent(), textPaint)
    }

    private fun squareCenter(square: Int, left: Float, top: Float, cellW: Float, cellH: Float): PointF {
        val file = square % 8
        val rank = square / 8
        val col = if (whiteBottom) file else 7 - file
        val row = if (whiteBottom) 7 - rank else rank
        return PointF(left + (col + 0.5f) * cellW, top + (row + 0.5f) * cellH)
    }

    private fun drawArrow(
        canvas: Canvas,
        start: PointF,
        end: PointF,
        cellW: Float,
        cellH: Float,
        color: Int,
        primary: Boolean,
    ) {
        val dx = end.x - start.x
        val dy = end.y - start.y
        val length = hypot(dx, dy)
        if (length < 4f) return
        val ux = dx / length
        val uy = dy / length

        val headLength = min(cellW, cellH) * if (primary) 0.42f else 0.34f
        val shaftEndX = end.x - ux * headLength * 0.85f
        val shaftEndY = end.y - uy * headLength * 0.85f

        arrowPaint.color = color
        arrowPaint.alpha = if (primary) 235 else 170
        arrowPaint.style = Paint.Style.STROKE
        arrowPaint.strokeCap = Paint.Cap.ROUND
        arrowPaint.strokeWidth = if (primary) dp(9f).toFloat() else dp(5.5f).toFloat()
        canvas.drawLine(start.x, start.y, shaftEndX, shaftEndY, arrowPaint)

        val baseX = end.x - ux * headLength
        val baseY = end.y - uy * headLength
        val perpX = -uy
        val perpY = ux
        val halfWidth = headLength * 0.52f
        val path = Path()
        path.moveTo(end.x, end.y)
        path.lineTo(baseX + perpX * halfWidth, baseY + perpY * halfWidth)
        path.lineTo(baseX - perpX * halfWidth, baseY - perpY * halfWidth)
        path.close()

        arrowPaint.style = Paint.Style.FILL
        arrowPaint.alpha = if (primary) 235 else 170
        canvas.drawPath(path, arrowPaint)
    }

    private fun uciSquares(uci: String): Pair<Int, Int>? {
        if (uci.length < 4) return null
        val f0 = uci[0]
        val r0 = uci[1]
        val f1 = uci[2]
        val r1 = uci[3]
        if (f0 !in 'a'..'h' || f1 !in 'a'..'h' || r0 !in '1'..'8' || r1 !in '1'..'8') return null
        val from = (r0 - '1') * 8 + (f0 - 'a')
        val to = (r1 - '1') * 8 + (f1 - 'a')
        return from to to
    }
}

class CalibrationView(context: Context) : FrameLayout(context) {

    var onDone: ((FloatArray) -> Unit)? = null
    var onCancel: (() -> Unit)? = null

    private val surface = CalibrationSurface(context)
    private val doneButton: TextView

    init {
        addView(surface, FrameLayout.LayoutParams(FrameLayout.LayoutParams.MATCH_PARENT, FrameLayout.LayoutParams.MATCH_PARENT))

        val title = TextView(context).apply {
            text = "Совместите рамку с полем 8×8\nДоска должна стоять в начальной позиции"
            setTextColor(0xFFFFE9D0.toInt())
            textSize = 13f
            gravity = Gravity.CENTER
            setPadding(dp(14f), dp(10f), dp(14f), dp(10f))
            background = roundedDrawable(0xE614171A.toInt(), dp(14f).toFloat(), 0x33FFFFFF, dp(1f))
        }
        addView(
            title,
            FrameLayout.LayoutParams(
                FrameLayout.LayoutParams.WRAP_CONTENT,
                FrameLayout.LayoutParams.WRAP_CONTENT,
                Gravity.TOP or Gravity.CENTER_HORIZONTAL,
            ).also {
                it.topMargin = dp(54f)
            },
        )

        val bar = LinearLayout(context).apply {
            orientation = LinearLayout.HORIZONTAL
            setPadding(dp(8f), dp(6f), dp(8f), dp(6f))
            background = roundedDrawable(0xE614171A.toInt(), dp(18f).toFloat(), 0x33FFFFFF, dp(1f))
        }

        val cancel = TextView(context).apply {
            text = "Отмена"
            setTextColor(0xFFCFCFCF.toInt())
            textSize = 14f
            gravity = Gravity.CENTER
            setPadding(dp(18f), dp(10f), dp(18f), dp(10f))
            setOnClickListener { onCancel?.invoke() }
        }
        doneButton = TextView(context).apply {
            text = "Готово"
            setTextColor(0xFF101214.toInt())
            textSize = 14f
            gravity = Gravity.CENTER
            background = roundedDrawable(0xFFFF9F43.toInt(), dp(14f).toFloat())
            setPadding(dp(22f), dp(10f), dp(22f), dp(10f))
            setOnClickListener {
                val norm = surface.normalized()
                if (norm == null) {
                    Toast.makeText(context, "Рамка слишком маленькая — обведите доску шире", Toast.LENGTH_SHORT).show()
                } else {
                    onDone?.invoke(norm)
                }
            }
        }
        bar.addView(cancel)
        bar.addView(
            doneButton,
            LinearLayout.LayoutParams(LinearLayout.LayoutParams.WRAP_CONTENT, LinearLayout.LayoutParams.WRAP_CONTENT).also {
                it.marginStart = dp(8f)
            },
        )
        addView(
            bar,
            FrameLayout.LayoutParams(
                FrameLayout.LayoutParams.WRAP_CONTENT,
                FrameLayout.LayoutParams.WRAP_CONTENT,
                Gravity.BOTTOM or Gravity.CENTER_HORIZONTAL,
            ).also {
                it.bottomMargin = dp(70f)
            },
        )
    }

    fun setInitial(norm: FloatArray?) {
        surface.initialNorm = norm
        surface.post { surface.invalidate() }
    }

    private class CalibrationSurface(context: Context) : View(context) {

        val rect = RectF()
        var initialNorm: FloatArray? = null
        private var startX = 0f
        private var startY = 0f
        private var dragging = false

        private val scrimPaint = Paint().apply { color = 0x99000000.toInt() }
        private val borderPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
            color = 0xFFFF9F43.toInt()
            style = Paint.Style.STROKE
            strokeWidth = dp(2.5f).toFloat()
        }
        private val handlePaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
            color = 0xFFFFE9D0.toInt()
        }

        override fun onSizeChanged(w: Int, h: Int, oldw: Int, oldh: Int) {
            super.onSizeChanged(w, h, oldw, oldh)
            val norm = initialNorm
            if (norm != null && norm.size >= 4) {
                rect.set(norm[0] * w, norm[1] * h, norm[2] * w, norm[3] * h)
            } else {
                val side = min(w * 0.90f, h * 0.62f)
                val left = (w - side) / 2f
                val top = (h - side) / 2f
                rect.set(left, top, left + side, top + side)
            }
        }

        override fun onDraw(canvas: Canvas) {
            super.onDraw(canvas)
            canvas.drawRect(0f, 0f, width.toFloat(), rect.top, scrimPaint)
            canvas.drawRect(0f, rect.bottom, width.toFloat(), height.toFloat(), scrimPaint)
            canvas.drawRect(0f, rect.top, rect.left, rect.bottom, scrimPaint)
            canvas.drawRect(rect.right, rect.top, width.toFloat(), rect.bottom, scrimPaint)

            canvas.drawRect(rect, borderPaint)
            val r = dp(7f).toFloat()
            for (p in listOf(
                PointF(rect.left, rect.top),
                PointF(rect.right, rect.top),
                PointF(rect.left, rect.bottom),
                PointF(rect.right, rect.bottom),
            )) {
                canvas.drawCircle(p.x, p.y, r, handlePaint)
            }
        }

        override fun onTouchEvent(event: MotionEvent): Boolean {
            when (event.actionMasked) {
                MotionEvent.ACTION_DOWN -> {
                    startX = event.x
                    startY = event.y
                    dragging = true
                    rect.set(startX, startY, startX + 1f, startY + 1f)
                    invalidate()
                    return true
                }
                MotionEvent.ACTION_MOVE -> {
                    if (dragging) {
                        rect.set(
                            min(startX, event.x),
                            min(startY, event.y),
                            kotlin.math.max(startX, event.x),
                            kotlin.math.max(startY, event.y),
                        )
                        invalidate()
                    }
                    return true
                }
                MotionEvent.ACTION_UP, MotionEvent.ACTION_CANCEL -> {
                    dragging = false
                    invalidate()
                    return true
                }
            }
            return super.onTouchEvent(event)
        }

        fun normalized(): FloatArray? {
            if (width <= 0 || height <= 0) return null
            if (rect.width() < dp(150f) || rect.height() < dp(150f)) return null
            return floatArrayOf(
                (rect.left / width).coerceIn(0f, 1f),
                (rect.top / height).coerceIn(0f, 1f),
                (rect.right / width).coerceIn(0f, 1f),
                (rect.bottom / height).coerceIn(0f, 1f),
            )
        }
    }
}
