// Захват области экрана через GDI (BitBlt) в память.
#pragma once

#include <windows.h>

#include "image.h"

class ScreenCapture {
 public:
  ScreenCapture() = default;
  ~ScreenCapture() { release(); }

  ScreenCapture(const ScreenCapture&) = delete;
  ScreenCapture& operator=(const ScreenCapture&) = delete;

  // rect задаётся в координатах виртуального рабочего стола.
  bool grab(const RECT& rect, Image& out);

 private:
  void ensure(int width, int height);
  void release();

  HDC mem_ = nullptr;
  HBITMAP bitmap_ = nullptr;
  HGDIOBJ oldBitmap_ = nullptr;
  void* bits_ = nullptr;
  int width_ = 0;
  int height_ = 0;
};
