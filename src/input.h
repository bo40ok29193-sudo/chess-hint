// Автоигра: превращает ход UCI в реальное перетаскивание фигуры мышью
// по области доски. Движение с человекоподобной кривой и случайными паузами,
// чтобы кликер не выглядел как робот.
#pragma once

#include <windows.h>

#include <string>

namespace cheat {

// Центр клетки (file 0..7 = a..h, rank 0..7 = 1..8) в экранных координатах.
bool squareCenter(const RECT& board, bool whiteBottom, int file, int rank, POINT& out);

// Проигрывает ход "e2e4" (или "e7e8q") перетаскиванием. Возвращает false,
// если строка хода некорректна. Результат самого клика по сайту не проверяется.
bool playUciMove(const RECT& board, bool whiteBottom, const std::string& uci,
                 const std::string& promotionKey, bool promotionClick);

}  // namespace cheat
