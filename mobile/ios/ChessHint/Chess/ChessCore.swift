import Foundation

enum ChessCore {
    static let empty: Character = "."

    static func isWhite(_ c: Character) -> Bool { c >= "A" && c <= "Z" }
    static func isPawn(_ c: Character) -> Bool { c == "P" || c == "p" }
    static func isKing(_ c: Character) -> Bool { c == "K" || c == "k" }

    static func startBoard() -> [Character] {
        var board = [Character](repeating: empty, count: 64)
        let whiteBack = Array("RNBQKBNR")
        let blackBack = Array("rnbqkbnr")
        for file in 0..<8 {
            board[file] = whiteBack[file]
            board[8 + file] = "P"
            board[48 + file] = "p"
            board[56 + file] = blackBack[file]
        }
        return board
    }

    final class Position {
        var board: [Character]
        var whiteToMove = true
        var castling = 0x0F
        var epSquare = -1
        var halfmove = 0
        var fullmove = 1

        init(board: [Character] = ChessCore.startBoard()) {
            self.board = board
        }

        func copy() -> Position {
            let p = Position(board: board)
            p.whiteToMove = whiteToMove
            p.castling = castling
            p.epSquare = epSquare
            p.halfmove = halfmove
            p.fullmove = fullmove
            return p
        }

        func fen() -> String {
            var out = ""
            for rank in stride(from: 7, through: 0, by: -1) {
                var emptyCount = 0
                for file in 0..<8 {
                    let c = board[rank * 8 + file]
                    if c == ChessCore.empty {
                        emptyCount += 1
                    } else {
                        if emptyCount > 0 {
                            out += String(emptyCount)
                            emptyCount = 0
                        }
                        out.append(c)
                    }
                }
                if emptyCount > 0 { out += String(emptyCount) }
                if rank > 0 { out += "/" }
            }
            out += " "
            out += whiteToMove ? "w" : "b"
            out += " "

            var rights = ""
            if castling & 1 != 0 { rights += "K" }
            if castling & 2 != 0 { rights += "Q" }
            if castling & 4 != 0 { rights += "k" }
            if castling & 8 != 0 { rights += "q" }
            out += rights.isEmpty ? "-" : rights

            out += " "
            out += epSquare >= 0 && epSquare < 64 ? squareName(epSquare) : "-"
            out += " \(halfmove) \(fullmove)"
            return out
        }
    }

    static func startPosition() -> Position {
        Position()
    }

    static func squareName(_ index: Int) -> String {
        let file = Character(UnicodeScalar(97 + index % 8)!)
        let rank = Character(UnicodeScalar(49 + index / 8)!)
        return "\(file)\(rank)"
    }

    static func parseFen(_ fen: String) -> Position? {
        let parts = fen.split(whereSeparator: { $0.isWhitespace }).map(String.init)
        guard parts.count >= 4 else { return nil }
        let placement = Array(parts[0])
        let side = parts[1]
        let rights = parts[2]
        let enPassant = Array(parts[3])

        let parsed = Position(board: [Character](repeating: empty, count: 64))
        var rank = 7
        var file = 0
        for c in placement {
            if c == "/" {
                if file != 8 { return nil }
                rank -= 1
                file = 0
                if rank < 0 { return nil }
                continue
            }
            if let value = c.wholeNumberValue, value >= 1, value <= 8 {
                file += value
                if file > 8 { return nil }
                continue
            }
            if file >= 8 || rank < 0 { return nil }
            parsed.board[rank * 8 + file] = c
            file += 1
        }
        if rank != 0 || file != 8 { return nil }

        parsed.whiteToMove = side != "b"
        parsed.castling = 0
        if rights.contains("K") { parsed.castling |= 1 }
        if rights.contains("Q") { parsed.castling |= 2 }
        if rights.contains("k") { parsed.castling |= 4 }
        if rights.contains("q") { parsed.castling |= 8 }

        parsed.epSquare = -1
        if enPassant.count == 2,
           enPassant[0] >= "a", enPassant[0] <= "h",
           enPassant[1] >= "1", enPassant[1] <= "8",
           let fileChar = enPassant[0].asciiValue,
           let rankChar = enPassant[1].asciiValue {
            parsed.epSquare = Int(rankChar - 49) * 8 + Int(fileChar - 97)
        }

        parsed.halfmove = parts.count > 4 ? Int(parts[4]) ?? 0 : 0
        parsed.fullmove = parts.count > 5 ? Int(parts[5]) ?? 1 : 1
        if parsed.halfmove < 0 { parsed.halfmove = 0 }
        if parsed.fullmove < 1 { parsed.fullmove = 1 }
        return parsed
    }

    /// FEN для движка по распознанной доске. Права на рокировку
    /// восстанавливаются по королю и ладьям на начальных клетках.
    static func analysisFen(board: [Character], whiteToMove: Bool) -> String {
        let position = Position(board: board)
        position.whiteToMove = whiteToMove
        position.castling = castlingRights(board)
        position.epSquare = -1
        position.halfmove = 0
        position.fullmove = 1
        return position.fen()
    }

    /// Если новая доска отличается от предыдущей ровно на один ход,
    /// возвращает сторону хода для новой позиции.
    static func sideAfterMove(
        previous: [Character],
        previousSide: Bool,
        next: [Character]
    ) -> Bool? {
        guard previous != next else { return nil }
        let position = Position(board: previous)
        position.whiteToMove = previousSide
        guard applyBoardDiff(position, next) != nil else { return nil }
        return !previousSide
    }

    private static func castlingRights(_ board: [Character]) -> Int {
        var rights = 0
        if board[4] == "K" {
            if board[7] == "R" { rights |= 1 }
            if board[0] == "R" { rights |= 2 }
        }
        if board[60] == "k" {
            if board[63] == "r" { rights |= 4 }
            if board[56] == "r" { rights |= 8 }
        }
        return rights
    }

    static func applyBoardDiff(_ pos: Position, _ next: [Character]) -> String? {
        var changed: [Int] = []
        for i in 0..<64 where pos.board[i] != next[i] { changed.append(i) }
        if changed.isEmpty || changed.count > 4 { return nil }

        var from = -1
        var to = -1
        var capturedSq = -1
        var castlingMove = false

        switch changed.count {
        case 2:
            let a = changed[0]
            let b = changed[1]
            if pos.board[a] != empty && next[a] == empty {
                from = a
                to = b
            } else if pos.board[b] != empty && next[b] == empty {
                from = b
                to = a
            } else {
                return nil
            }
        case 3:
            var filled = -1
            for s in changed where pos.board[s] == empty && next[s] != empty {
                if filled != -1 { return nil }
                filled = s
            }
            if filled == -1 { return nil }
            for s in changed where s != filled {
                let piece = pos.board[s]
                if piece == empty || next[s] != empty || !isPawn(piece) { return nil }
                if isWhite(piece) == pos.whiteToMove {
                    if from != -1 { return nil }
                    from = s
                } else {
                    if capturedSq != -1 { return nil }
                    capturedSq = s
                }
            }
            if from == -1 || capturedSq == -1 { return nil }
            to = filled
            if abs((to % 8) - (from % 8)) != 1 { return nil }
            if capturedSq != ((from & ~7) | (to & 7)) { return nil }
            if !isPawn(next[to]) || isWhite(next[to]) != pos.whiteToMove { return nil }
        case 4:
            var kingFrom = -1
            var kingTo = -1
            for s in changed {
                if isKing(pos.board[s]) && next[s] == empty { kingFrom = s }
                if isKing(next[s]) && pos.board[s] != next[s] { kingTo = s }
            }
            if kingFrom == -1 || kingTo == -1 { return nil }
            if kingFrom / 8 != kingTo / 8 { return nil }
            if abs((kingTo % 8) - (kingFrom % 8)) != 2 { return nil }
            from = kingFrom
            to = kingTo
            castlingMove = true
        default:
            return nil
        }

        if from < 0 || to < 0 { return nil }
        let mover = pos.board[from]
        if mover == empty { return nil }
        if next[to] == empty { return nil }
        if isWhite(mover) != pos.whiteToMove { return nil }

        let captured = pos.board[to]
        if captured != empty && isWhite(captured) == isWhite(mover) { return nil }

        var placed = next[to]
        var promotion = ""
        if isPawn(mover) {
            let rank = to / 8
            let lastRank = isWhite(mover) ? rank == 7 : rank == 0
            if lastRank {
                if isPawn(placed) {
                    placed = isWhite(mover) ? "Q" : "q"
                    promotion = "q"
                } else {
                    promotion = String(placed).lowercased()
                }
            }
        }
        if isWhite(placed) != isWhite(mover) { return nil }

        var updated = next
        updated[to] = placed
        updated[from] = empty
        if capturedSq >= 0 { updated[capturedSq] = empty }

        var cast = pos.castling
        if isKing(mover) {
            cast = isWhite(mover) ? (cast & ~3) : (cast & ~12)
        }
        func clearCorner(_ square: Int) {
            switch square {
            case 0: cast &= ~2
            case 7: cast &= ~1
            case 56: cast &= ~8
            case 63: cast &= ~4
            default: break
            }
        }
        clearCorner(from)
        clearCorner(to)
        if castlingMove {
            cast = isWhite(mover) ? (cast & ~3) : (cast & ~12)
        }

        var ep = -1
        if isPawn(mover) && abs(to - from) == 16 { ep = (from + to) / 2 }

        let half = (isPawn(mover) || captured != empty || capturedSq >= 0) ? 0 : pos.halfmove + 1
        let full = pos.fullmove + (pos.whiteToMove ? 0 : 1)

        let uci = squareName(from) + squareName(to) + promotion

        pos.board = updated
        pos.castling = cast
        pos.epSquare = ep
        pos.halfmove = half
        pos.fullmove = full
        pos.whiteToMove = !pos.whiteToMove
        return uci
    }

    static func boardEquals(_ a: [Character], _ b: [Character]) -> Bool {
        a == b
    }

    static func hasBothKings(board: [Character]) -> Bool {
        var white = 0
        var black = 0
        for c in board {
            if c == "K" { white += 1 }
            if c == "k" { black += 1 }
        }
        return white == 1 && black == 1
    }
}
