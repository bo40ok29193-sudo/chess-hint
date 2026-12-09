#include "input.h"

#include <cmath>
#include <cstdlib>
#include <random>

namespace cheat {
namespace {

std::mt19937& rng() {
  static std::mt19937 generator(static_cast<unsigned>(GetTickCount64()));
  return generator;
}

int randomInt(int low, int high) {
  if (high <= low) return low;
  std::uniform_int_distribution<int> distribution(low, high);
  return distribution(rng());
}

void sleepMs(int ms) { Sleep(static_cast<DWORD>(ms)); }

void sendMouse(DWORD flags) {
  INPUT input{};
  input.type = INPUT_MOUSE;
  input.mi.dwFlags = flags;
  SendInput(1, &input, sizeof(INPUT));
}

void sendKeyDown(WORD virtualKey) {
  INPUT input{};
  input.type = INPUT_KEYBOARD;
  input.ki.wVk = virtualKey;
  SendInput(1, &input, sizeof(INPUT));
}

void sendKeyUp(WORD virtualKey) {
  INPUT input{};
  input.type = INPUT_KEYBOARD;
  input.ki.wVk = virtualKey;
  input.ki.dwFlags = KEYEVENTF_KEYUP;
  SendInput(1, &input, sizeof(INPUT));
}

void tapKey(char character) {
  SHORT scan = VkKeyScanA(character);
  if (scan == -1) return;
  const WORD virtualKey = static_cast<WORD>(scan & 0xFF);
  sendKeyDown(virtualKey);
  sleepMs(randomInt(15, 35));
  sendKeyUp(virtualKey);
}

double smoothstep(double t) { return t * t * (3.0 - 2.0 * t); }

// Ведёт курсор по лёгкой дуге (квадратичная кривая Безье) за steps шагов.
void moveSmooth(POINT from, POINT to, int steps) {
  const double x0 = from.x;
  const double y0 = from.y;
  const double x1 = to.x;
  const double y1 = to.y;

  const double dx = x1 - x0;
  const double dy = y1 - y0;
  const double length = std::sqrt(dx * dx + dy * dy);

  double controlX = (x0 + x1) * 0.5;
  double controlY = (y0 + y1) * 0.5;
  if (length > 1.0) {
    const double nx = -dy / length;
    const double ny = dx / length;
    const double bow = length * (0.015 + randomInt(0, 60) / 1000.0);
    const double sign = randomInt(0, 1) != 0 ? 1.0 : -1.0;
    controlX += nx * bow * sign;
    controlY += ny * bow * sign;
  }

  const int actualSteps = steps < 4 ? 4 : steps;
  for (int step = 1; step <= actualSteps; ++step) {
    const double t = static_cast<double>(step) / actualSteps;
    const double e = smoothstep(t);
    const double inv = 1.0 - e;
    const double x = inv * inv * x0 + 2.0 * inv * e * controlX + e * e * x1;
    const double y = inv * inv * y0 + 2.0 * inv * e * controlY + e * e * y1;
    SetCursorPos(static_cast<int>(std::lround(x)), static_cast<int>(std::lround(y)));
    sleepMs(randomInt(4, 11));
  }
}

void humanDrag(POINT from, POINT to) {
  POINT current{};
  GetCursorPos(&current);

  moveSmooth(current, from, randomInt(8, 14));
  sleepMs(randomInt(45, 95));

  sendMouse(MOUSEEVENTF_LEFTDOWN);
  sleepMs(randomInt(25, 55));

  moveSmooth(from, to, randomInt(10, 18));
  sleepMs(randomInt(45, 95));

  sendMouse(MOUSEEVENTF_LEFTUP);
}

}  // namespace

bool squareCenter(const RECT& board, bool whiteBottom, int file, int rank, POINT& out) {
  if (file < 0 || file > 7 || rank < 0 || rank > 7) return false;
  const int width = board.right - board.left;
  const int height = board.bottom - board.top;
  if (width <= 0 || height <= 0) return false;

  const int column = whiteBottom ? file : 7 - file;
  const int row = whiteBottom ? 7 - rank : rank;
  const double cellWidth = static_cast<double>(width) / 8.0;
  const double cellHeight = static_cast<double>(height) / 8.0;

  out.x = board.left + static_cast<int>(std::lround((column + 0.5) * cellWidth));
  out.y = board.top + static_cast<int>(std::lround((row + 0.5) * cellHeight));
  return true;
}

bool playUciMove(const RECT& board, bool whiteBottom, const std::string& uci,
                 const std::string& promotionKey, bool promotionClick) {
  if (uci.size() < 4) return false;
  const int fromFile = uci[0] - 'a';
  const int fromRank = uci[1] - '1';
  const int toFile = uci[2] - 'a';
  const int toRank = uci[3] - '1';
  if (fromFile < 0 || fromFile > 7 || fromRank < 0 || fromRank > 7 || toFile < 0 ||
      toFile > 7 || toRank < 0 || toRank > 7) {
    return false;
  }

  POINT from{};
  POINT to{};
  if (!squareCenter(board, whiteBottom, fromFile, fromRank, from) ||
      !squareCenter(board, whiteBottom, toFile, toRank, to)) {
    return false;
  }

  humanDrag(from, to);

  // Превращение: после броска пешки на последнюю горизонталь сайт показывает
  // выбор фигуры. По умолчанию жмём букву (q/r/b/n) — работает на Lichess и там,
  // где включено «всегда ферзь». Клик по центру клетки — запасной вариант.
  if (uci.size() >= 5) {
    const char piece = uci[4];
    char key = piece;
    if (promotionKey.size() == 1 && promotionKey != "auto") {
      key = promotionKey[0];
    }
    if (key >= 'a' && key <= 'z') {
      sleepMs(randomInt(120, 200));
      tapKey(key);
      if (promotionClick) {
        sleepMs(randomInt(90, 150));
        SetCursorPos(to.x, to.y);
        sleepMs(randomInt(20, 45));
        sendMouse(MOUSEEVENTF_LEFTDOWN);
        sleepMs(randomInt(20, 45));
        sendMouse(MOUSEEVENTF_LEFTUP);
      }
    }
  }

  return true;
}

}  // namespace cheat
