#include "config.h"

#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <string>

void Config::load(const std::string& path) {
  std::ifstream in(path);
  if (!in) return;

  std::string line;
  while (std::getline(in, line)) {
    if (!line.empty() && line.back() == '\r') line.pop_back();
    if (line.empty() || line[0] == '#' || line[0] == ';') continue;
    const size_t eq = line.find('=');
    if (eq == std::string::npos) continue;

    const std::string key = line.substr(0, eq);
    const std::string value = line.substr(eq + 1);

    if (key == "board") {
      int l = 0, t = 0, r = 0, b = 0;
      if (std::sscanf(value.c_str(), "%d,%d,%d,%d", &l, &t, &r, &b) == 4 && r > l && b > t) {
        boardRect.left = l;
        boardRect.top = t;
        boardRect.right = r;
        boardRect.bottom = b;
        haveBoardRect = true;
      }
    } else if (key == "white_bottom") {
      whiteBottom = value != "0";
    } else if (key == "engine") {
      enginePath = value;
    } else if (key == "movetime") {
      movetimeMs = std::atoi(value.c_str());
    } else if (key == "capture_ms") {
      captureMs = std::atoi(value.c_str());
    } else if (key == "overlay") {
      showOverlay = value != "0";
    } else if (key == "fen") {
      fen = value;
    } else if (key == "threads") {
      threads = std::atoi(value.c_str());
    } else if (key == "hash") {
      hashMb = std::atoi(value.c_str());
    } else if (key == "multipv") {
      multiPv = std::atoi(value.c_str());
    } else if (key == "autoplay") {
      autoPlay = value != "0";
    } else if (key == "autoplay_side") {
      autoPlaySide = value;
    } else if (key == "autoplay_delay") {
      autoPlayDelayMs = std::atoi(value.c_str());
    } else if (key == "promotion_key") {
      promotionKey = value;
    } else if (key == "promotion_click") {
      promotionClick = value != "0";
    }
  }

  if (movetimeMs < 50) movetimeMs = 50;
  if (movetimeMs > 20000) movetimeMs = 20000;
  if (captureMs < 80) captureMs = 80;
  if (captureMs > 2000) captureMs = 2000;
  if (threads < 1) threads = 1;
  if (threads > 64) threads = 64;
  if (hashMb < 16) hashMb = 16;
  if (hashMb > 2048) hashMb = 2048;
  if (multiPv < 1) multiPv = 1;
  if (multiPv > 5) multiPv = 5;
  if (autoPlayDelayMs < 0) autoPlayDelayMs = 0;
  if (autoPlayDelayMs > 3000) autoPlayDelayMs = 3000;
  if (autoPlaySide != "white" && autoPlaySide != "black") autoPlaySide = "both";
  if (promotionKey.empty()) promotionKey = "auto";
}

void Config::save(const std::string& path) const {
  std::ofstream out(path, std::ios::trunc);
  if (!out) return;

  out << "# Chess hint config\n";
  if (haveBoardRect) {
    out << "board=" << boardRect.left << "," << boardRect.top << "," << boardRect.right
        << "," << boardRect.bottom << "\n";
  }
  out << "white_bottom=" << (whiteBottom ? 1 : 0) << "\n";
  out << "engine=" << enginePath << "\n";
  out << "movetime=" << movetimeMs << "\n";
  out << "capture_ms=" << captureMs << "\n";
  out << "overlay=" << (showOverlay ? 1 : 0) << "\n";
  out << "threads=" << threads << "\n";
  out << "hash=" << hashMb << "\n";
  out << "multipv=" << multiPv << "\n";
  out << "autoplay=" << (autoPlay ? 1 : 0) << "\n";
  out << "autoplay_side=" << autoPlaySide << "\n";
  out << "autoplay_delay=" << autoPlayDelayMs << "\n";
  out << "promotion_key=" << promotionKey << "\n";
  out << "promotion_click=" << (promotionClick ? 1 : 0) << "\n";
  if (!fen.empty()) out << "fen=" << fen << "\n";
}
