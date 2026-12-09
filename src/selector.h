// Модальное полноэкранное окно для выбора области доски мышью.
#pragma once

#include <windows.h>

// Возвращает true и заполняет result (координаты экрана) при подтверждении.
bool runBoardSelection(HINSTANCE instance, RECT& result);
