package com.d3x.chesshint

/**
 * Минимальная модель позиции: доска, FEN, определение сделанного хода
 * по разнице двух распознанных кадров. Порт chess.cpp из desktop-версии.
 */
object ChessCore {

    fun isWhitePiece(c: Char): Boolean = c in 'A'..'Z'
    fun isPawn(c: Char): Boolean = c == 'P' || c == 'p'
    fun isKing(c: Char): Boolean = c == 'K' || c == 'k'

    fun startBoard(): CharArray {
        val b = CharArray(64)
        val back = "RNBQKBNR"
        for (f in 0 until 8) {
            b[f] = back[f]
            b[8 + f] = 'P'
            b[48 + f] = 'p'
            b[56 + f] = back[f].lowercaseChar()
        }
        return b
    }

    class Position {
        var board: CharArray = CharArray(64)
        var whiteToMove: Boolean = true
        var castling: Int = 0x0F
        var epSquare: Int = -1
        var halfmove: Int = 0
        var fullmove: Int = 1

        fun copy(): Position = Position().also {
            it.board = board.copyOf()
            it.whiteToMove = whiteToMove
            it.castling = castling
            it.epSquare = epSquare
            it.halfmove = halfmove
            it.fullmove = fullmove
        }

        fun fen(): String {
            val out = StringBuilder()
            for (rank in 7 downTo 0) {
                var empty = 0
                for (file in 0 until 8) {
                    val c = board[rank * 8 + file]
                    if (c == '\u0000') {
                        empty++
                    } else {
                        if (empty > 0) {
                            out.append('0' + empty)
                            empty = 0
                        }
                        out.append(c)
                    }
                }
                if (empty > 0) out.append('0' + empty)
                if (rank > 0) out.append('/')
            }
            out.append(' ')
            out.append(if (whiteToMove) 'w' else 'b')
            out.append(' ')

            val rights = StringBuilder()
            if (castling and 1 != 0) rights.append('K')
            if (castling and 2 != 0) rights.append('Q')
            if (castling and 4 != 0) rights.append('k')
            if (castling and 8 != 0) rights.append('q')
            out.append(if (rights.isEmpty()) "-" else rights.toString())

            out.append(' ')
            out.append(if (epSquare in 0..63) squareName(epSquare) else "-")
            out.append(' ')
            out.append(halfmove)
            out.append(' ')
            out.append(fullmove)
            return out.toString()
        }
    }

    fun startPosition(): Position = Position().also {
        it.board = startBoard()
    }

    fun squareName(index: Int): String {
        val file = index % 8
        val rank = index / 8
        return "" + ('a' + file) + ('1' + rank)
    }

    fun parseFen(fen: String): Position? {
        val parts = fen.trim().split(Regex("\\s+"))
        if (parts.size < 4) return null
        val placement = parts[0]
        val side = parts[1]
        val rights = parts[2]
        val enPassant = parts[3]

        val parsed = Position()
        var rank = 7
        var file = 0
        for (c in placement) {
            when {
                c == '/' -> {
                    if (file != 8) return null
                    rank--
                    file = 0
                    if (rank < 0) return null
                }
                c in '1'..'8' -> {
                    file += c - '0'
                    if (file > 8) return null
                }
                else -> {
                    if (file >= 8 || rank < 0) return null
                    parsed.board[rank * 8 + file] = c
                    file++
                }
            }
        }
        if (rank != 0 || file != 8) return null

        parsed.whiteToMove = side != "b"
        parsed.castling = 0
        if (rights.contains('K')) parsed.castling = parsed.castling or 1
        if (rights.contains('Q')) parsed.castling = parsed.castling or 2
        if (rights.contains('k')) parsed.castling = parsed.castling or 4
        if (rights.contains('q')) parsed.castling = parsed.castling or 8

        parsed.epSquare = -1
        if (enPassant.length == 2 && enPassant[0] in 'a'..'h' && enPassant[1] in '1'..'8') {
            parsed.epSquare = (enPassant[1] - '1') * 8 + (enPassant[0] - 'a')
        }

        parsed.halfmove = parts.getOrNull(4)?.toIntOrNull() ?: 0
        parsed.fullmove = parts.getOrNull(5)?.toIntOrNull() ?: 1
        if (parsed.halfmove < 0) parsed.halfmove = 0
        if (parsed.fullmove < 1) parsed.fullmove = 1
        return parsed
    }

    /**
     * Применяет разницу между текущей позицией и новой доской.
     * Возвращает ход в UCI или null, если изменение не похоже на один ход.
     * При успехе мутирует pos (как applyBoardDiff в desktop-версии).
     */
    fun applyBoardDiff(pos: Position, next: CharArray): String? {
        val changed = ArrayList<Int>(4)
        for (i in 0 until 64) {
            if (pos.board[i] != next[i]) changed.add(i)
        }
        if (changed.isEmpty() || changed.size > 4) return null

        var from = -1
        var to = -1
        var capturedSq = -1
        var castlingMove = false

        when (changed.size) {
            2 -> {
                val a = changed[0]
                val b = changed[1]
                when {
                    pos.board[a] != '\u0000' && next[a] == '\u0000' -> {
                        from = a
                        to = b
                    }
                    pos.board[b] != '\u0000' && next[b] == '\u0000' -> {
                        from = b
                        to = a
                    }
                    else -> return null
                }
            }
            3 -> {
                // Взятие на проходе: пешка ушла, вражеская пешка исчезла, клетка заполнилась.
                var filled = -1
                for (s in changed) {
                    if (pos.board[s] == '\u0000' && next[s] != '\u0000') {
                        if (filled != -1) return null
                        filled = s
                    }
                }
                if (filled == -1) return null
                for (s in changed) {
                    if (s == filled) continue
                    val piece = pos.board[s]
                    if (piece == '\u0000' || next[s] != '\u0000' || !isPawn(piece)) return null
                    if (isWhitePiece(piece) == pos.whiteToMove) {
                        if (from != -1) return null
                        from = s
                    } else {
                        if (capturedSq != -1) return null
                        capturedSq = s
                    }
                }
                if (from == -1 || capturedSq == -1) return null
                to = filled
                if (kotlin.math.abs((to % 8) - (from % 8)) != 1) return null
                if (capturedSq != ((from and 7.inv()) or (to and 7))) return null
                if (!isPawn(next[to]) || isWhitePiece(next[to]) != pos.whiteToMove) return null
            }
            4 -> {
                // Рокировка: король сместился на две вертикали, ладья поменяла клетку.
                var kingFrom = -1
                var kingTo = -1
                for (s in changed) {
                    if (isKing(pos.board[s]) && next[s] == '\u0000') kingFrom = s
                    if (isKing(next[s]) && pos.board[s] != next[s]) kingTo = s
                }
                if (kingFrom == -1 || kingTo == -1) return null
                if (kingFrom / 8 != kingTo / 8) return null
                if (kotlin.math.abs((kingTo % 8) - (kingFrom % 8)) != 2) return null
                from = kingFrom
                to = kingTo
                castlingMove = true
            }
            else -> return null
        }

        if (from < 0 || to < 0) return null
        val mover = pos.board[from]
        if (mover == '\u0000') return null
        if (next[to] == '\u0000') return null
        if (isWhitePiece(mover) != pos.whiteToMove) return null

        val captured = pos.board[to]
        if (captured != '\u0000' && isWhitePiece(captured) == isWhitePiece(mover)) return null

        var placed = next[to]
        var promotion = ""
        if (isPawn(mover)) {
            val rank = to / 8
            val lastRank = if (isWhitePiece(mover)) rank == 7 else rank == 0
            if (lastRank) {
                if (isPawn(placed)) {
                    placed = if (isWhitePiece(mover)) 'Q' else 'q'
                    promotion = "q"
                } else {
                    promotion = placed.lowercaseChar().toString()
                }
            }
        }
        if (isWhitePiece(placed) != isWhitePiece(mover)) return null

        val updated = next.copyOf()
        updated[to] = placed
        updated[from] = '\u0000'
        if (capturedSq >= 0) updated[capturedSq] = '\u0000'

        var cast = pos.castling
        if (isKing(mover)) {
            cast = if (isWhitePiece(mover)) cast and 3.inv() else cast and 12.inv()
        }
        fun clearCorner(square: Int) {
            when (square) {
                0 -> cast = cast and 2.inv()
                7 -> cast = cast and 1.inv()
                56 -> cast = cast and 8.inv()
                63 -> cast = cast and 4.inv()
            }
        }
        clearCorner(from)
        clearCorner(to)
        if (castlingMove) {
            cast = if (isWhitePiece(mover)) cast and 3.inv() else cast and 12.inv()
        }

        var ep = -1
        if (isPawn(mover) && kotlin.math.abs(to - from) == 16) ep = (from + to) / 2

        val half = if (isPawn(mover) || captured != '\u0000' || capturedSq >= 0) 0 else pos.halfmove + 1
        val full = pos.fullmove + (if (pos.whiteToMove) 0 else 1)

        val uci = squareName(from) + squareName(to) + promotion

        pos.board = updated
        pos.castling = cast
        pos.epSquare = ep
        pos.halfmove = half
        pos.fullmove = full
        pos.whiteToMove = !pos.whiteToMove
        return uci
    }

    fun boardEquals(a: CharArray, b: CharArray): Boolean = a.contentEquals(b)

    fun hasBothKings(board: CharArray): Boolean {
        var white = 0
        var black = 0
        for (c in board) {
            if (c == 'K') white++
            if (c == 'k') black++
        }
        return white == 1 && black == 1
    }

    fun boardToAscii(b: CharArray): String {
        val out = StringBuilder()
        for (rank in 7 downTo 0) {
            out.append(rank + 1).append(' ')
            for (file in 0 until 8) {
                val c = b[rank * 8 + file]
                out.append(if (c == '\u0000') '.' else c).append(' ')
            }
            out.append('\n')
        }
        out.append("  a b c d e f g h\n")
        return out.toString()
    }
}
