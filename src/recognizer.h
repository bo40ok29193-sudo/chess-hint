// Распознавание доски по скриншоту.
//
// Идея: калибруемся на начальной позиции. Каждая клетка нормируется —
// фон квадрата заменяется нейтральным серым, остаются только пиксели фигуры.
// За счёт этого шаблон фигуры не зависит от цвета поля, подсветки хода и т.п.
// Дальше клетка сравнивается с шаблонами по нормированной кросс-корреляции.
#pragma once

#include <windows.h>

#include <string>
#include <vector>

#include "chess.h"
#include "image.h"

struct Recognized {
  chess::Board board{};
  int unknown = 0;       // клетки, где лучший шаблон дал низкий балл
  int pieces = 0;        // сколько фигур найдено
  double meanScore = 0.0;
  double worstScore = 1.0;
  bool valid = false;
};

class Recognizer {
 public:
  static constexpr int kCanonicalSize = 48;

  // Ожидает, что на экране начальная расстановка.
  // boardRect — область доски в координатах изображения screen (обычно 0,0,w,h).
  bool calibrate(const Image& screen, const RECT& boardRect, std::string& err);
  bool classify(const Image& screen, Recognized& out) const;

  bool ready() const { return !templates_.empty(); }

  // Сохранение/загрузка выученных шаблонов, чтобы не калиброваться каждый запуск.
  bool saveTemplates(const std::string& path) const;
  bool loadTemplates(const std::string& path);
  const RECT& boardRect() const { return boardRect_; }
  void setBoardRect(const RECT& rect) { boardRect_ = rect; }
  bool whiteBottom() const { return whiteBottom_; }
  void setWhiteBottom(bool value) { whiteBottom_ = value; }
  double emptyThreshold() const { return emptyThreshold_; }
  int templateCount() const { return static_cast<int>(templates_.size()); }

 private:
  struct Template {
    char piece = 0;
    GrayImage img;
  };

  struct CellData {
    GrayImage img;
    double occupancy = 0.0;
    double signedBrightness = 0.0;  // >0 — светлые пиксели, <0 — тёмные
    long long foregroundPixels = 0;
  };

  static CellData processCell(const Image& screen, const RECT& rect);
  RECT gridRect(int row, int col) const;
  RECT cellRect(int square) const;

  RECT boardRect_{};
  bool whiteBottom_ = true;
  std::vector<Template> templates_;
  double emptyThreshold_ = 0.055;
};
