// Chess screen hint — смотрит на доску в любом окне и подсказывает ход
// стрелкой в прозрачном окне поверх доски. Движок — Stockfish (UCI).
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include <windows.h>
#include <objidl.h>
#include <gdiplus.h>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

#include "chess.h"
#include "config.h"
#include "engine.h"
#include "image.h"
#include "input.h"
#include "overlay.h"
#include "recognizer.h"
#include "screen.h"
#include "selector.h"
#include "util.h"

#ifndef MOD_NOREPEAT
#define MOD_NOREPEAT 0x4000
#endif

namespace {

constexpr UINT_PTR kTickTimer = 1;

constexpr int kHotkeyCalibrate = 1;
constexpr int kHotkeyToggleOverlay = 2;
constexpr int kHotkeyReset = 3;
constexpr int kHotkeyDump = 4;
constexpr int kHotkeyFlip = 5;
constexpr int kHotkeyEngine = 6;
constexpr int kHotkeyQuit = 7;
constexpr int kHotkeyAutoPlay = 8;
constexpr int kHotkeyPlayNow = 9;

const char* kControlClass = "ChessHintController";

struct EngineLine {
  std::string move;
  std::string score;
  int depth = 0;
};

struct App {
  Config cfg;
  ScreenCapture capture;
  Recognizer recognizer;
  UciEngine engine;
  Overlay overlay;

  chess::Position position;
  bool havePosition = false;
  bool overlayVisible = true;
  bool engineEnabled = true;
  bool engineRunning = false;

  std::string bestMove;
  std::string caption;
  std::vector<std::string> bestMoves;
  std::vector<EngineLine> engineLines;
  std::string analyzedFen;
  std::string lastInjectedFen;
  bool autoPlayPending = false;
  long long autoPlayAtMs = 0;
  bool injecting = false;

  long long lastCaptureMs = 0;
  long long lastWarnMs = 0;

  bool havePending = false;
  chess::Board pending{};
  int pendingCount = 0;
};

App* g_app = nullptr;
HWND g_control = nullptr;
HINSTANCE g_instance = nullptr;
ULONG_PTR g_gdiToken = 0;

std::string configPath() { return joinPath(exeDirectory(), "hint.ini"); }
std::string templatesPath() { return joinPath(exeDirectory(), "templates.bin"); }

void showMessage(const std::string& title, const std::string& text) {
  MessageBoxW(nullptr, toWide(text).c_str(), toWide(title).c_str(), MB_OK | MB_ICONINFORMATION);
}

void enableDpiAwareness() {
  HMODULE user32 = GetModuleHandleA("user32.dll");
  using SetContextFn = BOOL(WINAPI*)(HANDLE);
  auto setContext = reinterpret_cast<SetContextFn>(
      GetProcAddress(user32, "SetProcessDpiAwarenessContext"));
  if (setContext != nullptr) {
    // DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2
    if (setContext(reinterpret_cast<HANDLE>(static_cast<INT_PTR>(-4)))) return;
  }
  SetProcessDPIAware();
}

std::string resolveEnginePath(const std::string& configured) {
  if (fileExists(configured)) return configured;

  const std::string dir = exeDirectory();
  const char* candidates[] = {"stockfish.exe", "stockfish\\stockfish.exe",
                              "engine\\stockfish.exe", "..\\stockfish.exe"};
  for (const char* candidate : candidates) {
    const std::string path = joinPath(dir, candidate);
    if (fileExists(path)) return path;
  }
  return configured;
}

// Скриншот доски вырезается, поэтому распознаватель работает в локальных
// координатах картинки: (0,0)-(ширина,высота), а не в экранных.
RECT boardLocalRect(const RECT& rect) {
  return RECT{0, 0, rect.right - rect.left, rect.bottom - rect.top};
}

std::string parseBestMove(const std::string& line) {
  const size_t firstSpace = line.find(' ');
  if (firstSpace == std::string::npos) return std::string();
  size_t start = firstSpace + 1;
  while (start < line.size() && line[start] == ' ') ++start;
  const size_t end = line.find(' ', start);
  std::string move = line.substr(start, end == std::string::npos ? std::string::npos : end - start);
  if (move.empty() || move[0] == '(') return std::string();
  return move;
}

std::string extractScore(const std::string& info) {
  const size_t position = info.find(" score ");
  if (position == std::string::npos) return std::string();

  char kind[16] = {0};
  int value = 0;
  if (std::sscanf(info.c_str() + position + 7, "%15s %d", kind, &value) != 2) {
    return std::string();
  }

  char buffer[64] = {0};
  if (std::strcmp(kind, "cp") == 0) {
    std::snprintf(buffer, sizeof(buffer), "%+.2f", static_cast<double>(value) / 100.0);
    return buffer;
  }
  if (std::strcmp(kind, "mate") == 0) {
    std::snprintf(buffer, sizeof(buffer), "мат %d", value);
    return buffer;
  }
  return std::string();
}

int extractDepth(const std::string& info) {
  const size_t position = info.find(" depth ");
  if (position == std::string::npos) return 0;
  return std::atoi(info.c_str() + position + 7);
}

// Похож ли кадр на «пустой»: полностью чёрный или однотонный.
// Так выглядит неудачный BitBlt с GPU-ускоренного окна.
bool looksBlank(const Image& img) {
  if (img.empty()) return true;
  const size_t step = 4 * 37;  // 37 пикселей, кратно размеру пикселя
  long long sum = 0;
  long long sumSq = 0;
  long long count = 0;
  for (size_t i = 0; i + 2 < img.px.size(); i += step) {
    const long long lum =
        (static_cast<long long>(img.px[i]) + img.px[i + 1] + img.px[i + 2]) / 3;
    sum += lum;
    sumSq += lum * lum;
    ++count;
  }
  if (count == 0) return true;
  const double mean = static_cast<double>(sum) / static_cast<double>(count);
  const double variance =
      static_cast<double>(sumSq) / static_cast<double>(count) - mean * mean;
  return mean < 8.0 || variance < 4.0;
}

std::string buildCaption(const std::vector<EngineLine>& lines) {
  if (lines.empty()) return std::string();
  std::string caption = "SF " + lines[0].move;
  if (!lines[0].score.empty()) caption += " " + lines[0].score;
  if (lines[0].depth > 0) caption += " d" + std::to_string(lines[0].depth);
  for (size_t i = 1; i < lines.size() && i < 3; ++i) {
    caption += "   ";
    caption += std::to_string(i + 1);
    caption += "." + lines[i].move;
    if (!lines[i].score.empty()) caption += " " + lines[i].score;
  }
  return caption;
}

EngineLine parseInfoLine(const std::string& info) {
  EngineLine line;
  const size_t pv = info.find(" pv ");
  if (pv != std::string::npos) {
    const size_t start = pv + 4;
    const size_t end = info.find(' ', start);
    line.move = info.substr(start, end == std::string::npos ? std::string::npos : end - start);
  }
  line.score = extractScore(info);
  line.depth = extractDepth(info);
  return line;
}

void refreshOverlay(App& app) {
  if (!app.overlayVisible || !app.havePosition || !app.cfg.haveBoardRect) {
    app.overlay.hide();
    return;
  }
  app.overlay.render(app.cfg.boardRect, app.cfg.whiteBottom, app.bestMoves, app.caption);
}

void analyzePosition(App& app) {
  app.bestMove.clear();
  app.bestMoves.clear();
  app.engineLines.clear();
  app.caption.clear();
  if (!app.engineEnabled || !app.engineRunning || !app.havePosition) {
    refreshOverlay(app);
    return;
  }
  app.caption = "Думаю...";
  refreshOverlay(app);

  // Небольшой разброс времени анализа, чтобы тайминги не были как у робота.
  const int base = app.cfg.movetimeMs;
  const int spread = std::max(20, base / 5);
  int movetime = base + (std::rand() % (2 * spread + 1)) - spread;
  if (movetime < 50) movetime = 50;
  app.engine.analyze(app.position.fen(), movetime);
}

void startEngine(App& app) {
  if (app.engineRunning) return;

  const std::string path = resolveEnginePath(app.cfg.enginePath);
  std::string error;
  if (!app.engine.start(path, error)) {
    std::printf("[x] Движок не запущен: %s\n", error.c_str());
    std::printf("    Скачайте Stockfish, положите рядом с exe как stockfish.exe\n"
                "    или укажите путь в hint.ini: engine=C:\\path\\stockfish.exe\n");
    app.engineRunning = false;
    return;
  }

  app.engineRunning = true;
  app.cfg.enginePath = path;
  app.cfg.save(configPath());
  std::printf("[+] Движок запущен: %s\n", path.c_str());
  std::fflush(stdout);

  if (app.havePosition) analyzePosition(app);
}

void stopEngine(App& app) {
  if (!app.engineRunning) return;
  app.engine.stop();
  app.engineRunning = false;
  std::printf("[-] Движок остановлен\n");
  std::fflush(stdout);
}

void calibrateBoard(App& app) {
  app.overlay.hide();

  RECT rect{};
  if (!runBoardSelection(g_instance, rect)) {
    std::printf("Калибровка отменена.\n");
    refreshOverlay(app);
    return;
  }

  const int width = rect.right - rect.left;
  const int height = rect.bottom - rect.top;
  if (width < 160 || height < 160) {
    std::printf("[x] Слишком маленькая область: %dx%d\n", width, height);
    refreshOverlay(app);
    return;
  }

  std::printf("[i] Область калибровки: %ld,%ld - %ld,%ld (%dx%d)\n",
              static_cast<long>(rect.left), static_cast<long>(rect.top),
              static_cast<long>(rect.right), static_cast<long>(rect.bottom), width, height);
  std::fflush(stdout);

  Sleep(150);  // дать окну игры перерисоваться после закрытия оверлея выбора

  Image shot;
  if (!app.capture.grab(rect, shot)) {
    std::printf("[x] Не удалось снять экран.\n");
    refreshOverlay(app);
    return;
  }

  std::string error;
  if (!app.recognizer.calibrate(shot, boardLocalRect(rect), error)) {
    // Сохраняем кадр: по нему видно, что именно попало в область калибровки.
    const std::string shotPath = joinPath(exeDirectory(), "calibration.png");
    if (savePng(shot, shotPath)) {
      std::printf("[i] Кадр калибровки сохранён: calibration.png\n");
    }
    std::printf("[x] %s\n", error.c_str());
    showMessage("Калибровка не удалась", error);
    refreshOverlay(app);
    return;
  }

  app.cfg.boardRect = rect;
  app.cfg.haveBoardRect = true;
  app.cfg.whiteBottom = app.recognizer.whiteBottom();
  app.cfg.save(configPath());
  app.recognizer.saveTemplates(templatesPath());

  app.position = chess::startPosition();
  app.havePosition = true;
  app.havePending = false;
  app.pendingCount = 0;
  app.cfg.fen = app.position.fen();
  app.cfg.save(configPath());

  std::printf("[+] Калибровка успешна. Ориентация: %s\n",
              app.cfg.whiteBottom ? "белые снизу" : "чёрные снизу");
  std::printf("%s", chess::boardToAscii(app.position.b).c_str());
  std::printf("FEN: %s\n", app.position.fen().c_str());
  std::fflush(stdout);

  analyzePosition(app);
}

void dumpDiagnostics(App& app) {
  if (!app.cfg.haveBoardRect) {
    std::printf("Сначала откалибруйте доску (Ctrl+Alt+B).\n");
    return;
  }

  app.overlay.hide();

  Image shot;
  if (!app.capture.grab(app.cfg.boardRect, shot)) {
    std::printf("[x] Не удалось снять экран.\n");
    refreshOverlay(app);
    return;
  }

  const std::string pngPath = joinPath(exeDirectory(), "dump.png");
  if (savePng(shot, pngPath)) {
    std::printf("Скриншот сохранён: %s\n", pngPath.c_str());
  }

  Recognized result;
  if (!app.recognizer.classify(shot, result)) {
    std::printf("Нет шаблонов распознавания. Откалибруйте доску на начальной позиции.\n");
    refreshOverlay(app);
    return;
  }

  std::printf("%s", chess::boardToAscii(result.board).c_str());
  std::printf("фигур: %d, средний балл: %.3f, худший: %.3f, неизвестных клеток: %d\n",
              result.pieces, result.meanScore, result.worstScore, result.unknown);
  std::fflush(stdout);
  refreshOverlay(app);
}

void resetPosition(App& app) {
  app.position = chess::startPosition();
  app.havePosition = true;
  app.havePending = false;
  app.pendingCount = 0;
  app.cfg.fen = app.position.fen();
  app.cfg.save(configPath());
  std::printf("[+] Позиция сброшена в начальную.\n");
  std::fflush(stdout);
  analyzePosition(app);
}

void flipOrientation(App& app) {
  app.cfg.whiteBottom = !app.cfg.whiteBottom;
  app.recognizer.setWhiteBottom(app.cfg.whiteBottom);
  app.cfg.save(configPath());
  app.havePending = false;
  app.pendingCount = 0;
  std::printf("Ориентация: %s\n", app.cfg.whiteBottom ? "белые снизу" : "чёрные снизу");
  std::fflush(stdout);
  refreshOverlay(app);
}

void tick(App& app) {
  std::string bestLine;
  std::vector<std::string> infoLines;
  std::string resultFen;
  if (app.engine.poll(bestLine, infoLines, resultFen)) {
    const std::string move = parseBestMove(bestLine);
    // Результат для устаревшей позиции отбрасываем: доска успела измениться,
    // пока движок думал. Новый анализ уже в очереди.
    if (!move.empty() && resultFen == app.position.fen()) {
      std::vector<EngineLine> lines;
      lines.reserve(infoLines.size());
      for (const std::string& info : infoLines) {
        EngineLine line = parseInfoLine(info);
        if (!line.move.empty()) lines.push_back(line);
      }
      if (lines.empty()) {
        EngineLine line;
        line.move = move;
        lines.push_back(line);
      } else {
        lines[0].move = move;  // bestmove — главный ход, info может отставать
      }

      app.engineLines = lines;
      app.bestMoves.clear();
      for (const EngineLine& line : lines) app.bestMoves.push_back(line.move);
      app.bestMove = move;
      app.caption = buildCaption(lines);
      refreshOverlay(app);
      app.analyzedFen = app.position.fen();
      std::printf("[engine] %s | %s\n", move.c_str(), app.position.fen().c_str());
      std::fflush(stdout);

      if (app.cfg.autoPlay) {
        app.autoPlayPending = true;
        app.autoPlayAtMs = nowMs() + app.cfg.autoPlayDelayMs;
      }
    }
  }

  // Автопилот: ход готов, ждём паузу, проверяем, что доска не изменилась,
  // и двигаем фигуру мышью.
  if (app.cfg.autoPlay && app.autoPlayPending && !app.injecting) {
    const long long autoNow = nowMs();
    const bool sideAllowed =
        app.cfg.autoPlaySide == "both" ||
        (app.cfg.autoPlaySide == "white" && app.position.whiteToMove) ||
        (app.cfg.autoPlaySide == "black" && !app.position.whiteToMove);
    if (autoNow >= app.autoPlayAtMs && app.havePosition && app.cfg.haveBoardRect &&
        sideAllowed && !app.bestMove.empty() &&
        app.position.fen() == app.analyzedFen &&
        app.position.fen() != app.lastInjectedFen &&
        !(GetAsyncKeyState(VK_LBUTTON) & 0x8000)) {
      app.autoPlayPending = false;
      app.lastInjectedFen = app.position.fen();
      app.injecting = true;
      std::printf("[auto] %s (сторона: %s)\n", app.bestMove.c_str(),
                  app.cfg.autoPlaySide.c_str());
      std::fflush(stdout);
      cheat::playUciMove(app.cfg.boardRect, app.cfg.whiteBottom, app.bestMove,
                         app.cfg.promotionKey, app.cfg.promotionClick);
      app.injecting = false;
      app.lastCaptureMs = nowMs() + 300;
    }
  }

  if (!app.havePosition || !app.recognizer.ready() || !app.cfg.haveBoardRect) return;

  const long long now = nowMs();
  if (now - app.lastCaptureMs < app.cfg.captureMs) return;
  app.lastCaptureMs = now;

  // Пока зажата кнопка мыши, фигуру могут перетаскивать — кадр ненадёжный.
  if (GetAsyncKeyState(VK_LBUTTON) & 0x8000) return;

  // Окно подсказки и так исключено из захвата (WDA_EXCLUDEFROMCAPTURE);
  // прячем его только если исключить не удалось, иначе стрелки мигают.
  const bool hideForCapture = app.overlayVisible && !app.overlay.excludedFromCapture();
  if (hideForCapture) app.overlay.hide();

  Image shot;
  const bool grabbed = app.capture.grab(app.cfg.boardRect, shot);
  if (hideForCapture) refreshOverlay(app);
  if (!grabbed) return;

  if (looksBlank(shot)) {
    if (now - app.lastWarnMs > 10000) {
      app.lastWarnMs = now;
      std::printf("[!] Захват вернул пустой/чёрный кадр. Если доска в браузере с "
                  "аппаратным ускорением — отключите его в настройках браузера "
                  "(chrome://settings/system → «Использовать аппаратное ускорение»).\n");
      std::fflush(stdout);
    }
    return;
  }

  Recognized result;
  if (!app.recognizer.classify(shot, result)) return;

  if (result.board == app.position.b) {
    app.havePending = false;
    app.pendingCount = 0;
    return;
  }

  if (app.havePending && result.board == app.pending) {
    ++app.pendingCount;
  } else {
    app.pending = result.board;
    app.pendingCount = 1;
    app.havePending = true;
  }

  const int neededFrames = result.unknown > 0 ? 6 : 2;
  if (app.pendingCount < neededFrames) return;

  chess::Position next = app.position;
  std::string uci;
  if (!chess::applyBoardDiff(next, app.pending, uci)) {
    if (now - app.lastWarnMs > 4000) {
      app.lastWarnMs = now;
      std::printf("[!] Изменение доски не похоже на ход. Если позиция сбилась — "
                  "Ctrl+Alt+B (калибровка заново).\n");
      std::fflush(stdout);
    }
    return;
  }

  app.position = next;
  app.havePosition = true;
  app.havePending = false;
  app.pendingCount = 0;

  app.cfg.fen = app.position.fen();
  app.cfg.save(configPath());

  std::printf("\n[move] %s\n%s", uci.c_str(), chess::boardToAscii(app.position.b).c_str());
  std::printf("FEN: %s   (%s)\n", app.position.fen().c_str(),
              app.position.whiteToMove ? "ход белых" : "ход чёрных");
  std::fflush(stdout);

  analyzePosition(app);
}

void playBestNow(App& app) {
  const bool fresh = !app.bestMove.empty() && app.analyzedFen == app.position.fen();
  if (app.injecting || !fresh || !app.cfg.haveBoardRect || !app.havePosition) {
    std::printf("[!] Нет хода: нужен движок, калибровка и свежий результат для текущей позиции.\n");
    std::fflush(stdout);
    return;
  }
  app.lastInjectedFen = app.position.fen();
  app.autoPlayPending = false;
  app.injecting = true;
  std::printf("[play] %s\n", app.bestMove.c_str());
  std::fflush(stdout);
  cheat::playUciMove(app.cfg.boardRect, app.cfg.whiteBottom, app.bestMove,
                     app.cfg.promotionKey, app.cfg.promotionClick);
  app.injecting = false;
  app.lastCaptureMs = nowMs() + 300;
}

void toggleAutoPlay(App& app) {
  app.cfg.autoPlay = !app.cfg.autoPlay;
  app.cfg.save(configPath());
  std::printf("Автопилот: %s (сторона: %s)\n", app.cfg.autoPlay ? "вкл" : "выкл",
              app.cfg.autoPlaySide.c_str());
  std::fflush(stdout);
  if (app.cfg.autoPlay && !app.bestMove.empty() && app.analyzedFen == app.position.fen()) {
    app.autoPlayPending = true;
    app.autoPlayAtMs = nowMs() + app.cfg.autoPlayDelayMs;
  }
}

void handleHotkey(App& app, int id) {
  switch (id) {
    case kHotkeyCalibrate:
      calibrateBoard(app);
      break;
    case kHotkeyToggleOverlay:
      app.overlayVisible = !app.overlayVisible;
      app.cfg.showOverlay = app.overlayVisible;
      app.cfg.save(configPath());
      refreshOverlay(app);
      std::printf("Подсказка: %s\n", app.overlayVisible ? "включена" : "выключена");
      std::fflush(stdout);
      break;
    case kHotkeyReset:
      resetPosition(app);
      break;
    case kHotkeyDump:
      dumpDiagnostics(app);
      break;
    case kHotkeyFlip:
      flipOrientation(app);
      break;
    case kHotkeyEngine:
      if (app.engineRunning) {
        stopEngine(app);
      } else {
        startEngine(app);
      }
      break;
    case kHotkeyAutoPlay:
      toggleAutoPlay(app);
      break;
    case kHotkeyPlayNow:
      playBestNow(app);
      break;
    case kHotkeyQuit:
      DestroyWindow(g_control);
      break;
    default:
      break;
  }
}

LRESULT CALLBACK controlProc(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam) {
  switch (message) {
    case WM_HOTKEY:
      if (g_app != nullptr) handleHotkey(*g_app, static_cast<int>(wParam));
      return 0;
    case WM_TIMER:
      if (wParam == kTickTimer && g_app != nullptr) tick(*g_app);
      return 0;
    case WM_DESTROY:
      PostQuitMessage(0);
      return 0;
    default:
      break;
  }
  return DefWindowProcA(hwnd, message, wParam, lParam);
}

void registerHotkeys() {
  struct Hotkey {
    int id;
    UINT modifiers;
    UINT key;
    const char* description;
  };
  const Hotkey hotkeys[] = {
      {kHotkeyCalibrate, MOD_CONTROL | MOD_ALT | MOD_NOREPEAT, 'B', "калибровка доски"},
      {kHotkeyToggleOverlay, MOD_CONTROL | MOD_ALT | MOD_NOREPEAT, 'H', "вкл/выкл подсказку"},
      {kHotkeyReset, MOD_CONTROL | MOD_ALT | MOD_NOREPEAT, 'R', "сброс позиции"},
      {kHotkeyDump, MOD_CONTROL | MOD_ALT | MOD_NOREPEAT, 'D', "диагностика + dump.png"},
      {kHotkeyFlip, MOD_CONTROL | MOD_ALT | MOD_NOREPEAT, 'O', "перевернуть доску"},
      {kHotkeyEngine, MOD_CONTROL | MOD_ALT | MOD_NOREPEAT, 'E', "вкл/выкл движок"},
      {kHotkeyAutoPlay, MOD_CONTROL | MOD_ALT | MOD_NOREPEAT, 'A', "автопилот"},
      {kHotkeyPlayNow, MOD_CONTROL | MOD_ALT | MOD_NOREPEAT, 'P', "сыграть лучший ход"},
      {kHotkeyQuit, MOD_CONTROL | MOD_ALT | MOD_NOREPEAT, 'Q', "выход"},
  };

  for (const Hotkey& hotkey : hotkeys) {
    if (!RegisterHotKey(g_control, hotkey.id, hotkey.modifiers, hotkey.key)) {
      std::printf("[!] Не удалось занять горячую клавишу: %s\n", hotkey.description);
    }
  }
}

void printBanner() {
  std::printf(
      "==========================================================\n"
      "  Chess hint: подсказка ходов по экрану (C++/Win32 + Stockfish)\n"
      "==========================================================\n"
      "Горячие клавиши (работают поверх любого окна):\n"
      "  Ctrl+Alt+B  калибровка доски (на начальной позиции!)\n"
      "  Ctrl+Alt+H  показать/скрыть подсказку\n"
      "  Ctrl+Alt+R  сбросить позицию в начальную\n"
      "  Ctrl+Alt+D  диагностика: распознанная доска + dump.png\n"
      "  Ctrl+Alt+O  перевернуть ориентацию доски\n"
      "  Ctrl+Alt+E  включить/выключить движок\n"
      "  Ctrl+Alt+A  автопилот (сам двигает фигуру мышью)\n"
      "  Ctrl+Alt+P  сыграть лучший ход сейчас\n"
      "  Ctrl+Alt+Q  выход\n"
      "----------------------------------------------------------\n");
  std::fflush(stdout);
}

}  // namespace

int main() {
  SetConsoleOutputCP(CP_UTF8);
  std::setvbuf(stdout, nullptr, _IONBF, 0);

  enableDpiAwareness();

  Gdiplus::GdiplusStartupInput gdiplusInput;
  if (Gdiplus::GdiplusStartup(&g_gdiToken, &gdiplusInput, nullptr) != Gdiplus::Ok) {
    std::printf("[x] GDI+ не инициализировался.\n");
    return 1;
  }

  g_instance = GetModuleHandleA(nullptr);

  App app;
  g_app = &app;
  app.cfg.load(configPath());
  app.overlayVisible = app.cfg.showOverlay;
  app.engineEnabled = true;
  app.engine.setOptions(app.cfg.threads, app.cfg.hashMb, app.cfg.multiPv);
  std::srand(static_cast<unsigned>(GetTickCount64()));

  WNDCLASSEXA wc{};
  wc.cbSize = sizeof(wc);
  wc.lpfnWndProc = controlProc;
  wc.hInstance = g_instance;
  wc.lpszClassName = kControlClass;
  RegisterClassExA(&wc);

  g_control = CreateWindowExA(0, kControlClass, "Chess hint", 0, 0, 0, 0, 0, HWND_MESSAGE,
                              nullptr, g_instance, nullptr);
  if (g_control == nullptr) {
    std::printf("[x] Не удалось создать служебное окно.\n");
    Gdiplus::GdiplusShutdown(g_gdiToken);
    return 1;
  }

  if (!app.overlay.create(g_instance)) {
    std::printf("[x] Не удалось создать окно подсказки.\n");
  } else {
    std::printf("[+] Окно подсказки создано.\n");
  }

  registerHotkeys();
  printBanner();

  if (app.cfg.haveBoardRect) {
    app.recognizer.setBoardRect(boardLocalRect(app.cfg.boardRect));
    app.recognizer.setWhiteBottom(app.cfg.whiteBottom);
    if (app.recognizer.loadTemplates(templatesPath())) {
      std::printf("[+] Шаблоны фигур загружены (%d).\n", app.recognizer.templateCount());
      app.cfg.whiteBottom = app.recognizer.whiteBottom();
      chess::Position restored;
      if (!app.cfg.fen.empty() && chess::parseFen(app.cfg.fen, restored)) {
        app.position = restored;
        app.havePosition = true;
        std::printf("[+] Позиция восстановлена: %s\n", app.position.fen().c_str());
      } else {
        app.position = chess::startPosition();
        app.havePosition = true;
      }
    } else {
      std::printf("[i] Нужна калибровка: поставьте начальную позицию и нажмите Ctrl+Alt+B.\n");
      app.cfg.haveBoardRect = false;
    }
  } else {
    std::printf("[i] Поставьте начальную позицию на экране и нажмите Ctrl+Alt+B.\n");
  }
  std::fflush(stdout);

  startEngine(app);
  SetTimer(g_control, kTickTimer, 50, nullptr);

  MSG message{};
  while (GetMessageA(&message, nullptr, 0, 0) > 0) {
    TranslateMessage(&message);
    DispatchMessageA(&message);
  }

  KillTimer(g_control, kTickTimer);
  stopEngine(app);
  app.overlay.destroy();
  g_app = nullptr;

  if (g_gdiToken != 0) Gdiplus::GdiplusShutdown(g_gdiToken);
  return 0;
}
