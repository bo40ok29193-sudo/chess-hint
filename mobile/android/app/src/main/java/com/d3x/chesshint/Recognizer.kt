package com.d3x.chesshint

import android.graphics.Rect
import java.io.File
import java.nio.ByteBuffer
import java.nio.ByteOrder
import kotlin.math.abs
import kotlin.math.floor
import kotlin.math.max
import kotlin.math.min
import kotlin.math.sqrt

/** Кадр в ARGB (0xFFRRGGBB), строки сверху вниз. */
class Frame(val width: Int, val height: Int, val argb: IntArray)

/**
 * Распознавание доски по кадру экрана. Порт recognizer.cpp:
 * фон клетки заменяется серым, фигура остаётся яркостью, клетка
 * масштабируется в 48x48 и сравнивается с шаблонами по NCC.
 */
class Recognizer {

    companion object {
        const val CANONICAL = 48
    }

    class Template(val piece: Char, val img: FloatArray) {
        val mean: Double
        val norm: Double

        init {
            var sum = 0.0
            for (v in img) sum += v
            mean = sum / img.size
            var ss = 0.0
            for (v in img) {
                val d = v - mean
                ss += d * d
            }
            norm = sqrt(ss)
        }

        fun score(cell: FloatArray, cellMean: Double, cellNorm: Double): Double {
            if (cell.size != img.size || cellNorm < 1e-9 || norm < 1e-9) return 0.0
            var num = 0.0
            for (i in cell.indices) {
                num += (cell[i] - cellMean) * (img[i] - mean)
            }
            return num / (cellNorm * norm)
        }
    }

    data class Recognized(
        val board: CharArray,
        val unknown: Int,
        val pieces: Int,
        val meanScore: Double,
        val worstScore: Double,
        val valid: Boolean,
    )

    private class CellData(
        val img: FloatArray,
        val occupancy: Double,
        val signedBrightness: Double,
        val foregroundPixels: Long,
    )

    var templates: List<Template> = emptyList()
        private set
    var threshold: Double = 0.055
        private set
    var whiteBottom: Boolean = true

    val ready: Boolean get() = templates.isNotEmpty()

    fun setOrientation(whiteBottomValue: Boolean) {
        whiteBottom = whiteBottomValue
    }

    /**
     * Калибровка на начальной позиции. null — успех, иначе текст ошибки.
     * При успехе шаблоны и порог сохраняются в объекте.
     */
    fun calibrate(frame: Frame, boardRect: Rect): String? {
        val width = boardRect.width()
        val height = boardRect.height()
        if (frame.width <= 0 || frame.height <= 0 || width < 160 || height < 160) {
            return "Область доски слишком маленькая"
        }

        val grid = arrayOfNulls<CellData>(64)
        for (row in 0 until 8) {
            for (col in 0 until 8) {
                grid[row * 8 + col] = processCell(frame, gridRect(boardRect, row, col))
                    ?: return "Не удалось прочитать клетки доски"
            }
        }

        // Где белые: нижний ряд светлее верхнего по «подписанной» яркости.
        var bottomSum = 0.0
        var topSum = 0.0
        var bottomCount = 0L
        var topCount = 0L
        for (col in 0 until 8) {
            val bottom = grid[7 * 8 + col]!!
            val top = grid[col]!!
            if (bottom.foregroundPixels > 0) {
                bottomSum += bottom.signedBrightness * bottom.foregroundPixels
                bottomCount += bottom.foregroundPixels
            }
            if (top.foregroundPixels > 0) {
                topSum += top.signedBrightness * top.foregroundPixels
                topCount += top.foregroundPixels
            }
        }
        if (bottomCount > 0 && topCount > 0) {
            whiteBottom = bottomSum / bottomCount > topSum / topCount
        }

        val start = ChessCore.startBoard()
        val occupancy = DoubleArray(64)
        for (row in 0 until 8) {
            for (col in 0 until 8) {
                val file = if (whiteBottom) col else 7 - col
                val rank = if (whiteBottom) 7 - row else row
                occupancy[rank * 8 + file] = grid[row * 8 + col]!!.occupancy
            }
        }

        var maxEmpty = 0.0
        var minPiece = 1.0
        for (s in 0 until 64) {
            if (start[s] == '\u0000') {
                maxEmpty = max(maxEmpty, occupancy[s])
            } else {
                minPiece = min(minPiece, occupancy[s])
            }
        }

        val emptyThreshold = min(
            0.09,
            maxOf(0.025, maxEmpty * 1.8 + 0.005, minPiece * 0.45),
        )

        var foundPieces = 0
        for (s in 0 until 64) {
            if (start[s] != '\u0000' && occupancy[s] >= emptyThreshold) foundPieces++
        }
        if (foundPieces < 30) {
            return "Не видно начальную расстановку: найдено $foundPieces из 32 фигур"
        }

        val learned = ArrayList<Template>(16)
        val seen = HashSet<Char>(16)
        for (row in 0 until 8) {
            for (col in 0 until 8) {
                val file = if (whiteBottom) col else 7 - col
                val rank = if (whiteBottom) 7 - row else row
                val s = rank * 8 + file
                val piece = start[s]
                if (piece == '\u0000') continue
                if (occupancy[s] < emptyThreshold) continue
                if (seen.add(piece)) {
                    learned.add(Template(piece, grid[row * 8 + col]!!.img))
                }
            }
        }

        for (p in "PNBRQKpnbrqk") {
            if (learned.none { it.piece == p }) {
                return "Не найдена фигура '$p'. Проверьте, что доска видна полностью"
            }
        }

        templates = learned
        threshold = emptyThreshold

        val check = classify(frame, boardRect)
        var mismatches = 0
        for (s in 0 until 64) {
            if (check.board[s] != start[s]) mismatches++
        }
        if (!check.valid || mismatches > 0) {
            templates = emptyList()
            threshold = 0.055
            return "Самопроверка не прошла ($mismatches клеток). Крупнее доска или смените тему"
        }
        return null
    }

    fun classify(frame: Frame, boardRect: Rect): Recognized {
        if (!ready || frame.width <= 0 || frame.height <= 0) {
            return Recognized(CharArray(64), 0, 0, 0.0, 0.0, false)
        }
        val board = CharArray(64)
        var unknown = 0
        var pieces = 0
        var scoreSum = 0.0
        var worst = 1.0
        var scored = 0

        for (s in 0 until 64) {
            val cell = processCell(frame, cellRect(boardRect, s)) ?: continue
            if (cell.occupancy < threshold) continue

            var cellMean = 0.0
            for (v in cell.img) cellMean += v
            cellMean /= cell.img.size
            var ss = 0.0
            for (v in cell.img) {
                val d = v - cellMean
                ss += d * d
            }
            val cellNorm = sqrt(ss)

            var bestScore = -2.0
            var bestPiece = '\u0000'
            for (t in templates) {
                val score = t.score(cell.img, cellMean, cellNorm)
                if (score > bestScore) {
                    bestScore = score
                    bestPiece = t.piece
                }
            }
            if (bestPiece == '\u0000') continue

            board[s] = bestPiece
            pieces++
            scoreSum += bestScore
            scored++
            if (bestScore < worst) worst = bestScore
            if (bestScore < 0.5) unknown++
        }

        return Recognized(
            board = board,
            unknown = unknown,
            pieces = pieces,
            meanScore = if (scored > 0) scoreSum / scored else 0.0,
            worstScore = if (scored > 0) worst else 0.0,
            valid = true,
        )
    }

    fun save(file: File): Boolean {
        return try {
            val size = 4 + 8 + 4 + 4 + templates.sumOf { 1 + 8 + CANONICAL * CANONICAL * 4 }
            val buf = ByteBuffer.allocate(size).order(ByteOrder.LITTLE_ENDIAN)
            buf.put('C'.code.toByte())
            buf.put('H'.code.toByte())
            buf.put('T'.code.toByte())
            buf.put('1'.code.toByte())
            buf.putDouble(threshold)
            buf.putInt(if (whiteBottom) 1 else 0)
            buf.putInt(templates.size)
            for (t in templates) {
                buf.put(t.piece.code.toByte())
                buf.putInt(CANONICAL)
                buf.putInt(CANONICAL)
                for (v in t.img) buf.putFloat(v)
            }
            file.outputStream().use { it.write(buf.array()) }
            true
        } catch (_: Throwable) {
            false
        }
    }

    fun load(file: File): Boolean {
        return try {
            val bytes = file.readBytes()
            if (bytes.size < 20) return false
            val buf = ByteBuffer.wrap(bytes).order(ByteOrder.LITTLE_ENDIAN)
            val magic = ByteArray(4)
            buf.get(magic)
            if (magic[0] != 'C'.code.toByte() || magic[1] != 'H'.code.toByte() ||
                magic[2] != 'T'.code.toByte() || magic[3] != '1'.code.toByte()
            ) {
                return false
            }
            val loadedThreshold = buf.double
            val flag = buf.int
            val count = buf.int
            if (count <= 0 || count > 64) return false

            val loaded = ArrayList<Template>(count)
            for (i in 0 until count) {
                val piece = buf.get().toInt().toChar()
                val w = buf.int
                val h = buf.int
                if (w != CANONICAL || h != CANONICAL) return false
                val values = FloatArray(w * h)
                for (j in values.indices) values[j] = buf.float
                loaded.add(Template(piece, values))
            }
            templates = loaded
            threshold = loadedThreshold
            whiteBottom = flag != 0
            true
        } catch (_: Throwable) {
            false
        }
    }

    // ---------------------------------------------------------------- private

    private fun processCell(frame: Frame, rect: Rect): CellData? {
        val left = rect.left.coerceIn(0, frame.width)
        val top = rect.top.coerceIn(0, frame.height)
        val right = rect.right.coerceIn(0, frame.width)
        val bottom = rect.bottom.coerceIn(0, frame.height)
        val w = right - left
        val h = bottom - top
        if (w < 8 || h < 8) return null

        val histogram = IntArray(4096)
        for (y in top until bottom) {
            val row = y * frame.width
            for (x in left until right) {
                val p = frame.argb[row + x]
                val key = (((p shr 16) and 0xF0) shl 4) or
                    ((p shr 8) and 0xF0) or
                    ((p shr 4) and 0x0F)
                histogram[key]++
            }
        }
        var bestBin = 0
        for (i in 1 until 4096) {
            if (histogram[i] > histogram[bestBin]) bestBin = i
        }

        var sumR = 0L
        var sumG = 0L
        var sumB = 0L
        var count = 0L
        for (y in top until bottom) {
            val row = y * frame.width
            for (x in left until right) {
                val p = frame.argb[row + x]
                val key = (((p shr 16) and 0xF0) shl 4) or
                    ((p shr 8) and 0xF0) or
                    ((p shr 4) and 0x0F)
                if (key == bestBin) {
                    sumR += (p shr 16) and 0xFF
                    sumG += (p shr 8) and 0xFF
                    sumB += p and 0xFF
                    count++
                }
            }
        }
        if (count == 0L) return null

        val bgR = sumR.toDouble() / count
        val bgG = sumG.toDouble() / count
        val bgB = sumB.toDouble() / count

        val margin = max(2, min(w, h) / 22)
        val tolerance = 12.0

        val gray = FloatArray(w * h)
        var foreground = 0L
        var inner = 0L
        var signedSum = 0.0

        for (y in 0 until h) {
            val srcRow = (top + y) * frame.width + left
            val dstRow = y * w
            for (x in 0 until w) {
                val p = frame.argb[srcRow + x]
                val r = (p shr 16) and 0xFF
                val g = (p shr 8) and 0xFF
                val b = p and 0xFF
                val border = x < margin || y < margin || x >= w - margin || y >= h - margin

                val diff = maxOf(
                    abs(b - bgB),
                    abs(g - bgG),
                    abs(r - bgR),
                )
                val isPiece = !border && diff > tolerance

                val luminance = 0.114f * b + 0.587f * g + 0.299f * r
                if (isPiece) {
                    gray[dstRow + x] = luminance
                    signedSum += luminance - 128.0
                } else {
                    gray[dstRow + x] = 128.0f
                }

                if (!border) {
                    inner++
                    if (isPiece) foreground++
                }
            }
        }

        val resized = resizeGray(gray, w, h, CANONICAL, CANONICAL)
        return CellData(
            img = resized,
            occupancy = if (inner > 0) foreground.toDouble() / inner else 0.0,
            signedBrightness = if (foreground > 0) signedSum / foreground else 0.0,
            foregroundPixels = foreground,
        )
    }

    private fun resizeGray(src: FloatArray, sw: Int, sh: Int, dw: Int, dh: Int): FloatArray {
        val out = FloatArray(dw * dh)
        val scaleX = sw.toFloat() / dw.toFloat()
        val scaleY = sh.toFloat() / dh.toFloat()
        for (y in 0 until dh) {
            val fy = (y + 0.5f) * scaleY - 0.5f
            val y0 = floor(fy).toInt()
            val ty = fy - y0
            val cy0 = y0.coerceIn(0, sh - 1)
            val cy1 = (y0 + 1).coerceIn(0, sh - 1)
            for (x in 0 until dw) {
                val fx = (x + 0.5f) * scaleX - 0.5f
                val x0 = floor(fx).toInt()
                val tx = fx - x0
                val cx0 = x0.coerceIn(0, sw - 1)
                val cx1 = (x0 + 1).coerceIn(0, sw - 1)

                val topV = src[cy0 * sw + cx0] * (1.0f - tx) + src[cy0 * sw + cx1] * tx
                val bottomV = src[cy1 * sw + cx0] * (1.0f - tx) + src[cy1 * sw + cx1] * tx
                out[y * dw + x] = topV * (1.0f - ty) + bottomV * ty
            }
        }
        return out
    }

    private fun gridRect(boardRect: Rect, row: Int, col: Int): Rect {
        val x0 = boardRect.left
        val y0 = boardRect.top
        val w = boardRect.width()
        val h = boardRect.height()
        return Rect(
            x0 + (w * col) / 8,
            y0 + (h * row) / 8,
            x0 + (w * (col + 1)) / 8,
            y0 + (h * (row + 1)) / 8,
        )
    }

    private fun cellRect(boardRect: Rect, square: Int): Rect {
        val file = square % 8
        val rank = square / 8
        val col = if (whiteBottom) file else 7 - file
        val row = if (whiteBottom) 7 - rank else rank
        return gridRect(boardRect, row, col)
    }
}
