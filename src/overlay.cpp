#include "overlay.h"

#include <objidl.h>
#include <gdiplus.h>

#include <algorithm>
#include <cmath>

#include "util.h"

using namespace Gdiplus;

#ifndef WDA_EXCLUDEFROMCAPTURE
#define WDA_EXCLUDEFROMCAPTURE 0x00000011
#endif

namespace {

const char* kOverlayClass = "ChessHintOverlayWindow";

struct ArrowStyle {
  Color fill;
  Color outline;
  float scale;
};

// Главный ход — оранжевый, дальше — цвета, контрастные на зелёной доске chess.com.
const ArrowStyle kArrowStyles[] = {
    {Color(210, 255, 120, 0), Color(240, 70, 35, 0), 1.00f},
    {Color(175, 0, 175, 255), Color(215, 0, 110, 235), 0.78f},
    {Color(165, 175, 60, 255), Color(210, 115, 0, 235), 0.64f},
    {Color(155, 255, 105, 200), Color(205, 210, 40, 150), 0.54f},
};

}  // namespace

void paintOverlay(Graphics& g, int width, int height, bool whiteBottom,
                  const std::vector<std::string>& moves, const std::string& caption) {
  g.SetSmoothingMode(SmoothingModeAntiAlias);
  g.SetTextRenderingHint(TextRenderingHintAntiAlias);

  const float cellSize = static_cast<float>(width) / 8.0f;
  const float cellW = static_cast<float>(width) / 8.0f;
  const float cellH = static_cast<float>(height) / 8.0f;

  auto center = [&](int file, int rank) {
    const int col = whiteBottom ? file : 7 - file;
    const int row = whiteBottom ? 7 - rank : rank;
    return PointF((static_cast<float>(col) + 0.5f) * cellW,
                  (static_cast<float>(row) + 0.5f) * cellH);
  };

  auto drawArrow = [&](int fromFile, int fromRank, int toFile, int toRank,
                       const ArrowStyle& style) {
    const PointF from = center(fromFile, fromRank);
    const PointF to = center(toFile, toRank);

    float dx = to.X - from.X;
    float dy = to.Y - from.Y;
    const float length = std::sqrt(dx * dx + dy * dy);
    if (length <= 1.0f) return;

    dx /= length;
    dy /= length;
    const float nx = -dy;
    const float ny = dx;

    const float s = style.scale;
    const float shaft = cellSize * 0.11f * s;
    const float headHalf = cellSize * 0.30f * s;
    const float headLength = std::min(cellSize * 0.42f, length * 0.42f);
    const float startOffset = cellSize * 0.24f;
    const float endOffset = cellSize * 0.10f;

    const PointF base(from.X + dx * startOffset, from.Y + dy * startOffset);
    const PointF tip(to.X - dx * endOffset, to.Y - dy * endOffset);
    const PointF neck(tip.X - dx * headLength, tip.Y - dy * headLength);

    PointF points[7];
    points[0] = PointF(base.X + nx * shaft, base.Y + ny * shaft);
    points[1] = PointF(neck.X + nx * shaft, neck.Y + ny * shaft);
    points[2] = PointF(neck.X + nx * headHalf, neck.Y + ny * headHalf);
    points[3] = tip;
    points[4] = PointF(neck.X - nx * headHalf, neck.Y - ny * headHalf);
    points[5] = PointF(neck.X - nx * shaft, neck.Y - ny * shaft);
    points[6] = PointF(base.X - nx * shaft, base.Y - ny * shaft);

    SolidBrush fill(style.fill);
    Pen outline(style.outline, std::max(1.0f, cellSize * 0.022f));
    g.FillPolygon(&fill, points, 7);
    g.DrawPolygon(&outline, points, 7);

    SolidBrush dot(style.outline);
    const float dotRadius = shaft * 1.5f;
    g.FillEllipse(&dot, base.X - dotRadius, base.Y - dotRadius, dotRadius * 2.0f,
                  dotRadius * 2.0f);
  };

  const size_t arrowCount = std::min<size_t>(moves.size(), 4);
  for (size_t index = 0; index < arrowCount; ++index) {
    const std::string& move = moves[index];
    if (move.size() < 4) continue;
    const int fromFile = move[0] - 'a';
    const int fromRank = move[1] - '1';
    const int toFile = move[2] - 'a';
    const int toRank = move[3] - '1';
    if (fromFile < 0 || fromFile > 7 || fromRank < 0 || fromRank > 7 || toFile < 0 ||
        toFile > 7 || toRank < 0 || toRank > 7) {
      continue;
    }
    drawArrow(fromFile, fromRank, toFile, toRank, kArrowStyles[index]);
  }

  if (!caption.empty()) {
    const std::wstring text = toWide(caption);
    FontFamily family(L"Segoe UI");
    if (family.IsAvailable()) {
      Font font(&family, std::max(12.0f, static_cast<float>(width) / 40.0f),
                FontStyleBold, UnitPixel);
      RectF measured(0.0f, 0.0f, 0.0f, 0.0f);
      g.MeasureString(text.c_str(), -1, &font, PointF(0.0f, 0.0f), &measured);

      const float pad = std::max(4.0f, static_cast<float>(width) / 120.0f);
      const float boxX = static_cast<float>(width) * 0.02f;
      const float boxY = static_cast<float>(height) * 0.02f;
      RectF box(boxX, boxY, measured.Width + pad * 2.0f, measured.Height + pad * 2.0f);

      SolidBrush boxBrush(Color(170, 16, 16, 16));
      g.FillRectangle(&boxBrush, box);
      SolidBrush textBrush(Color(245, 255, 255, 255));
      g.DrawString(text.c_str(), -1, &font, PointF(box.X + pad, box.Y + pad), &textBrush);
    }
  }
}

bool Overlay::create(HINSTANCE instance) {
  instance_ = instance;

  WNDCLASSEXA wc{};
  wc.cbSize = sizeof(wc);
  wc.style = CS_HREDRAW | CS_VREDRAW;
  wc.lpfnWndProc = &Overlay::windowProc;
  wc.hInstance = instance;
  wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
  wc.lpszClassName = kOverlayClass;
  RegisterClassExA(&wc);

  hwnd_ = CreateWindowExA(WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_TOPMOST |
                              WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW,
                          kOverlayClass, "", WS_POPUP, 0, 0, 16, 16, nullptr, nullptr,
                          instance, this);
  if (hwnd_ == nullptr) return false;

  // Пытаемся исключить окно из скриншотов, чтобы стрелка не мешала распознаванию.
  using SetWindowDisplayAffinityFn = BOOL(WINAPI*)(HWND, DWORD);
  HMODULE user32 = GetModuleHandleA("user32.dll");
  auto setAffinity = reinterpret_cast<SetWindowDisplayAffinityFn>(
      GetProcAddress(user32, "SetWindowDisplayAffinity"));
  if (setAffinity != nullptr) {
    excludedFromCapture_ = setAffinity(hwnd_, WDA_EXCLUDEFROMCAPTURE) != FALSE;
  }
  return true;
}

void Overlay::destroy() {
  releaseSurface();
  if (hwnd_ != nullptr) {
    DestroyWindow(hwnd_);
    hwnd_ = nullptr;
  }
}

void Overlay::hide() {
  if (hwnd_ != nullptr) ShowWindow(hwnd_, SW_HIDE);
}

void Overlay::render(const RECT& board, bool whiteBottom,
                     const std::vector<std::string>& moves, const std::string& caption) {
  if (hwnd_ == nullptr) return;

  const int width = board.right - board.left;
  const int height = board.bottom - board.top;
  if (width <= 0 || height <= 0) return;
  if (!ensureSurface(width, height)) return;

  {
    Bitmap bitmap(width, height, width * 4, PixelFormat32bppPARGB,
                  static_cast<BYTE*>(bits_));
    if (bitmap.GetLastStatus() == Ok) {
      Graphics g(&bitmap);
      g.SetCompositingMode(CompositingModeSourceCopy);
      g.Clear(Color(0, 0, 0, 0));
      g.SetCompositingMode(CompositingModeSourceOver);
      paintOverlay(g, width, height, whiteBottom, moves, caption);
    }
  }

  HDC screen = GetDC(nullptr);
  if (screen != nullptr) {
    POINT destination{board.left, board.top};
    SIZE size{width, height};
    POINT source{0, 0};
    BLENDFUNCTION blend{};
    blend.BlendOp = AC_SRC_OVER;
    blend.SourceConstantAlpha = 255;
    blend.AlphaFormat = AC_SRC_ALPHA;
    UpdateLayeredWindow(hwnd_, screen, &destination, &size, memoryDc_, &source, 0, &blend,
                        ULW_ALPHA);
    ReleaseDC(nullptr, screen);
    ShowWindow(hwnd_, SW_SHOWNOACTIVATE);
  }
}

bool Overlay::ensureSurface(int width, int height) {
  if (memoryDc_ != nullptr && width == width_ && height == height_) return true;
  releaseSurface();

  HDC screen = GetDC(nullptr);
  if (screen == nullptr) return false;
  memoryDc_ = CreateCompatibleDC(screen);
  ReleaseDC(nullptr, screen);
  if (memoryDc_ == nullptr) return false;

  BITMAPINFO info{};
  info.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
  info.bmiHeader.biWidth = width;
  info.bmiHeader.biHeight = -height;
  info.bmiHeader.biPlanes = 1;
  info.bmiHeader.biBitCount = 32;
  info.bmiHeader.biCompression = BI_RGB;

  bitmap_ = CreateDIBSection(memoryDc_, &info, DIB_RGB_COLORS, &bits_, nullptr, 0);
  if (bitmap_ == nullptr) {
    releaseSurface();
    return false;
  }
  oldBitmap_ = SelectObject(memoryDc_, bitmap_);
  width_ = width;
  height_ = height;
  return true;
}

void Overlay::releaseSurface() {
  if (memoryDc_ != nullptr) {
    if (oldBitmap_ != nullptr) SelectObject(memoryDc_, oldBitmap_);
    DeleteDC(memoryDc_);
    memoryDc_ = nullptr;
  }
  if (bitmap_ != nullptr) {
    DeleteObject(bitmap_);
    bitmap_ = nullptr;
  }
  oldBitmap_ = nullptr;
  bits_ = nullptr;
  width_ = 0;
  height_ = 0;
}

LRESULT CALLBACK Overlay::windowProc(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam) {
  switch (message) {
    case WM_NCCREATE:
      SetWindowLongPtrA(hwnd, GWLP_USERDATA,
                        reinterpret_cast<LONG_PTR>(
                            reinterpret_cast<CREATESTRUCTA*>(lParam)->lpCreateParams));
      break;
    case WM_ERASEBKGND:
      return 1;
    default:
      break;
  }
  return DefWindowProcA(hwnd, message, wParam, lParam);
}
