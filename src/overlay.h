// Прозрачное окно-подсказка поверх доски: стрелки ходов + подпись.
#pragma once

#include <windows.h>

#include <string>
#include <vector>

namespace Gdiplus {
class Graphics;
}

// Рисует стрелки и подпись в произвольный Graphics (например, в bitmap).
// Вынесено отдельно от окна, чтобы это можно было проверить тестом.
void paintOverlay(Gdiplus::Graphics& g, int width, int height, bool whiteBottom,
                  const std::vector<std::string>& moves, const std::string& caption);

class Overlay {
 public:
  bool create(HINSTANCE instance);
  void destroy();

  // board — область доски в координатах экрана.
  // moves — лучшие ходы UCI, первый считается главным (толстая стрелка).
  void render(const RECT& board, bool whiteBottom, const std::vector<std::string>& moves,
              const std::string& caption);
  void hide();

  // true, если окно исключено из захвата экрана (тогда мигать не нужно).
  bool excludedFromCapture() const { return excludedFromCapture_; }

 private:
  static LRESULT CALLBACK windowProc(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam);

  bool ensureSurface(int width, int height);
  void releaseSurface();

  HWND hwnd_ = nullptr;
  HINSTANCE instance_ = nullptr;
  HDC memoryDc_ = nullptr;
  HBITMAP bitmap_ = nullptr;
  HGDIOBJ oldBitmap_ = nullptr;
  void* bits_ = nullptr;
  int width_ = 0;
  int height_ = 0;
  bool excludedFromCapture_ = false;
};
