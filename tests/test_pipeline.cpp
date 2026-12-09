// Тесты: шахматная логика (FEN, разбор ходов) и весь конвейер распознавания
// на синтетической доске, отрисованной GDI+.
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include <windows.h>
#include <objidl.h>
#include <gdiplus.h>

#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include "../src/chess.h"
#include "../src/image.h"
#include "../src/recognizer.h"

using Gdiplus::Bitmap;
using Gdiplus::Color;
using Gdiplus::FontFamily;
using Gdiplus::FontStyleRegular;
using Gdiplus::Graphics;
using Gdiplus::GraphicsPath;
using Gdiplus::Matrix;
using Gdiplus::Pen;
using Gdiplus::PointF;
using Gdiplus::RectF;
using Gdiplus::SolidBrush;

namespace {

int g_failures = 0;

void check(bool condition, const std::string& name) {
  if (condition) {
    std::printf("ok   %s\n", name.c_str());
  } else {
    std::printf("FAIL %s\n", name.c_str());
    ++g_failures;
  }
}

void testChessLogic() {
  std::printf("-- chess logic --\n");

  const chess::Position start = chess::startPosition();
  check(start.fen() == "rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR w KQkq - 0 1",
        "start FEN");

  struct Step {
    const char* fen;
    const char* uci;
  };
  const Step steps[] = {
      {"rnbqkbnr/pppppppp/8/8/4P3/8/PPPP1PPP/RNBQKBNR b KQkq e3 0 1", "e2e4"},
      {"rnbqkbnr/pppp1ppp/8/4p3/4P3/8/PPPP1PPP/RNBQKBNR w KQkq e6 0 2", "e7e5"},
      {"rnbqkbnr/pppp1ppp/8/4p3/4P3/5N2/PPPP1PPP/RNBQKB1R b KQkq - 1 2", "g1f3"},
      {"r1bqkbnr/pppp1ppp/2n5/4p3/4P3/5N2/PPPP1PPP/RNBQKB1R w KQkq - 2 3", "b8c6"},
      {"r1bqkbnr/pppp1ppp/2n5/4p3/2B1P3/5N2/PPPP1PPP/RNBQK2R b KQkq - 3 3", "f1c4"},
      {"r1bqkb1r/pppp1ppp/2n2n2/4p3/2B1P3/5N2/PPPP1PPP/RNBQK2R w KQkq - 4 4", "g8f6"},
      {"r1bqkb1r/pppp1ppp/2n2n2/4p3/2B1P3/5N2/PPPP1PPP/RNBQ1RK1 b kq - 5 4", "e1g1"},
  };

  chess::Position position = start;
  for (const Step& step : steps) {
    chess::Position expected;
    if (!chess::parseFen(step.fen, expected)) {
      check(false, std::string("parse FEN for ") + step.uci);
      continue;
    }
    std::string uci;
    const bool applied = chess::applyBoardDiff(position, expected.b, uci);
    check(applied && uci == step.uci, std::string("detect ") + step.uci + " (got " + uci + ")");
    check(position.fen() == step.fen,
          std::string("FEN after ") + step.uci + " (got " + position.fen() + ")");
  }

  // Взятие на проходе.
  {
    chess::Position pos;
    chess::parseFen("rnbqkbnr/1ppppppp/p7/3pP3/8/8/PPPP1PPP/RNBQKBNR w KQkq d6 0 3", pos);
    chess::Position after;
    chess::parseFen("rnbqkbnr/1ppppppp/p2P4/8/8/8/PPPP1PPP/RNBQKBNR b KQkq - 0 3", after);
    std::string uci;
    const bool applied = chess::applyBoardDiff(pos, after.b, uci);
    check(applied && uci == "e5d6", std::string("en passant (got ") + uci + ")");
    check(pos.fen() == after.fen(), "FEN after en passant");
  }

  // Превращение.
  {
    chess::Position pos;
    chess::parseFen("8/P7/8/8/8/8/8/K6k w - - 0 1", pos);
    chess::Position after;
    chess::parseFen("Q7/8/8/8/8/8/8/K6k b - - 0 1", after);
    std::string uci;
    const bool applied = chess::applyBoardDiff(pos, after.b, uci);
    check(applied && uci == "a7a8q", std::string("promotion (got ") + uci + ")");
    check(pos.fen() == after.fen(), "FEN after promotion");
  }

  // Мусорные изменения должны отбрасываться.
  {
    chess::Position pos = chess::startPosition();
    chess::Board garbage = pos.b;
    garbage.sq[10] = 0;
    garbage.sq[30] = 'Q';
    garbage.sq[45] = 'r';
    std::string uci;
    check(!chess::applyBoardDiff(pos, garbage, uci), "reject garbage diff");
  }
}

const wchar_t* glyphFor(char piece) {
  switch (piece >= 'a' ? static_cast<char>(piece - 'a' + 'A') : piece) {
    case 'K': return L"\u265A";
    case 'Q': return L"\u265B";
    case 'R': return L"\u265C";
    case 'B': return L"\u265D";
    case 'N': return L"\u265E";
    case 'P': return L"\u265F";
    default: return L"?";
  }
}

void drawPiece(Graphics& g, char piece, float cellX, float cellY, float cellW, float cellH) {
  const bool white = piece >= 'A' && piece <= 'Z';

  GraphicsPath path;
  FontFamily family(L"Segoe UI Symbol");
  if (!family.IsAvailable()) return;
  path.AddString(glyphFor(piece), -1, &family, FontStyleRegular, cellH * 0.80f,
                 PointF(0.0f, 0.0f), nullptr);

  RectF bounds(0.0f, 0.0f, 0.0f, 0.0f);
  path.GetBounds(&bounds);
  Matrix matrix;
  matrix.Translate(cellX + cellW * 0.5f - (bounds.X + bounds.Width * 0.5f),
                   cellY + cellH * 0.5f - (bounds.Y + bounds.Height * 0.5f));
  path.Transform(&matrix);

  SolidBrush whiteBrush(Color(255, 255, 255, 255));
  SolidBrush blackBrush(Color(255, 34, 34, 34));
  Pen outline(white ? Color(255, 30, 30, 30) : Color(255, 110, 110, 110),
              cellH * 0.022f);
  g.FillPath(white ? &whiteBrush : &blackBrush, &path);
  g.DrawPath(&outline, &path);
}

bool renderBoard(const std::string& fen, const std::vector<int>& highlight, Image& out) {
  const int size = 512;
  const int cell = size / 8;

  chess::Position position;
  if (!chess::parseFen(fen, position)) return false;

  HDC screen = GetDC(nullptr);
  HDC memory = CreateCompatibleDC(screen);
  ReleaseDC(nullptr, screen);

  BITMAPINFO info{};
  info.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
  info.bmiHeader.biWidth = size;
  info.bmiHeader.biHeight = -size;
  info.bmiHeader.biPlanes = 1;
  info.bmiHeader.biBitCount = 32;
  info.bmiHeader.biCompression = BI_RGB;

  void* bits = nullptr;
  HBITMAP bitmap = CreateDIBSection(memory, &info, DIB_RGB_COLORS, &bits, nullptr, 0);
  if (bitmap == nullptr) {
    DeleteDC(memory);
    return false;
  }
  HGDIOBJ old = SelectObject(memory, bitmap);

  {
    Bitmap canvas(size, size, size * 4, PixelFormat32bppARGB, static_cast<BYTE*>(bits));
    Graphics g(&canvas);
    g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
    g.SetTextRenderingHint(Gdiplus::TextRenderingHintAntiAlias);

    for (int row = 0; row < 8; ++row) {
      for (int col = 0; col < 8; ++col) {
        const bool light = ((row + col) % 2) == 0;
        SolidBrush brush(light ? Color(255, 238, 238, 210) : Color(255, 118, 150, 86));
        g.FillRectangle(&brush, col * cell, row * cell, cell, cell);
      }
    }

    for (const int square : highlight) {
      const int col = square % 8;
      const int row = 7 - square / 8;
      SolidBrush brush(Color(110, 246, 246, 105));
      g.FillRectangle(&brush, col * cell, row * cell, cell, cell);
    }

    for (int square = 0; square < 64; ++square) {
      const char piece = position.b.sq[square];
      if (piece == 0) continue;
      const int col = square % 8;
      const int row = 7 - square / 8;
      drawPiece(g, piece, static_cast<float>(col * cell), static_cast<float>(row * cell),
                static_cast<float>(cell), static_cast<float>(cell));
    }
  }

  out.w = size;
  out.h = size;
  out.px.resize(static_cast<size_t>(size) * size * 4);
  const auto* source = static_cast<const uint8_t*>(bits);
  std::memcpy(out.px.data(), source, out.px.size());
  for (size_t i = 3; i < out.px.size(); i += 4) out.px[i] = 255;

  SelectObject(memory, old);
  DeleteObject(bitmap);
  DeleteDC(memory);
  return true;
}

void testRecognitionPipeline() {
  std::printf("-- recognition pipeline --\n");

  RECT rect{0, 0, 512, 512};
  Recognizer recognizer;

  Image startImage;
  check(renderBoard("rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR w KQkq - 0 1", {},
                    startImage),
        "render start board");

  std::string error;
  const bool calibrated = recognizer.calibrate(startImage, rect, error);
  check(calibrated, "calibrate on start board: " + error);
  if (!calibrated) return;

  check(recognizer.whiteBottom(), "orientation detected (white at bottom)");
  check(recognizer.templateCount() >= 12, "templates collected");

  Recognized startResult;
  check(recognizer.classify(startImage, startResult), "classify start board");
  check(startResult.board == chess::startBoard(), "start board recognized exactly");
  check(startResult.unknown == 0, "no uncertain cells on start board");

  // Ход 1.e4.
  Image afterE4;
  check(renderBoard("rnbqkbnr/pppppppp/8/8/4P3/8/PPPP1PPP/RNBQKBNR b KQkq e3 0 1", {},
                    afterE4),
        "render board after e4");

  Recognized e4Result;
  recognizer.classify(afterE4, e4Result);
  const std::string expectedFen = "rnbqkbnr/pppppppp/8/8/4P3/8/PPPP1PPP/RNBQKBNR b KQkq e3 0 1";
  chess::Position position = chess::startPosition();
  std::string uci;
  const bool detected = chess::applyBoardDiff(position, e4Result.board, uci);
  check(detected && uci == "e2e4", std::string("detect e2e4 (got ") + uci + ")");
  check(position.fen() == expectedFen, std::string("FEN after e4 (got ") + position.fen() + ")");
  std::printf("     e4: pieces=%d unknown=%d mean=%.3f worst=%.3f\n", e4Result.pieces,
              e4Result.unknown, e4Result.meanScore, e4Result.worstScore);

  // Тот же ход, но с подсветкой последнего хода (как на сайтах).
  Image highlighted;
  check(renderBoard("rnbqkbnr/pppppppp/8/8/4P3/8/PPPP1PPP/RNBQKBNR b KQkq e3 0 1", {12, 28},
                    highlighted),
        "render board with last-move highlight");

  Recognized highlightedResult;
  recognizer.classify(highlighted, highlightedResult);
  chess::Position highlightedPosition = chess::startPosition();
  std::string highlightedUci;
  const bool highlightedDetected =
      chess::applyBoardDiff(highlightedPosition, highlightedResult.board, highlightedUci);
  check(highlightedDetected && highlightedUci == "e2e4",
        std::string("highlight does not break detection (got ") + highlightedUci + ")");
  check(highlightedPosition.fen() == expectedFen, "FEN after highlighted e4");
  std::printf("     highlighted: pieces=%d unknown=%d mean=%.3f\n",
              highlightedResult.pieces, highlightedResult.unknown,
              highlightedResult.meanScore);
}

}  // namespace

int main() {
  Gdiplus::GdiplusStartupInput input;
  ULONG_PTR token = 0;
  if (Gdiplus::GdiplusStartup(&token, &input, nullptr) != Gdiplus::Ok) {
    std::printf("GDI+ startup failed\n");
    return 2;
  }

  testChessLogic();
  testRecognitionPipeline();

  Gdiplus::GdiplusShutdown(token);

  std::printf("\n%s (%d failures)\n", g_failures == 0 ? "ALL TESTS PASSED" : "TESTS FAILED",
              g_failures);
  return g_failures == 0 ? 0 : 1;
}
