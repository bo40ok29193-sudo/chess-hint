// Простые структуры изображений и операции над ними (без внешних зависимостей).
#pragma once

#include <cstdint>
#include <string>
#include <vector>

// Цветное изображение BGRA, строки сверху вниз.
struct Image {
  int w = 0;
  int h = 0;
  std::vector<uint8_t> px;

  Image() = default;
  Image(int width, int height)
      : w(width), h(height),
        px(static_cast<size_t>(width) * static_cast<size_t>(height) * 4, 0) {}

  bool empty() const { return w <= 0 || h <= 0 || px.empty(); }

  uint8_t* at(int x, int y) {
    return px.data() + (static_cast<size_t>(y) * static_cast<size_t>(w) +
                        static_cast<size_t>(x)) * 4;
  }
  const uint8_t* at(int x, int y) const {
    return px.data() + (static_cast<size_t>(y) * static_cast<size_t>(w) +
                        static_cast<size_t>(x)) * 4;
  }
};

// Один канал (яркость), значения 0..255.
struct GrayImage {
  int w = 0;
  int h = 0;
  std::vector<float> v;

  GrayImage() = default;
  GrayImage(int width, int height)
      : w(width), h(height),
        v(static_cast<size_t>(width) * static_cast<size_t>(height), 0.0f) {}

  bool empty() const { return w <= 0 || h <= 0 || v.empty(); }

  float& at(int x, int y) {
    return v[static_cast<size_t>(y) * static_cast<size_t>(w) + static_cast<size_t>(x)];
  }
  float at(int x, int y) const {
    return v[static_cast<size_t>(y) * static_cast<size_t>(w) + static_cast<size_t>(x)];
  }
};

Image cropImage(const Image& src, int x, int y, int w, int h);
Image resizeImage(const Image& src, int newW, int newH);
GrayImage toGrayImage(const Image& src);
GrayImage resizeGrayImage(const GrayImage& src, int newW, int newH);

// Нормированная кросс-корреляция (NCC), результат в диапазоне [-1, 1].
double nccScore(const GrayImage& a, const GrayImage& b);

// Сохранить PNG (использует GDI+, инициализируется в main).
bool savePng(const Image& img, const std::string& path);
