#include "selector.h"

#include <windowsx.h>

#include <algorithm>

namespace {

const char* kSelectorClass = "ChessHintBoardSelector";

struct SelectionState {
  bool done = false;
  bool cancel = false;
  bool dragging = false;
  bool haveRect = false;
  POINT dragStart{};
  POINT lastPoint{};
  RECT rect{};
  POINT origin{};
  HDC shotDc = nullptr;
  HBITMAP shotBitmap = nullptr;
  HGDIOBJ shotOld = nullptr;
  void* shotBits = nullptr;
  int shotW = 0;
  int shotH = 0;
};

RECT normalizeRect(POINT a, POINT b) {
  RECT r{};
  r.left = std::min(a.x, b.x);
  r.top = std::min(a.y, b.y);
  r.right = std::max(a.x, b.x);
  r.bottom = std::max(a.y, b.y);
  return r;
}

void prepareBackground(SelectionState& state, const RECT& virtualScreen) {
  state.origin.x = virtualScreen.left;
  state.origin.y = virtualScreen.top;
  state.shotW = virtualScreen.right - virtualScreen.left;
  state.shotH = virtualScreen.bottom - virtualScreen.top;
  if (state.shotW <= 0 || state.shotH <= 0) return;

  HDC screen = GetDC(nullptr);
  if (screen == nullptr) return;
  state.shotDc = CreateCompatibleDC(screen);
  if (state.shotDc == nullptr) {
    ReleaseDC(nullptr, screen);
    return;
  }

  BITMAPINFO info{};
  info.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
  info.bmiHeader.biWidth = state.shotW;
  info.bmiHeader.biHeight = -state.shotH;
  info.bmiHeader.biPlanes = 1;
  info.bmiHeader.biBitCount = 32;
  info.bmiHeader.biCompression = BI_RGB;

  state.shotBitmap =
      CreateDIBSection(state.shotDc, &info, DIB_RGB_COLORS, &state.shotBits, nullptr, 0);
  if (state.shotBitmap == nullptr) {
    DeleteDC(state.shotDc);
    state.shotDc = nullptr;
    ReleaseDC(nullptr, screen);
    return;
  }
  state.shotOld = SelectObject(state.shotDc, state.shotBitmap);

  BitBlt(state.shotDc, 0, 0, state.shotW, state.shotH, screen, virtualScreen.left,
         virtualScreen.top, SRCCOPY | CAPTUREBLT);
  ReleaseDC(nullptr, screen);

  auto* pixels = static_cast<uint8_t*>(state.shotBits);
  const size_t total = static_cast<size_t>(state.shotW) * state.shotH * 4;
  for (size_t i = 0; i < total; i += 4) {
    pixels[i] = static_cast<uint8_t>(pixels[i] * 48 / 100);
    pixels[i + 1] = static_cast<uint8_t>(pixels[i + 1] * 48 / 100);
    pixels[i + 2] = static_cast<uint8_t>(pixels[i + 2] * 48 / 100);
    pixels[i + 3] = 255;
  }
}

void cleanupBackground(SelectionState& state) {
  if (state.shotDc != nullptr) {
    if (state.shotOld != nullptr) SelectObject(state.shotDc, state.shotOld);
    DeleteDC(state.shotDc);
    state.shotDc = nullptr;
  }
  if (state.shotBitmap != nullptr) {
    DeleteObject(state.shotBitmap);
    state.shotBitmap = nullptr;
  }
  state.shotOld = nullptr;
  state.shotBits = nullptr;
}

void drawOverlay(HWND hwnd, HDC dc, SelectionState& state, const RECT& client,
                 const RECT& paint) {
  if (state.shotDc != nullptr) {
    const int w = paint.right - paint.left;
    const int h = paint.bottom - paint.top;
    if (w > 0 && h > 0) {
      BitBlt(dc, paint.left, paint.top, w, h, state.shotDc, paint.left, paint.top, SRCCOPY);
    }
  } else {
    FillRect(dc, &client, static_cast<HBRUSH>(GetStockObject(BLACK_BRUSH)));
  }

  RECT shown{};
  bool hasShown = false;
  if (state.dragging) {
    POINT current{};
    GetCursorPos(&current);
    ScreenToClient(hwnd, &current);
    shown = normalizeRect(state.dragStart, current);
    hasShown = true;
  } else if (state.haveRect) {
    shown = state.rect;
    hasShown = true;
  }

  if (hasShown) {
    HPEN gridPen = CreatePen(PS_SOLID, 1, RGB(230, 230, 230));
    HGDIOBJ oldPen = SelectObject(dc, gridPen);
    for (int i = 1; i < 8; ++i) {
      const int x = shown.left + (shown.right - shown.left) * i / 8;
      const int y = shown.top + (shown.bottom - shown.top) * i / 8;
      MoveToEx(dc, x, shown.top, nullptr);
      LineTo(dc, x, shown.bottom);
      MoveToEx(dc, shown.left, y, nullptr);
      LineTo(dc, shown.right, y);
    }
    SelectObject(dc, oldPen);
    DeleteObject(gridPen);

    HPEN borderPen = CreatePen(PS_SOLID, 2, RGB(40, 230, 120));
    oldPen = SelectObject(dc, borderPen);
    HGDIOBJ oldBrush = SelectObject(dc, GetStockObject(NULL_BRUSH));
    Rectangle(dc, shown.left, shown.top, shown.right, shown.bottom);
    SelectObject(dc, oldBrush);
    SelectObject(dc, oldPen);
    DeleteObject(borderPen);
  }

  const wchar_t* hint =
      L"Обведите мышью поле доски (только 64 клетки, без рамки и координат).\n"
      L"Enter — подтвердить, Esc — отмена, стрелки — сдвиг, Shift+стрелки — размер.";
  RECT textRect = client;
  textRect.left += 40;
  textRect.right -= 40;
  textRect.bottom = textRect.top + 110;

  HBRUSH boxBrush = CreateSolidBrush(RGB(20, 20, 20));
  FillRect(dc, &textRect, boxBrush);
  DeleteObject(boxBrush);

  SetBkMode(dc, TRANSPARENT);
  SetTextColor(dc, RGB(255, 255, 255));
  DrawTextW(dc, hint, -1, &textRect, DT_CENTER | DT_WORDBREAK | DT_EDITCONTROL);
}

LRESULT CALLBACK selectorProc(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam) {
  auto* state = reinterpret_cast<SelectionState*>(GetWindowLongPtrA(hwnd, GWLP_USERDATA));

  switch (message) {
    case WM_NCCREATE: {
      auto* create = reinterpret_cast<CREATESTRUCTA*>(lParam);
      SetWindowLongPtrA(hwnd, GWLP_USERDATA,
                        reinterpret_cast<LONG_PTR>(create->lpCreateParams));
      return TRUE;
    }
    case WM_ERASEBKGND:
      return 1;
    case WM_SETCURSOR:
      SetCursor(LoadCursor(nullptr, IDC_CROSS));
      return TRUE;
    case WM_LBUTTONDOWN: {
      if (state == nullptr) break;
      SetCapture(hwnd);
      state->dragging = true;
      state->dragStart.x = GET_X_LPARAM(lParam);
      state->dragStart.y = GET_Y_LPARAM(lParam);
      state->lastPoint = state->dragStart;
      InvalidateRect(hwnd, nullptr, FALSE);
      return 0;
    }
    case WM_MOUSEMOVE: {
      if (state == nullptr) break;
      if (state->dragging) {
        const POINT current{GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
        RECT oldRect = normalizeRect(state->dragStart, state->lastPoint);
        RECT newRect = normalizeRect(state->dragStart, current);
        state->lastPoint = current;

        RECT dirty{};
        UnionRect(&dirty, &oldRect, &newRect);
        InflateRect(&dirty, 6, 6);
        InvalidateRect(hwnd, &dirty, FALSE);
      }
      return 0;
    }
    case WM_LBUTTONUP: {
      if (state == nullptr) break;
      ReleaseCapture();
      if (state->dragging) {
        POINT release{GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
        const RECT r = normalizeRect(state->dragStart, release);
        state->dragging = false;
        if (r.right - r.left >= 80 && r.bottom - r.top >= 80) {
          state->rect = r;
          state->haveRect = true;
        }
        InvalidateRect(hwnd, nullptr, FALSE);
      }
      return 0;
    }
    case WM_KEYDOWN: {
      if (state == nullptr) break;
      const bool shift = (GetKeyState(VK_SHIFT) & 0x8000) != 0;
      const int step = (GetKeyState(VK_CONTROL) & 0x8000) != 0 ? 10 : 1;
      bool handled = false;

      if (state->haveRect) {
        RECT& r = state->rect;
        switch (wParam) {
          case VK_LEFT:
            if (shift) { r.left -= step; } else { r.left -= step; r.right -= step; }
            handled = true;
            break;
          case VK_RIGHT:
            if (shift) { r.right += step; } else { r.left += step; r.right += step; }
            handled = true;
            break;
          case VK_UP:
            if (shift) { r.top -= step; } else { r.top -= step; r.bottom -= step; }
            handled = true;
            break;
          case VK_DOWN:
            if (shift) { r.bottom += step; } else { r.top += step; r.bottom += step; }
            handled = true;
            break;
          default:
            break;
        }
      }

      if (handled) {
        InvalidateRect(hwnd, nullptr, FALSE);
        return 0;
      }
      if (wParam == VK_ESCAPE) {
        state->cancel = true;
        state->done = true;
        return 0;
      }
      if (wParam == VK_RETURN) {
        if (state->haveRect) {
          state->cancel = false;
          state->done = true;
        }
        return 0;
      }
      break;
    }
    case WM_PAINT: {
      PAINTSTRUCT ps{};
      HDC dc = BeginPaint(hwnd, &ps);
      RECT client{};
      GetClientRect(hwnd, &client);
      if (state != nullptr) {
        drawOverlay(hwnd, dc, *state, client, ps.rcPaint);
      } else {
        FillRect(dc, &client, static_cast<HBRUSH>(GetStockObject(BLACK_BRUSH)));
      }
      EndPaint(hwnd, &ps);
      return 0;
    }
    case WM_CLOSE:
      if (state != nullptr) {
        state->cancel = true;
        state->done = true;
      }
      return 0;
    default:
      break;
  }
  return DefWindowProcA(hwnd, message, wParam, lParam);
}

}  // namespace

bool runBoardSelection(HINSTANCE instance, RECT& result) {
  WNDCLASSEXA wc{};
  wc.cbSize = sizeof(wc);
  wc.lpfnWndProc = selectorProc;
  wc.hInstance = instance;
  wc.hCursor = LoadCursor(nullptr, IDC_CROSS);
  wc.lpszClassName = kSelectorClass;
  RegisterClassExA(&wc);

  RECT virtualScreen{};
  virtualScreen.left = GetSystemMetrics(SM_XVIRTUALSCREEN);
  virtualScreen.top = GetSystemMetrics(SM_YVIRTUALSCREEN);
  virtualScreen.right = virtualScreen.left + GetSystemMetrics(SM_CXVIRTUALSCREEN);
  virtualScreen.bottom = virtualScreen.top + GetSystemMetrics(SM_CYVIRTUALSCREEN);

  SelectionState state;
  prepareBackground(state, virtualScreen);

  HWND hwnd = CreateWindowExA(
      WS_EX_TOPMOST, kSelectorClass, "Chess hint - выбор доски", WS_POPUP,
      virtualScreen.left, virtualScreen.top, virtualScreen.right - virtualScreen.left,
      virtualScreen.bottom - virtualScreen.top, nullptr, nullptr, instance, &state);
  if (hwnd == nullptr) {
    cleanupBackground(state);
    return false;
  }

  ShowWindow(hwnd, SW_SHOW);
  SetForegroundWindow(hwnd);
  SetFocus(hwnd);
  InvalidateRect(hwnd, nullptr, TRUE);

  MSG message{};
  while (!state.done && GetMessageA(&message, nullptr, 0, 0) > 0) {
    TranslateMessage(&message);
    DispatchMessageA(&message);
  }

  DestroyWindow(hwnd);
  cleanupBackground(state);

  if (state.cancel || !state.haveRect) return false;

  result.left = state.rect.left + state.origin.x;
  result.top = state.rect.top + state.origin.y;
  result.right = state.rect.right + state.origin.x;
  result.bottom = state.rect.bottom + state.origin.y;
  return true;
}
