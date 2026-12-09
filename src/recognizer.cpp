#include "recognizer.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <fstream>
#include <utility>

Recognizer::CellData Recognizer::processCell(const Image& screen, const RECT& rect) {
  CellData data;
  const int w = rect.right - rect.left;
  const int h = rect.bottom - rect.top;
  if (w < 8 || h < 8) return data;

  const Image cell = cropImage(screen, rect.left, rect.top, w, h);
  if (cell.empty()) return data;

  // Оценка цвета фона клетки: мода по грубой гистограмме 16x16x16.
  int histogram[4096] = {0};
  for (int y = 0; y < h; ++y) {
    for (int x = 0; x < w; ++x) {
      const uint8_t* p = cell.at(x, y);
      const int key = ((p[0] >> 4) << 8) | ((p[1] >> 4) << 4) | (p[2] >> 4);
      ++histogram[key];
    }
  }
  int bestBin = 0;
  for (int i = 1; i < 4096; ++i) {
    if (histogram[i] > histogram[bestBin]) bestBin = i;
  }

  long long sumB = 0, sumG = 0, sumR = 0, count = 0;
  for (int y = 0; y < h; ++y) {
    for (int x = 0; x < w; ++x) {
      const uint8_t* p = cell.at(x, y);
      const int key = ((p[0] >> 4) << 8) | ((p[1] >> 4) << 4) | (p[2] >> 4);
      if (key == bestBin) {
        sumB += p[0];
        sumG += p[1];
        sumR += p[2];
        ++count;
      }
    }
  }
  if (count == 0) return data;

  const double bgB = static_cast<double>(sumB) / static_cast<double>(count);
  const double bgG = static_cast<double>(sumG) / static_cast<double>(count);
  const double bgR = static_cast<double>(sumR) / static_cast<double>(count);

  const int margin = std::max(2, std::min(w, h) / 22);
  const double tolerance = 12.0;

  GrayImage gray(w, h);
  long long foreground = 0;
  long long inner = 0;
  double signedBrightnessSum = 0.0;

  for (int y = 0; y < h; ++y) {
    for (int x = 0; x < w; ++x) {
      const uint8_t* p = cell.at(x, y);
      const bool border =
          x < margin || y < margin || x >= w - margin || y >= h - margin;

      const double diff = std::max(
          {std::fabs(static_cast<double>(p[0]) - bgB),
           std::fabs(static_cast<double>(p[1]) - bgG),
           std::fabs(static_cast<double>(p[2]) - bgR)});
      const bool isPiece = !border && diff > tolerance;

      const float luminance = 0.114f * p[0] + 0.587f * p[1] + 0.299f * p[2];
      if (isPiece) {
        gray.at(x, y) = luminance;
        signedBrightnessSum += static_cast<double>(luminance) - 128.0;
      } else {
        gray.at(x, y) = 128.0f;
      }

      if (!border) {
        ++inner;
        if (isPiece) ++foreground;
      }
    }
  }

  data.occupancy =
      inner > 0 ? static_cast<double>(foreground) / static_cast<double>(inner) : 0.0;
  data.foregroundPixels = foreground;
  data.signedBrightness =
      foreground > 0 ? signedBrightnessSum / static_cast<double>(foreground) : 0.0;
  data.img = resizeGrayImage(gray, kCanonicalSize, kCanonicalSize);
  return data;
}

RECT Recognizer::gridRect(int row, int col) const {
  const int x0 = boardRect_.left;
  const int y0 = boardRect_.top;
  const int w = boardRect_.right - boardRect_.left;
  const int h = boardRect_.bottom - boardRect_.top;

  RECT r{};
  r.left = x0 + (w * col) / 8;
  r.right = x0 + (w * (col + 1)) / 8;
  r.top = y0 + (h * row) / 8;
  r.bottom = y0 + (h * (row + 1)) / 8;
  return r;
}

RECT Recognizer::cellRect(int square) const {
  const int file = square % 8;
  const int rank = square / 8;
  const int col = whiteBottom_ ? file : 7 - file;
  const int row = whiteBottom_ ? 7 - rank : rank;
  return gridRect(row, col);
}

bool Recognizer::calibrate(const Image& screen, const RECT& boardRect, std::string& err) {
  boardRect_ = boardRect;

  const int width = boardRect.right - boardRect.left;
  const int height = boardRect.bottom - boardRect.top;
  if (screen.empty() || width < 160 || height < 160) {
    err = "Область доски слишком маленькая.";
    return false;
  }

  // Обрабатываем все 64 клетки без привязки к ориентации.
  std::vector<CellData> grid(64);
  for (int row = 0; row < 8; ++row) {
    for (int col = 0; col < 8; ++col) {
      grid[row * 8 + col] = processCell(screen, gridRect(row, col));
    }
  }

  // Где белые? Сравниваем среднюю «подписанную» яркость нижнего и верхнего ряда:
  // у белых фигур она положительная, у чёрных — отрицательная.
  double bottomSum = 0.0, topSum = 0.0;
  long long bottomCount = 0, topCount = 0;
  for (int col = 0; col < 8; ++col) {
    const CellData& bottomCell = grid[7 * 8 + col];
    const CellData& topCell = grid[col];
    if (bottomCell.foregroundPixels > 0) {
      bottomSum += bottomCell.signedBrightness * static_cast<double>(bottomCell.foregroundPixels);
      bottomCount += bottomCell.foregroundPixels;
    }
    if (topCell.foregroundPixels > 0) {
      topSum += topCell.signedBrightness * static_cast<double>(topCell.foregroundPixels);
      topCount += topCell.foregroundPixels;
    }
  }
  if (bottomCount > 0 && topCount > 0) {
    whiteBottom_ = (bottomSum / static_cast<double>(bottomCount)) >
                   (topSum / static_cast<double>(topCount));
  }

  // Заполненность клеток в координатах доски.
  const chess::Board start = chess::startBoard();
  std::vector<double> occupancy(64, 0.0);
  for (int row = 0; row < 8; ++row) {
    for (int col = 0; col < 8; ++col) {
      const int file = whiteBottom_ ? col : 7 - col;
      const int rank = whiteBottom_ ? 7 - row : row;
      occupancy[rank * 8 + file] = grid[row * 8 + col].occupancy;
    }
  }

  double maxEmpty = 0.0;
  double minPiece = 1.0;
  for (int s = 0; s < 64; ++s) {
    if (start.sq[s] == 0) {
      maxEmpty = std::max(maxEmpty, occupancy[s]);
    } else {
      minPiece = std::min(minPiece, occupancy[s]);
    }
  }

  emptyThreshold_ = std::min(
      0.09, std::max({0.025, maxEmpty * 1.8 + 0.005, minPiece * 0.45}));

  int foundPieces = 0;
  for (int s = 0; s < 64; ++s) {
    if (start.sq[s] != 0 && occupancy[s] >= emptyThreshold_) ++foundPieces;
  }
  if (foundPieces < 30) {
    err = "На доске не начальная расстановка (найдено " + std::to_string(foundPieces) +
          " из 32 фигур). Покажите начало партии и повторите калибровку.";
    return false;
  }

  // Собираем шаблоны.
  templates_.clear();
  bool hasType[128] = {false};
  for (int row = 0; row < 8; ++row) {
    for (int col = 0; col < 8; ++col) {
      const int file = whiteBottom_ ? col : 7 - col;
      const int rank = whiteBottom_ ? 7 - row : row;
      const int s = rank * 8 + file;
      if (start.sq[s] == 0) continue;
      if (occupancy[s] < emptyThreshold_) continue;

      Template t;
      t.piece = start.sq[s];
      t.img = grid[row * 8 + col].img;
      templates_.push_back(t);
      hasType[static_cast<unsigned char>(t.piece)] = true;
    }
  }

  const char* allTypes = "PNBRQKpnbrqk";
  for (const char* p = allTypes; *p; ++p) {
    if (!hasType[static_cast<unsigned char>(*p)]) {
      err = std::string("Не найдена фигура '") + *p +
            "'. Проверьте, что доска видна полностью и стоит начальная позиция.";
      templates_.clear();
      return false;
    }
  }

  // Самопроверка: распознаём тот же кадр и сверяем с начальной позицией.
  Recognized check;
  if (!classify(screen, check)) {
    err = "Внутренняя ошибка самопроверки.";
    templates_.clear();
    return false;
  }
  int mismatches = 0;
  for (int s = 0; s < 64; ++s) {
    if (check.board.sq[s] != start.sq[s]) ++mismatches;
  }
  if (mismatches > 0) {
    err = "Самопроверка не прошла (" + std::to_string(mismatches) +
          " клеток). Увеличьте масштаб доски или смените тему оформления.";
    templates_.clear();
    return false;
  }

  err.clear();
  return true;
}

bool Recognizer::classify(const Image& screen, Recognized& out) const {
  out = Recognized{};
  if (!ready() || screen.empty()) return false;

  chess::Board board{};
  double scoreSum = 0.0;
  int scoredCells = 0;

  for (int s = 0; s < 64; ++s) {
    const CellData cell = processCell(screen, cellRect(s));
    if (cell.occupancy < emptyThreshold_) continue;

    double bestScore = -2.0;
    char bestPiece = 0;
    for (const Template& t : templates_) {
      const double score = nccScore(cell.img, t.img);
      if (score > bestScore) {
        bestScore = score;
        bestPiece = t.piece;
      }
    }
    if (bestPiece == 0) continue;

    board.sq[s] = bestPiece;
    ++out.pieces;
    scoreSum += bestScore;
    ++scoredCells;
    out.worstScore = std::min(out.worstScore, bestScore);
    if (bestScore < 0.5) ++out.unknown;
  }

  out.board = board;
  out.meanScore = scoredCells > 0 ? scoreSum / static_cast<double>(scoredCells) : 0.0;
  if (scoredCells == 0) out.worstScore = 0.0;
  out.valid = true;
  return true;
}

bool Recognizer::saveTemplates(const std::string& path) const {
  std::ofstream out(path, std::ios::binary | std::ios::trunc);
  if (!out) return false;

  const char magic[4] = {'C', 'H', 'T', '1'};
  out.write(magic, 4);
  out.write(reinterpret_cast<const char*>(&emptyThreshold_), sizeof(emptyThreshold_));

  const int flag = whiteBottom_ ? 1 : 0;
  out.write(reinterpret_cast<const char*>(&flag), sizeof(flag));

  const int count = static_cast<int>(templates_.size());
  out.write(reinterpret_cast<const char*>(&count), sizeof(count));

  for (const Template& t : templates_) {
    out.write(&t.piece, 1);
    const int w = t.img.w;
    const int h = t.img.h;
    out.write(reinterpret_cast<const char*>(&w), sizeof(w));
    out.write(reinterpret_cast<const char*>(&h), sizeof(h));
    out.write(reinterpret_cast<const char*>(t.img.v.data()),
              static_cast<std::streamsize>(sizeof(float) * t.img.v.size()));
  }
  return out.good();
}

bool Recognizer::loadTemplates(const std::string& path) {
  std::ifstream in(path, std::ios::binary);
  if (!in) return false;

  char magic[4] = {0, 0, 0, 0};
  in.read(magic, 4);
  if (!in || magic[0] != 'C' || magic[1] != 'H' || magic[2] != 'T' || magic[3] != '1') {
    return false;
  }

  double threshold = 0.055;
  in.read(reinterpret_cast<char*>(&threshold), sizeof(threshold));

  int flag = 1;
  in.read(reinterpret_cast<char*>(&flag), sizeof(flag));

  int count = 0;
  in.read(reinterpret_cast<char*>(&count), sizeof(count));
  if (!in || count <= 0 || count > 512) return false;

  std::vector<Template> loaded;
  loaded.reserve(static_cast<size_t>(count));
  for (int i = 0; i < count; ++i) {
    Template t;
    in.read(&t.piece, 1);
    int w = 0;
    int h = 0;
    in.read(reinterpret_cast<char*>(&w), sizeof(w));
    in.read(reinterpret_cast<char*>(&h), sizeof(h));
    if (!in || w <= 0 || h <= 0 || w > 512 || h > 512) return false;

    t.img.w = w;
    t.img.h = h;
    t.img.v.resize(static_cast<size_t>(w) * static_cast<size_t>(h));
    in.read(reinterpret_cast<char*>(t.img.v.data()),
            static_cast<std::streamsize>(sizeof(float) * t.img.v.size()));
    if (!in) return false;
    loaded.push_back(std::move(t));
  }

  templates_ = std::move(loaded);
  emptyThreshold_ = threshold;
  whiteBottom_ = flag != 0;
  return true;
}
