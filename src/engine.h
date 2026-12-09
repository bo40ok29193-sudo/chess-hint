// Обёртка над UCI-движком (Stockfish): запуск процесса, анализ позиции,
// асинхронное получение результата. Поддерживает MultiPV (несколько лучших
// ходов за один анализ).
#pragma once

#include <windows.h>

#include <condition_variable>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

class UciEngine {
 public:
  UciEngine() = default;
  ~UciEngine();

  UciEngine(const UciEngine&) = delete;
  UciEngine& operator=(const UciEngine&) = delete;

  // Задаёт параметры сил движка. Можно вызывать до start() (запомнится)
  // или на работающем движке (применится сразу).
  void setOptions(int threads, int hashMb, int multiPv);

  bool start(const std::string& exePath, std::string& err);
  void stop();

  bool alive() const;
  void analyze(const std::string& fen, int movetimeMs);

  // true — появился новый результат.
  // bestmoveLine — строка "bestmove e2e4 ponder ...";
  // infoLines — info-строки по одной на каждый MultiPV (лучший первым);
  // resultFen — позиция, для которой считался этот результат.
  bool poll(std::string& bestmoveLine, std::vector<std::string>& infoLines,
            std::string& resultFen);

 private:
  void worker();
  bool writeAll(const std::string& text);
  bool tryExtractLine(std::string& out);
  bool readLineTimeout(std::string& out, int timeoutMs);
  void applyOptions();

  HANDLE process_ = nullptr;
  HANDLE stdinWrite_ = nullptr;
  HANDLE stdoutRead_ = nullptr;
  std::thread workerThread_;

  mutable std::mutex mutex_;
  std::mutex writeMutex_;
  std::condition_variable cv_;
  bool running_ = false;
  bool dead_ = true;
  bool hasRequest_ = false;
  std::string requestFen_;
  int requestTime_ = 800;

  int threads_ = 2;
  int hashMb_ = 64;
  int multiPv_ = 3;

  bool hasResult_ = false;
  std::string resultBest_;
  std::vector<std::string> resultInfos_;
  std::string resultFen_;
  long long resultGen_ = 0;
  long long consumedGen_ = 0;

  std::string readBuffer_;
};
