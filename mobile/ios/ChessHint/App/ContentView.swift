import PhotosUI
import SwiftUI
import WebKit

@main
struct ChessHintApp: App {
    var body: some Scene {
        WindowGroup {
            ContentView()
        }
    }
}

struct EngineWebView: UIViewRepresentable {
    let engine: EngineHost

    func makeUIView(context: Context) -> WKWebView {
        engine.webView
    }

    func updateUIView(_ uiView: WKWebView, context: Context) {}
}

struct ContentView: View {

    @StateObject private var state = AppState()
    @State private var pickerItem: PhotosPickerItem?
    @Environment(\.scenePhase) private var scenePhase

    private let accent = Color(red: 1.0, green: 0.62, blue: 0.26)
    private let card = Color(red: 0.09, green: 0.10, blue: 0.12)
    private let cream = Color(red: 1.0, green: 0.91, blue: 0.82)

    var body: some View {
        ZStack {
            Color(red: 0.063, green: 0.071, blue: 0.078).ignoresSafeArea()

            VStack(spacing: 9) {
                header
                imageArea
                infoBar
                controls
            }
            .padding(.horizontal, 12)
            .padding(.vertical, 10)

            EngineWebView(engine: state.engine)
                .frame(width: 1, height: 1)
                .opacity(0.01)
                .allowsHitTesting(false)
        }
        .preferredColorScheme(.dark)
        .onChange(of: pickerItem) { item in
            guard let item else { return }
            Task {
                if let data = try? await item.loadTransferable(type: Data.self),
                   let image = UIImage(data: data) {
                    await MainActor.run { state.setImage(image) }
                }
            }
        }
        .onChange(of: scenePhase) { phase in
            if phase == .active {
                state.analyzeLatestIfNeeded()
            }
        }
        .onOpenURL { url in
            state.handleURL(url)
        }
    }

    // MARK: - Секции

    private var header: some View {
        HStack(alignment: .firstTextBaseline) {
            Text("Chess Hint")
                .font(.system(size: 24, weight: .semibold, design: .rounded))
                .foregroundColor(cream)
            Spacer()
            Text(state.engineReady ? "движок готов" : "запуск движка…")
                .font(.system(size: 11))
                .foregroundColor(state.engineReady ? Color.green.opacity(0.8) : Color.gray)
        }
    }

    private var imageArea: some View {
        GeometryReader { geo in
            let layout = ImageLayout(image: state.image, container: geo.size)

            ZStack {
                RoundedRectangle(cornerRadius: 14, style: .continuous)
                    .fill(card)

                if let image = state.image {
                    Image(uiImage: image)
                        .resizable()
                        .frame(width: layout.display.width, height: layout.display.height)
                        .position(
                            x: layout.origin.x + layout.display.width / 2,
                            y: layout.origin.y + layout.display.height / 2
                        )

                    Canvas { context, _ in
                        drawBoardFrame(context: &context, layout: layout)
                        drawHints(context: &context, layout: layout)
                    }
                    .contentShape(Rectangle())
                    .gesture(dragGesture(layout: layout))
                } else {
                    VStack(spacing: 8) {
                        Image(systemName: "square.grid.3x3")
                            .font(.system(size: 34))
                            .foregroundColor(accent)
                        Text("Сделайте скриншот партии")
                            .font(.system(size: 14))
                            .foregroundColor(.gray)
                    }
                }
            }
            .clipShape(RoundedRectangle(cornerRadius: 14, style: .continuous))
        }
    }

    private var infoBar: some View {
        VStack(alignment: .leading, spacing: 4) {
            Text(state.status)
                .font(.system(size: 12.5, weight: .medium))
                .foregroundColor(cream)
                .lineLimit(2)

            if !state.fen.isEmpty {
                Text(state.fen)
                    .font(.system(size: 10, design: .monospaced))
                    .foregroundColor(.gray)
                    .lineLimit(1)
                    .truncationMode(.middle)
            }
        }
        .frame(maxWidth: .infinity, alignment: .leading)
        .padding(10)
        .background(
            RoundedRectangle(cornerRadius: 12, style: .continuous)
                .fill(card)
        )
    }

    private var controls: some View {
        VStack(spacing: 8) {
            HStack(spacing: 8) {
                Button {
                    state.analyzeLatest()
                } label: {
                    controlLabel(
                        "Последний скриншот",
                        system: "clock.arrow.circlepath",
                        filled: true
                    )
                }

                PhotosPicker(selection: $pickerItem, matching: .images) {
                    controlLabel("Выбрать", system: "photo", filled: false)
                }
            }

            HStack(spacing: 8) {
                Button {
                    state.analyze()
                } label: {
                    controlLabel("Анализ", system: "bolt.fill", filled: false)
                }
                .disabled(state.image == nil)

                Button {
                    state.calibrate()
                } label: {
                    controlLabel("Калибровать", system: "scope", filled: false)
                }
                .disabled(state.image == nil)

                Button {
                    state.swapSide()
                } label: {
                    controlLabel(
                        state.whiteToMove ? "Ход: белые" : "Ход: чёрные",
                        system: "arrow.left.arrow.right",
                        filled: false
                    )
                }
            }

            HStack(spacing: 8) {
                Button {
                    state.flip()
                } label: {
                    controlLabel("Перевернуть", system: "arrow.up.arrow.down", filled: false)
                }

                Button {
                    state.clearTemplates()
                } label: {
                    controlLabel("Сброс", system: "trash", filled: false)
                }
            }

            HStack(spacing: 6) {
                Toggle("", isOn: Binding(
                    get: { state.autoAnalyze },
                    set: { state.setAutoAnalyze($0) }
                ))
                .labelsHidden()
                .toggleStyle(.switch)
                .tint(accent)

                Text("Автоанализ нового скриншота при открытии")
                    .font(.system(size: 11))
                    .foregroundColor(.gray)

                Spacer()
            }
        }
    }

    private func controlLabel(_ text: String, system: String, filled: Bool) -> some View {
        HStack(spacing: 5) {
            Image(systemName: system)
                .font(.system(size: 12, weight: .semibold))
            Text(text)
                .font(.system(size: 12.5, weight: .semibold))
        }
        .frame(maxWidth: .infinity)
        .padding(.vertical, 11)
        .foregroundColor(filled ? Color(red: 0.07, green: 0.08, blue: 0.09) : Color(red: 1, green: 0.85, blue: 0.63))
        .background(
            RoundedRectangle(cornerRadius: 12, style: .continuous)
                .fill(filled ? accent : Color.white.opacity(0.07))
        )
        .overlay(
            RoundedRectangle(cornerRadius: 12, style: .continuous)
                .stroke(Color.white.opacity(filled ? 0 : 0.12), lineWidth: 1)
        )
    }

    // MARK: - Жест выбора доски

    private func dragGesture(layout: ImageLayout) -> some Gesture {
        DragGesture(minimumDistance: 8, coordinateSpace: .local)
            .onChanged { value in
                guard layout.display.width > 1, layout.display.height > 1 else { return }
                let a = normalize(value.startLocation, layout)
                let b = normalize(value.location, layout)
                state.boardNorm = CGRect(
                    x: min(a.x, b.x),
                    y: min(a.y, b.y),
                    width: abs(a.x - b.x),
                    height: abs(a.y - b.y)
                )
            }
            .onEnded { _ in
                state.persistBoard()
            }
    }

    private func normalize(_ point: CGPoint, _ layout: ImageLayout) -> CGPoint {
        CGPoint(
            x: min(max((point.x - layout.origin.x) / layout.display.width, 0), 1),
            y: min(max((point.y - layout.origin.y) / layout.display.height, 0), 1)
        )
    }

    // MARK: - Отрисовка поверх скриншота

    private func drawBoardFrame(context: inout GraphicsContext, layout: ImageLayout) {
        let rect = layout.boardRect(normalized: state.boardNorm)
        guard rect.width > 8, rect.height > 8 else { return }

        context.stroke(
            Path(roundedRect: rect, cornerRadius: 4),
            with: .color(accent.opacity(0.9)),
            lineWidth: 2
        )

        var grid = Path()
        for i in 1..<8 {
            let x = rect.minX + rect.width * CGFloat(i) / 8
            let y = rect.minY + rect.height * CGFloat(i) / 8
            grid.move(to: CGPoint(x: x, y: rect.minY))
            grid.addLine(to: CGPoint(x: x, y: rect.maxY))
            grid.move(to: CGPoint(x: rect.minX, y: y))
            grid.addLine(to: CGPoint(x: rect.maxX, y: y))
        }
        context.stroke(grid, with: .color(.white.opacity(0.16)), lineWidth: 0.7)
    }

    private func drawHints(context: inout GraphicsContext, layout: ImageLayout) {
        guard !state.hints.isEmpty else { return }
        let rect = layout.boardRect(normalized: state.boardNorm)
        guard rect.width > 40, rect.height > 40 else { return }

        let colors: [Color] = [
            accent,
            Color(red: 0.31, green: 0.64, blue: 1.0),
            Color(red: 0.69, green: 0.42, blue: 1.0)
        ]

        for (i, hint) in state.hints.prefix(3).enumerated() {
            guard let squares = uciSquares(hint.uci) else { continue }
            let start = squareCenter(squares.0, board: rect)
            let end = squareCenter(squares.1, board: rect)
            let cell = min(rect.width, rect.height) / 8
            drawArrow(
                context: &context,
                from: start,
                to: end,
                cell: cell,
                color: colors[i % colors.count],
                strong: i == 0
            )
        }
    }

    private func squareCenter(_ square: Int, board: CGRect) -> CGPoint {
        let file = square % 8
        let rank = square / 8
        let col = state.whiteBottom ? file : 7 - file
        let row = state.whiteBottom ? 7 - rank : rank
        let cellW = board.width / 8
        let cellH = board.height / 8
        return CGPoint(
            x: board.minX + (CGFloat(col) + 0.5) * cellW,
            y: board.minY + (CGFloat(row) + 0.5) * cellH
        )
    }

    private func drawArrow(
        context: inout GraphicsContext,
        from: CGPoint,
        to: CGPoint,
        cell: CGFloat,
        color: Color,
        strong: Bool
    ) {
        let dx = to.x - from.x
        let dy = to.y - from.y
        let length = (dx * dx + dy * dy).squareRoot()
        guard length > 4 else { return }

        let ux = dx / length
        let uy = dy / length
        let head = cell * (strong ? 0.42 : 0.34)
        let opacity = strong ? 0.92 : 0.66
        let shaftEnd = CGPoint(x: to.x - ux * head * 0.85, y: to.y - uy * head * 0.85)

        var shaft = Path()
        shaft.move(to: from)
        shaft.addLine(to: shaftEnd)
        context.stroke(
            shaft,
            with: .color(color.opacity(opacity)),
            style: StrokeStyle(lineWidth: max(3, cell * (strong ? 0.13 : 0.08)), lineCap: .round)
        )

        let base = CGPoint(x: to.x - ux * head, y: to.y - uy * head)
        let perp = CGPoint(x: -uy, y: ux)
        let half = head * 0.52

        var triangle = Path()
        triangle.move(to: to)
        triangle.addLine(to: CGPoint(x: base.x + perp.x * half, y: base.y + perp.y * half))
        triangle.addLine(to: CGPoint(x: base.x - perp.x * half, y: base.y - perp.y * half))
        triangle.closeSubpath()
        context.fill(triangle, with: .color(color.opacity(opacity)))
    }

    private func uciSquares(_ uci: String) -> (Int, Int)? {
        let chars = Array(uci)
        guard chars.count >= 4 else { return nil }
        let file0 = chars[0]
        let rank0 = chars[1]
        let file1 = chars[2]
        let rank1 = chars[3]
        guard file0 >= "a", file0 <= "h", file1 >= "a", file1 <= "h",
              rank0 >= "1", rank0 <= "8", rank1 >= "1", rank1 <= "8",
              let f0 = file0.asciiValue, let f1 = file1.asciiValue,
              let r0 = rank0.asciiValue, let r1 = rank1.asciiValue else {
            return nil
        }
        let from = Int(r0 - 49) * 8 + Int(f0 - 97)
        let to = Int(r1 - 49) * 8 + Int(f1 - 97)
        return (from, to)
    }
}

struct ImageLayout {
    let display: CGSize
    let origin: CGPoint

    init(image: UIImage?, container: CGSize) {
        guard let image,
              image.size.width > 0,
              image.size.height > 0,
              container.width > 1,
              container.height > 1 else {
            display = .zero
            origin = .zero
            return
        }
        let scale = min(
            container.width / image.size.width,
            container.height / image.size.height
        )
        let width = image.size.width * scale
        let height = image.size.height * scale
        display = CGSize(width: width, height: height)
        origin = CGPoint(
            x: (container.width - width) / 2,
            y: (container.height - height) / 2
        )
    }

    func boardRect(normalized: CGRect) -> CGRect {
        CGRect(
            x: origin.x + normalized.minX * display.width,
            y: origin.y + normalized.minY * display.height,
            width: normalized.width * display.width,
            height: normalized.height * display.height
        )
    }
}
