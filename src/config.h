// Конфигурация: область доски, движок, тайминги, автопилот. Хранится рядом с exe.
#pragma once

#include <windows.h>

#include <string>

struct Config {
  RECT boardRect{};
  bool haveBoardRect = false;
  bool whiteBottom = true;
  std::string enginePath = "stockfish.exe";
  int movetimeMs = 800;
  int captureMs = 250;
  bool showOverlay = true;
  std::string fen;  // последняя известная позиция

  // Движок.
  int threads = 2;
  int hashMb = 64;
  int multiPv = 3;

  // Автопилот: сам двигает фигуру мышью.
  bool autoPlay = false;
  std::string autoPlaySide = "both";  // white | black | both
  int autoPlayDelayMs = 250;
  std::string promotionKey = "auto";
  bool promotionClick = false;

  void load(const std::string& path);
  void save(const std::string& path) const;
};
