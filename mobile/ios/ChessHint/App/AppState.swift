import Combine
import Foundation
import Photos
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
    @Published var status = "Сделайте скриншот партии и нажмите «Последний скриншот»"
    @Published var hints: [EngineHint] = []
    @Published var fen = ""
    @Published var engineReady = false
    @Published var autoAnalyze = true

    private var token = 0
    private var info: [Int: EngineHint] = [:]
    private var lastFen = ""
    private let defaults = UserDefaults.standard
    private var lastAnalyzedShot: Date?
    private var previousBoard: [Character]?
    private var loadingShot = false
    private var hasSavedBoard = false

    init() {
        recognizer.load()
        whiteBottom = recognizer.whiteBottom
        autoAnalyze = defaults.object(forKey: "autoAnalyze") as? Bool ?? true
        if let stored = defaults.array(forKey: "boardNorm") as? [Double], stored.count == 4 {
            boardNorm = CGRect(
                x: stored[0], y: stored[1], width: stored[2], height: stored[3]
            )
            hasSavedBoard = true
        }
        if recognizer.ready {
            status = "Шаблоны загружены. Нажмите «Последний скриншот»"
        }
        engine.onLine = { [weak self] token, line in
            self?.handleEngineLine(token: token, line: line)
        }
        engine.onReady = { [weak self] in
            self?.engineReady = true
        }
    }

    var calibrated: Bool { recognizer.ready }

    func setAutoAnalyze(_ enabled: Bool) {
        autoAnalyze = enabled
        defaults.set(enabled, forKey: "autoAnalyze")
        if enabled {
            analyzeLatestIfNeeded()
        }
    }

    /// Запоминает рамку доски, чтобы не обводить её каждый раз.
    func persistBoard() {
        let rect = boardNorm.standardized
        defaults.set(
            [rect.minX, rect.minY, rect.width, rect.height].map { Double($0) },
            forKey: "boardNorm"
        )
        hasSavedBoard = true
    }

    func handleURL(_ url: URL) {
        guard url.scheme == "chesshint" else { return }
        analyzeLatest()
    }

    /// Самый свежий скриншот из Фото: загрузить и сразу проанализировать.
    func analyzeLatest() {
        guard !loadingShot else { return }
        loadingShot = true
        status = "Ищу последний скриншот…"
        newestScreenshot(requestPermission: true) { [weak self] image, date in
            guard let self else { return }
            self.loadingShot = false
            guard let image else {
                self.status = "Скриншот не найден. Разрешите доступ к Фото в настройках"
                return
            }
            self.lastAnalyzedShot = date
            self.setImage(image)
            self.calibrateIfNeededThenAnalyze()
        }
    }

    /// Вызывается при возврате в приложение: анализирует только новый снимок.
    func analyzeLatestIfNeeded() {
        guard autoAnalyze, recognizer.ready, !loadingShot else { return }
        let auth = PHPhotoLibrary.authorizationStatus(for: .readWrite)
        guard auth == .authorized || auth == .limited else { return }
        loadingShot = true
        newestScreenshot(requestPermission: false) { [weak self] image, date in
            guard let self else { return }
            self.loadingShot = false
            guard let image else { return }
            if let date, let last = self.lastAnalyzedShot, date <= last { return }
            self.lastAnalyzedShot = date
            self.setImage(image)
            self.analyze()
        }
    }

    /// Первый запуск: если на снимке начальная позиция — калибруемся сами.
    private func calibrateIfNeededThenAnalyze() {
        if !recognizer.ready {
            guard let frame else { return }
            let rect = pixelRect(frame)
            guard rect.width >= 160, rect.height >= 160 else {
                status = "Обведите доску на снимке начальной позиции и нажмите «Калибровать»"
                return
            }
            if let error = recognizer.calibrate(frame: frame, boardRect: rect) {
                status = "Калибровка: \(error)"
                return
            }
            recognizer.save()
            persistBoard()
            whiteBottom = recognizer.whiteBottom
        }
        analyze()
    }

    func setImage(_ image: UIImage) {
        guard let frame = FrameImage.from(uiImage: image) else {
            status = "Не удалось прочитать изображение"
            return
        }
        self.image = image
        self.frame = frame
        self.hints = []
        self.fen = ""
        if !hasSavedBoard {
            let aspect = CGFloat(frame.width) / CGFloat(frame.height)
            var width = 0.94
            var height = 0.90
            if aspect >= 1 {
                width = height / aspect
            } else {
                height = width * aspect
            }
            width = min(0.94, max(0.30, width))
            height = min(0.90, max(0.30, height))
            boardNorm = CGRect(
                x: (1 - width) / 2,
                y: 0.50 - height / 2,
                width: width,
                height: height
            )
        }
        if recognizer.ready {
            status = "Скриншот загружен. Нажмите «Анализ»"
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
        persistBoard()
        whiteBottom = recognizer.whiteBottom
        status = "Калибровка готова"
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

        // Сторона хода: если доска изменилась ровно на один ход — выводим её сами.
        if let previous = previousBoard,
           let inferred = ChessCore.sideAfterMove(
               previous: previous,
               previousSide: whiteToMove,
               next: recognized.board
           ) {
            whiteToMove = inferred
        }
        previousBoard = recognized.board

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

    private func newestScreenshot(
        requestPermission: Bool,
        completion: @escaping (UIImage?, Date?) -> Void
    ) {
        let handle: (PHAuthorizationStatus) -> Void = { auth in
            guard auth == .authorized || auth == .limited else {
                DispatchQueue.main.async { completion(nil, nil) }
                return
            }

            let options = PHFetchOptions()
            options.sortDescriptors = [NSSortDescriptor(key: "creationDate", ascending: false)]
            options.fetchLimit = 100
            let assets = PHAsset.fetchAssets(with: .image, options: options)

            var chosen: PHAsset?
            assets.enumerateObjects { asset, _, stop in
                if asset.mediaSubtypes.contains(.photoScreenshot) {
                    chosen = asset
                    stop.pointee = true
                }
            }
            guard let asset = chosen ?? assets.firstObject else {
                DispatchQueue.main.async { completion(nil, nil) }
                return
            }

            let request = PHImageRequestOptions()
            request.isNetworkAccessAllowed = true
            request.deliveryMode = .highQualityFormat
            PHImageManager.default().requestImageDataAndOrientation(
                for: asset,
                options: request
            ) { data, _, _, info in
                let cancelled = (info?[PHImageCancelledKey] as? Bool) ?? false
                let image = data.flatMap { UIImage(data: $0) }
                DispatchQueue.main.async {
                    completion(cancelled ? nil : image, asset.creationDate)
                }
            }
        }

        let current = PHPhotoLibrary.authorizationStatus(for: .readWrite)
        switch current {
        case .notDetermined where requestPermission:
            PHPhotoLibrary.requestAuthorization(for: .readWrite) { status in
                handle(status)
            }
        case .notDetermined:
            completion(nil, nil)
        default:
            handle(current)
        }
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
