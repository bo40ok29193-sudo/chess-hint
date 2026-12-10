import Combine
import Foundation
import UIKit

struct EngineHint: Identifiable, Equatable {
    let id: Int
    var uci: String
    var score: String
    var depth: Int
}

/// Состояние экрана анализа скриншотов.
final class AppState: ObservableObject {

    let engine = EngineHost()
    let recognizer = Recognizer()

    @Published var image: UIImage?
    @Published var frame: FrameImage?
    @Published var boardNorm = CGRect(x: 0.06, y: 0.20, width: 0.88, height: 0.60)
    @Published var whiteBottom = true
    @Published var whiteToMove = true
    @Published var status = "Загрузите скриншот партии"
    @Published var hints: [EngineHint] = []
    @Published var fen = ""
    @Published var engineReady = false

    private var token = 0
    private var info: [Int: EngineHint] = [:]
    private var lastFen = ""

    init() {
        recognizer.load()
        whiteBottom = recognizer.whiteBottom
        if recognizer.ready {
            status = "Шаблоны загружены. Выберите скриншот и нажмите «Анализ»"
        }
        engine.onLine = { [weak self] token, line in
            self?.handleEngineLine(token: token, line: line)
        }
        engine.onReady = { [weak self] in
            self?.engineReady = true
        }
    }

    var calibrated: Bool { recognizer.ready }

    func setImage(_ image: UIImage) {
        guard let frame = FrameImage.from(uiImage: image) else {
            status = "Не удалось прочитать изображение"
            return
        }
        self.image = image
        self.frame = frame
        self.hints = []
        self.fen = ""
        if recognizer.ready {
            status = "Скриншот загружен. Обведите доску и нажмите «Анализ»"
        } else {
            status = "Обведите доску на начальной позиции и нажмите «Калибровать»"
        }
    }

    func calibrate() {
        guard let frame else {
            status = "Сначала выберите скриншот"
            return
        }
        let rect = pixelRect(frame)
        guard rect.width >= 160, rect.height >= 160 else {
            status = "Рамка мала — обведите доску шире"
            return
        }
        if let error = recognizer.calibrate(frame: frame, boardRect: rect) {
            status = "Калибровка: \(error)"
            return
        }
        recognizer.save()
        whiteBottom = recognizer.whiteBottom
        status = "Калибровка готова. Обведите доску на текущей позиции и нажмите «Анализ»"
        analyze()
    }

    func analyze() {
        guard let frame, recognizer.ready else {
            status = "Сначала откалибруйте доску на начальной позиции"
            return
        }
        let rect = pixelRect(frame)
        let recognized = recognizer.classify(frame: frame, boardRect: rect)
        guard recognized.valid, recognized.pieces >= 2 else {
            status = "Доска не распознана — проверьте рамку и ориентацию"
            return
        }
        let fen = ChessCore.analysisFen(board: recognized.board, whiteToMove: whiteToMove)
        self.fen = fen
        lastFen = fen
        info = [:]
        hints = []
        token += 1
        status = "Анализ… (\(recognized.pieces) фигур)"
        engine.analyze(token: token, fen: fen, movetimeMs: 1600)
    }

    func clearTemplates() {
        recognizer.clear()
        hints = []
        fen = ""
        status = "Шаблоны удалены. Калибруйте на начальной позиции"
    }

    func flip() {
        whiteBottom.toggle()
        recognizer.setOrientation(whiteBottom: whiteBottom)
        status = whiteBottom ? "Ориентация: белые снизу" : "Ориентация: белые сверху"
        if recognizer.ready {
            analyze()
        }
    }

    func swapSide() {
        whiteToMove.toggle()
        status = whiteToMove ? "Ход белых" : "Ход чёрных"
        if !fen.isEmpty {
            analyze()
        }
    }

    // MARK: - Движок

    private func handleEngineLine(token: Int, line: String) {
        guard token == self.token else { return }
        if line.hasPrefix("info") {
            parseInfo(line)
        } else if line.hasPrefix("bestmove") {
            let parts = line.split(separator: " ")
            guard parts.count >= 2 else { return }
            let move = String(parts[1])
            if move == "(none)" || move.isEmpty { return }

            var list = info.values.sorted { $0.id < $1.id }
            if list.isEmpty {
                list = [EngineHint(id: 1, uci: move, score: "", depth: 0)]
            }
            hints = list
            let first = list[0]
            status = [first.uci, first.score, first.depth > 0 ? "d\(first.depth)" : ""]
                .filter { !$0.isEmpty }
                .joined(separator: "  ")
        } else if line.hasPrefix("readyok") {
            engineReady = true
        }
    }

    private func parseInfo(_ line: String) {
        let tokens = line.split(separator: " ").map(String.init)
        var depth = 0
        var index = 1
        var score = ""
        var pv = ""
        var i = 0
        while i < tokens.count {
            switch tokens[i] {
            case "depth":
                depth = intValue(tokens, i + 1) ?? depth
                i += 1
            case "multipv":
                index = intValue(tokens, i + 1) ?? index
                i += 1
            case "score":
                let kind = tokens[safe: i + 1]
                let value = intValue(tokens, i + 2) ?? 0
                if kind == "cp" {
                    score = String(format: "%+.2f", Double(value) / 100.0)
                } else if kind == "mate" {
                    score = "#\(value)"
                }
                i += 2
            case "pv":
                pv = tokens[safe: i + 1] ?? pv
                i = tokens.count
            default:
                break
            }
            i += 1
        }
        if pv.isEmpty { return }
        info[index] = EngineHint(
            id: index,
            uci: pv,
            score: score.isEmpty ? "?" : score,
            depth: depth
        )
    }

    private func intValue(_ tokens: [String], _ index: Int) -> Int? {
        guard let raw = tokens[safe: index] else { return nil }
        return Int(raw)
    }

    private func pixelRect(_ frame: FrameImage) -> CGRect {
        let rect = boardNorm.standardized
        return CGRect(
            x: rect.minX * CGFloat(frame.width),
            y: rect.minY * CGFloat(frame.height),
            width: rect.width * CGFloat(frame.width),
            height: rect.height * CGFloat(frame.height)
        )
    }
}

extension Array {
    subscript(safe index: Int) -> Element? {
        indices.contains(index) ? self[index] : nil
    }
}
