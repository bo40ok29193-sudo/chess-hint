import Foundation
import UIKit

/// Кадр в формате RGB: R в младших 8 битах, затем G и B.
struct FrameImage {
    let width: Int
    let height: Int
    let pixels: [UInt32]

    static func from(uiImage image: UIImage) -> FrameImage? {
        guard image.size.width > 0, image.size.height > 0 else { return nil }

        // Приводим изображение к ориентации .up и масштабу 1:1.
        let format = UIGraphicsImageRendererFormat.default()
        format.scale = 1
        format.opaque = true
        let renderer = UIGraphicsImageRenderer(size: image.size, format: format)
        let normalized = renderer.image { _ in
            image.draw(in: CGRect(origin: .zero, size: image.size))
        }
        guard let cg = normalized.cgImage else { return nil }

        let width = cg.width
        let height = cg.height
        guard width > 0, height > 0 else { return nil }

        var pixels = [UInt32](repeating: 0, count: width * height)
        let colorSpace = CGColorSpaceCreateDeviceRGB()
        let bitmapInfo = CGImageAlphaInfo.noneSkipLast.rawValue | CGBitmapInfo.byteOrder32Big.rawValue
        let ok = pixels.withUnsafeMutableBytes { buffer -> Bool in
            guard let ctx = CGContext(
                data: buffer.baseAddress,
                width: width,
                height: height,
                bitsPerComponent: 8,
                bytesPerRow: width * 4,
                space: colorSpace,
                bitmapInfo: bitmapInfo
            ) else { return false }
            ctx.draw(cg, in: CGRect(x: 0, y: 0, width: width, height: height))
            return true
        }
        return ok ? FrameImage(width: width, height: height, pixels: pixels) : nil
    }
}

/// Распознавание доски по скриншоту. Порт recognizer.cpp:
/// фон клетки заменяется серым, фигура остаётся яркостью, клетка
/// масштабируется в 48×48 и сравнивается с шаблонами по NCC.
final class Recognizer {

    static let canonical = 48

    struct Recognized {
        let board: [Character]
        let unknown: Int
        let pieces: Int
        let meanScore: Double
        let worstScore: Double
        let valid: Bool
    }

    struct PieceTemplate: Codable {
        let piece: String
        let size: Int
        let values: [Float]
    }

    private struct Config: Codable {
        let threshold: Double
        let whiteBottom: Bool
        let templates: [PieceTemplate]
    }

    private struct CellData {
        let img: [Float]
        let occupancy: Double
        let signedBrightness: Double
        let foregroundPixels: Int
    }

    private struct RuntimeTemplate {
        let piece: Character
        let values: [Float]
        let mean: Double
        let norm: Double

        init?(_ template: PieceTemplate) {
            guard let ch = template.piece.first,
                  template.size > 0,
                  template.values.count == template.size * template.size else { return nil }
            var sum = 0.0
            for v in template.values { sum += Double(v) }
            let m = sum / Double(template.values.count)
            var ss = 0.0
            for v in template.values {
                let d = Double(v) - m
                ss += d * d
            }
            let n = ss.squareRoot()
            if n < 1e-9 { return nil }
            piece = ch
            values = template.values
            mean = m
            norm = n
        }

        func score(_ cell: [Float], cellMean: Double, cellNorm: Double) -> Double {
            guard cell.count == values.count, cellNorm > 1e-9 else { return 0 }
            var numerator = 0.0
            for i in cell.indices {
                numerator += (Double(cell[i]) - cellMean) * (Double(values[i]) - mean)
            }
            return numerator / (cellNorm * norm)
        }
    }

    private(set) var templates: [PieceTemplate] = []
    private(set) var threshold: Double = 0.055
    private(set) var whiteBottom = true

    private var runtime: [RuntimeTemplate] = []

    var ready: Bool { !runtime.isEmpty }

    private var fileURL: URL {
        let dir = FileManager.default.urls(for: .documentDirectory, in: .userDomainMask)[0]
        return dir.appendingPathComponent("chesshint-templates.json")
    }

    init() {
        load()
    }

    func setOrientation(whiteBottom: Bool) {
        self.whiteBottom = whiteBottom
    }

    @discardableResult
    func load() -> Bool {
        guard let data = try? Data(contentsOf: fileURL),
              let config = try? JSONDecoder().decode(Config.self, from: data) else { return false }
        let parsed = config.templates.compactMap(RuntimeTemplate.init)
        guard !parsed.isEmpty else { return false }
        templates = config.templates
        runtime = parsed
        threshold = config.threshold
        whiteBottom = config.whiteBottom
        return true
    }

    @discardableResult
    func save() -> Bool {
        let config = Config(threshold: threshold, whiteBottom: whiteBottom, templates: templates)
        guard let data = try? JSONEncoder().encode(config) else { return false }
        return (try? data.write(to: fileURL, options: .atomic)) != nil
    }

    func clear() {
        templates = []
        runtime = []
        threshold = 0.055
        try? FileManager.default.removeItem(at: fileURL)
    }

    /// Калибровка на начальной позиции. nil — успех, иначе текст ошибки.
    func calibrate(frame: FrameImage, boardRect: CGRect) -> String? {
        let width = boardRect.width
        let height = boardRect.height
        if frame.width <= 0 || frame.height <= 0 || width < 160 || height < 160 {
            return "Область доски слишком маленькая"
        }

        var grid = [CellData?](repeating: nil, count: 64)
        for row in 0..<8 {
            for col in 0..<8 {
                guard let cell = processCell(frame, gridRect(boardRect, row: row, col: col)) else {
                    return "Не удалось прочитать клетки доски"
                }
                grid[row * 8 + col] = cell
            }
        }

        // Где белые: нижний ряд светлее верхнего по «подписанной» яркости.
        var bottomSum = 0.0
        var topSum = 0.0
        var bottomCount = 0
        var topCount = 0
        for col in 0..<8 {
            if let bottom = grid[7 * 8 + col], bottom.foregroundPixels > 0 {
                bottomSum += bottom.signedBrightness * Double(bottom.foregroundPixels)
                bottomCount += bottom.foregroundPixels
            }
            if let top = grid[col], top.foregroundPixels > 0 {
                topSum += top.signedBrightness * Double(top.foregroundPixels)
                topCount += top.foregroundPixels
            }
        }
        if bottomCount > 0 && topCount > 0 {
            whiteBottom = bottomSum / Double(bottomCount) > topSum / Double(topCount)
        }

        let start = ChessCore.startBoard()
        var occupancy = [Double](repeating: 0, count: 64)
        for row in 0..<8 {
            for col in 0..<8 {
                let file = whiteBottom ? col : 7 - col
                let rank = whiteBottom ? 7 - row : row
                occupancy[rank * 8 + file] = grid[row * 8 + col]?.occupancy ?? 0
            }
        }

        var maxEmpty = 0.0
        var minPiece = 1.0
        for square in 0..<64 {
            if start[square] == ChessCore.empty {
                maxEmpty = max(maxEmpty, occupancy[square])
            } else {
                minPiece = min(minPiece, occupancy[square])
            }
        }

        let emptyThreshold = min(
            0.09,
            max(0.025, max(maxEmpty * 1.8 + 0.005, minPiece * 0.45))
        )

        var foundPieces = 0
        for square in 0..<64 where start[square] != ChessCore.empty {
            if occupancy[square] >= emptyThreshold { foundPieces += 1 }
        }
        if foundPieces < 30 {
            return "Не видно начальную расстановку: найдено \(foundPieces) из 32 фигур"
        }

        var learned: [PieceTemplate] = []
        var seen = Set<Character>()
        for row in 0..<8 {
            for col in 0..<8 {
                let file = whiteBottom ? col : 7 - col
                let rank = whiteBottom ? 7 - row : row
                let square = rank * 8 + file
                let piece = start[square]
                if piece == ChessCore.empty { continue }
                if occupancy[square] < emptyThreshold { continue }
                guard let cell = grid[row * 8 + col] else { continue }
                if seen.insert(piece).inserted {
                    learned.append(
                        PieceTemplate(
                            piece: String(piece),
                            size: Self.canonical,
                            values: cell.img
                        )
                    )
                }
            }
        }

        for piece in "PNBRQKpnbrqk" {
            if !learned.contains(where: { $0.piece.first == piece }) {
                return "Не найдена фигура '\(piece)'. Проверьте, что доска видна полностью"
            }
        }

        templates = learned
        runtime = learned.compactMap(RuntimeTemplate.init)
        threshold = emptyThreshold

        let check = classify(frame: frame, boardRect: boardRect)
        var mismatches = 0
        for square in 0..<64 where check.board[square] != start[square] {
            mismatches += 1
        }
        if !check.valid || mismatches > 0 || runtime.isEmpty {
            templates = []
            runtime = []
            threshold = 0.055
            return "Самопроверка не прошла (\(mismatches) клеток). Крупнее доска или смените тему"
        }
        return nil
    }

    func classify(frame: FrameImage, boardRect: CGRect) -> Recognized {
        var board = [Character](repeating: ChessCore.empty, count: 64)
        guard ready, frame.width > 0, frame.height > 0 else {
            return Recognized(board: board, unknown: 0, pieces: 0,
                              meanScore: 0, worstScore: 0, valid: false)
        }

        var unknown = 0
        var pieces = 0
        var scored = 0
        var scoreSum = 0.0
        var worst = 1.0

        for square in 0..<64 {
            guard let cell = processCell(frame, cellRect(boardRect, square: square)) else { continue }
            if cell.occupancy < threshold { continue }

            var mean = 0.0
            for v in cell.img { mean += Double(v) }
            mean /= Double(cell.img.count)

            var ss = 0.0
            for v in cell.img {
                let d = Double(v) - mean
                ss += d * d
            }
            let norm = ss.squareRoot()

            var bestScore = -2.0
            var bestPiece = ChessCore.empty
            for template in runtime {
                let score = template.score(cell.img, cellMean: mean, cellNorm: norm)
                if score > bestScore {
                    bestScore = score
                    bestPiece = template.piece
                }
            }
            if bestPiece == ChessCore.empty { continue }

            board[square] = bestPiece
            pieces += 1
            scoreSum += bestScore
            scored += 1
            if bestScore < worst { worst = bestScore }
            if bestScore < 0.5 { unknown += 1 }
        }

        return Recognized(
            board: board,
            unknown: unknown,
            pieces: pieces,
            meanScore: scored > 0 ? scoreSum / Double(scored) : 0,
            worstScore: scored > 0 ? worst : 0,
            valid: true
        )
    }

    // MARK: - Внутреннее

    private func processCell(_ frame: FrameImage, _ rect: CGRect) -> CellData? {
        let left = max(0, Int(rect.minX.rounded()))
        let top = max(0, Int(rect.minY.rounded()))
        let right = min(frame.width, Int(rect.maxX.rounded()))
        let bottom = min(frame.height, Int(rect.maxY.rounded()))
        let w = right - left
        let h = bottom - top
        if w < 8 || h < 8 { return nil }

        func components(_ pixel: UInt32) -> (Int, Int, Int) {
            (
                Int(pixel & 0xFF),
                Int((pixel >> 8) & 0xFF),
                Int((pixel >> 16) & 0xFF)
            )
        }

        func binKey(_ pixel: UInt32) -> Int {
            let (r, g, b) = components(pixel)
            return ((r & 0xF0) << 4) | (g & 0xF0) | ((b & 0xF0) >> 4)
        }

        var histogram = [Int](repeating: 0, count: 4096)
        for y in top..<bottom {
            let row = y * frame.width
            for x in left..<right {
                histogram[binKey(frame.pixels[row + x])] += 1
            }
        }

        var bestBin = 0
        for i in 1..<4096 where histogram[i] > histogram[bestBin] {
            bestBin = i
        }

        var sumR = 0
        var sumG = 0
        var sumB = 0
        var count = 0
        for y in top..<bottom {
            let row = y * frame.width
            for x in left..<right {
                let pixel = frame.pixels[row + x]
                if binKey(pixel) == bestBin {
                    let (r, g, b) = components(pixel)
                    sumR += r
                    sumG += g
                    sumB += b
                    count += 1
                }
            }
        }
        if count == 0 { return nil }

        let bgR = Double(sumR) / Double(count)
        let bgG = Double(sumG) / Double(count)
        let bgB = Double(sumB) / Double(count)

        let margin = max(2, min(w, h) / 22)
        let tolerance = 12.0

        var gray = [Float](repeating: 128, count: w * h)
        var foreground = 0
        var inner = 0
        var signedSum = 0.0

        for y in 0..<h {
            let srcRow = (top + y) * frame.width + left
            let dstRow = y * w
            for x in 0..<w {
                let (r, g, b) = components(frame.pixels[srcRow + x])
                let border = x < margin || y < margin || x >= w - margin || y >= h - margin

                let diff = max(
                    abs(Double(b) - bgB),
                    max(abs(Double(g) - bgG), abs(Double(r) - bgR))
                )
                let isPiece = !border && diff > tolerance
                let luminance = 0.114 * Double(b) + 0.587 * Double(g) + 0.299 * Double(r)

                if isPiece {
                    gray[dstRow + x] = Float(luminance)
                    signedSum += luminance - 128.0
                } else {
                    gray[dstRow + x] = 128
                }

                if !border {
                    inner += 1
                    if isPiece { foreground += 1 }
                }
            }
        }

        let resized = resizeGray(gray, sw: w, sh: h, dw: Self.canonical, dh: Self.canonical)
        return CellData(
            img: resized,
            occupancy: inner > 0 ? Double(foreground) / Double(inner) : 0,
            signedBrightness: foreground > 0 ? signedSum / Double(foreground) : 0,
            foregroundPixels: foreground
        )
    }

    private func resizeGray(_ src: [Float], sw: Int, sh: Int, dw: Int, dh: Int) -> [Float] {
        var out = [Float](repeating: 0, count: dw * dh)
        let scaleX = Float(sw) / Float(dw)
        let scaleY = Float(sh) / Float(dh)
        for y in 0..<dh {
            let fy = (Float(y) + 0.5) * scaleY - 0.5
            let y0 = Int(fy.rounded(.down))
            let ty = fy - Float(y0)
            let cy0 = min(max(y0, 0), sh - 1)
            let cy1 = min(max(y0 + 1, 0), sh - 1)
            for x in 0..<dw {
                let fx = (Float(x) + 0.5) * scaleX - 0.5
                let x0 = Int(fx.rounded(.down))
                let tx = fx - Float(x0)
                let cx0 = min(max(x0, 0), sw - 1)
                let cx1 = min(max(x0 + 1, 0), sw - 1)

                let topV = src[cy0 * sw + cx0] * (1 - tx) + src[cy0 * sw + cx1] * tx
                let bottomV = src[cy1 * sw + cx0] * (1 - tx) + src[cy1 * sw + cx1] * tx
                out[y * dw + x] = topV * (1 - ty) + bottomV * ty
            }
        }
        return out
    }

    private func gridRect(_ boardRect: CGRect, row: Int, col: Int) -> CGRect {
        let w = boardRect.width
        let h = boardRect.height
        return CGRect(
            x: boardRect.minX + w * CGFloat(col) / 8,
            y: boardRect.minY + h * CGFloat(row) / 8,
            width: w / 8,
            height: h / 8
        )
    }

    private func cellRect(_ boardRect: CGRect, square: Int) -> CGRect {
        let file = square % 8
        let rank = square / 8
        let col = whiteBottom ? file : 7 - file
        let row = whiteBottom ? 7 - rank : rank
        return gridRect(boardRect, row: row, col: col)
    }
}
