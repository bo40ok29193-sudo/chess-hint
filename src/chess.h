// Минимальное представление шахматной позиции: доска, FEN,
// отслеживание изменений между кадрами (какой ход был сделан).
#pragma once

#include <array>
#include <string>

namespace chess {

// Индекс клетки: 0 = a1, 7 = h1, 8 = a2, ..., 63 = h8.
// Большие буквы — белые, маленькие — чёрные, 0 — пусто.
struct Board {
  std::array<char, 64> sq{};

  bool operator==(const Board& other) const { return sq == other.sq; }
  bool operator!=(const Board& other) const { return !(*this == other); }
};

struct Position {
  Board b;
  bool whiteToMove = true;
  // Битовая маска: 1 = K, 2 = Q, 4 = k, 8 = q.
  int castling = 0x0F;
  int epSquare = -1;  // индекс клетки или -1
  int halfmove = 0;
  int fullmove = 1;

  std::string fen() const;
};

Board startBoard();
Position startPosition();

// Разбор FEN. Возвращает false при ошибке формата.
bool parseFen(const std::string& fen, Position& out);

// Применяет разницу между текущей доской и новой.
// Возвращает false, если изменение нельзя истолковать как один ход.
// При успехе обновляет pos и записывает ход в нотации UCI (например, "e2e4").
bool applyBoardDiff(Position& pos, const Board& next, std::string& uciOut);

// Текстовая диаграмма для консоли.
std::string boardToAscii(const Board& b);

// Преобразование индекса в поле ("e4").
std::string squareName(int index);

}  // namespace chess
