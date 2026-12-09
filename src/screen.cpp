#include "screen.h"

#include <cstring>

bool ScreenCapture::grab(const RECT& rect, Image& out) {
  const int width = rect.right - rect.left;
  const int height = rect.bottom - rect.top;
  if (width <= 0 || height <= 0) return false;

  ensure(width, height);
  if (mem_ == nullptr || bits_ == nullptr) return false;

  HDC screen = GetDC(nullptr);
  if (screen == nullptr) return false;

  const DWORD flags = SRCCOPY | CAPTUREBLT;
  const BOOL ok = BitBlt(mem_, 0, 0, width, height, screen, rect.left, rect.top, flags);
  ReleaseDC(nullptr, screen);
  if (!ok) return false;

  out.w = width;
  out.h = height;
  out.px.resize(static_cast<size_t>(width) * static_cast<size_t>(height) * 4);

  const auto* source = static_cast<const uint8_t*>(bits_);
  const size_t stride = static_cast<size_t>(width) * 4;
  for (int y = 0; y < height; ++y) {
    std::memcpy(out.px.data() + stride * static_cast<size_t>(y),
                source + stride * static_cast<size_t>(y), stride);
  }

  // BitBlt не заполняет альфу — ставим непрозрачность, чтобы PNG сохранялся нормально.
  for (size_t i = 3; i < out.px.size(); i += 4) out.px[i] = 255;
  return true;
}

void ScreenCapture::ensure(int width, int height) {
  if (mem_ != nullptr && width == width_ && height == height_) return;

  release();

  HDC screen = GetDC(nullptr);
  if (screen == nullptr) return;
  mem_ = CreateCompatibleDC(screen);
  ReleaseDC(nullptr, screen);
  if (mem_ == nullptr) return;

  BITMAPINFO info{};
  info.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
  info.bmiHeader.biWidth = width;
  info.bmiHeader.biHeight = -height;  // отрицательная высота = строки сверху вниз
  info.bmiHeader.biPlanes = 1;
  info.bmiHeader.biBitCount = 32;
  info.bmiHeader.biCompression = BI_RGB;

  bitmap_ = CreateDIBSection(mem_, &info, DIB_RGB_COLORS, &bits_, nullptr, 0);
  if (bitmap_ == nullptr) {
    DeleteDC(mem_);
    mem_ = nullptr;
    return;
  }
  oldBitmap_ = SelectObject(mem_, bitmap_);
  width_ = width;
  height_ = height;
}

void ScreenCapture::release() {
  if (mem_ != nullptr) {
    if (oldBitmap_ != nullptr) SelectObject(mem_, oldBitmap_);
    DeleteDC(mem_);
    mem_ = nullptr;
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
