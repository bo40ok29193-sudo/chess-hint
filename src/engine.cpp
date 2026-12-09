#include "engine.h"

#include <algorithm>
#include <cstdlib>
#include <map>
#include <vector>

#include "util.h"

UciEngine::~UciEngine() { stop(); }

void UciEngine::setOptions(int threads, int hashMb, int multiPv) {
  {
    std::lock_guard<std::mutex> lock(mutex_);
    threads_ = std::clamp(threads, 1, 64);
    hashMb_ = std::clamp(hashMb, 16, 2048);
    multiPv_ = std::clamp(multiPv, 1, 5);
  }
  // Если движок уже работает, параметры применяются на лету.
  applyOptions();
}

void UciEngine::applyOptions() {
  int threads = 2;
  int hashMb = 64;
  int multiPv = 1;
  {
    std::lock_guard<std::mutex> lock(mutex_);
    threads = threads_;
    hashMb = hashMb_;
    multiPv = multiPv_;
  }
  writeAll("setoption name Threads value " + std::to_string(threads) + "\n");
  writeAll("setoption name Hash value " + std::to_string(hashMb) + "\n");
  writeAll("setoption name MultiPV value " + std::to_string(multiPv) + "\n");
}

bool UciEngine::start(const std::string& exePath, std::string& err) {
  stop();

  if (!fileExists(exePath)) {
    err = "Не найден файл движка: " + exePath;
    return false;
  }

  SECURITY_ATTRIBUTES security{};
  security.nLength = sizeof(security);
  security.bInheritHandle = TRUE;

  HANDLE childStdinRead = nullptr;
  HANDLE childStdoutWrite = nullptr;

  if (!CreatePipe(&childStdinRead, &stdinWrite_, &security, 0)) {
    err = "Не удалось создать pipe (stdin).";
    return false;
  }
  SetHandleInformation(stdinWrite_, HANDLE_FLAG_INHERIT, 0);

  if (!CreatePipe(&stdoutRead_, &childStdoutWrite, &security, 0)) {
    CloseHandle(childStdinRead);
    CloseHandle(stdinWrite_);
    stdinWrite_ = nullptr;
    err = "Не удалось создать pipe (stdout).";
    return false;
  }
  SetHandleInformation(stdoutRead_, HANDLE_FLAG_INHERIT, 0);

  STARTUPINFOA startup{};
  startup.cb = sizeof(startup);
  startup.dwFlags = STARTF_USESTDHANDLES | STARTF_USESHOWWINDOW;
  startup.wShowWindow = SW_HIDE;
  startup.hStdInput = childStdinRead;
  startup.hStdOutput = childStdoutWrite;
  startup.hStdError = childStdoutWrite;

  std::string commandLine = "\"" + exePath + "\"";
  std::vector<char> mutableCommand(commandLine.begin(), commandLine.end());
  mutableCommand.push_back('\0');

  const std::string workDir = exeDirectory();
  PROCESS_INFORMATION processInfo{};
  const BOOL created = CreateProcessA(
      nullptr, mutableCommand.data(), nullptr, nullptr, TRUE, CREATE_NO_WINDOW, nullptr,
      workDir.c_str(), &startup, &processInfo);

  CloseHandle(childStdinRead);
  CloseHandle(childStdoutWrite);

  if (!created) {
    CloseHandle(stdinWrite_);
    CloseHandle(stdoutRead_);
    stdinWrite_ = nullptr;
    stdoutRead_ = nullptr;
    err = "Не удалось запустить движок (CreateProcess).";
    return false;
  }

  process_ = processInfo.hProcess;
  CloseHandle(processInfo.hThread);

  readBuffer_.clear();

  // Рукопожатие UCI.
  writeAll("uci\n");
  bool gotUciOk = false;
  for (int i = 0; i < 400; ++i) {
    std::string line;
    if (!readLineTimeout(line, 5000)) break;
    if (line == "uciok") {
      gotUciOk = true;
      break;
    }
  }
  if (!gotUciOk) {
    err = "Движок не ответил на команду uci.";
    stop();
    return false;
  }

  applyOptions();
  writeAll("ucinewgame\n");
  writeAll("isready\n");
  bool ready = false;
  for (int i = 0; i < 400; ++i) {
    std::string line;
    if (!readLineTimeout(line, 5000)) break;
    if (line == "readyok") {
      ready = true;
      break;
    }
  }
  if (!ready) {
    err = "Движок не ответил на команду isready.";
    stop();
    return false;
  }

  {
    std::lock_guard<std::mutex> lock(mutex_);
    running_ = true;
    dead_ = false;
    hasRequest_ = false;
    hasResult_ = false;
    resultGen_ = 0;
    consumedGen_ = 0;
  }
  workerThread_ = std::thread(&UciEngine::worker, this);

  err.clear();
  return true;
}

void UciEngine::stop() {
  {
    std::lock_guard<std::mutex> lock(mutex_);
    running_ = false;
  }
  cv_.notify_all();

  if (stdinWrite_ != nullptr) writeAll("quit\n");
  if (workerThread_.joinable()) workerThread_.join();

  if (process_ != nullptr) {
    if (WaitForSingleObject(process_, 1000) == WAIT_TIMEOUT) {
      TerminateProcess(process_, 0);
      WaitForSingleObject(process_, 1000);
    }
    CloseHandle(process_);
    process_ = nullptr;
  }
  if (stdinWrite_ != nullptr) {
    CloseHandle(stdinWrite_);
    stdinWrite_ = nullptr;
  }
  if (stdoutRead_ != nullptr) {
    CloseHandle(stdoutRead_);
    stdoutRead_ = nullptr;
  }

  std::lock_guard<std::mutex> lock(mutex_);
  dead_ = true;
  hasResult_ = false;
  resultInfos_.clear();
  resultFen_.clear();
  hasRequest_ = false;
}

bool UciEngine::alive() const {
  std::lock_guard<std::mutex> lock(mutex_);
  return running_ && !dead_;
}

void UciEngine::analyze(const std::string& fen, int movetimeMs) {
  {
    std::lock_guard<std::mutex> lock(mutex_);
    if (!running_) return;
    requestFen_ = fen;
    requestTime_ = movetimeMs > 20 ? movetimeMs : 20;
    hasRequest_ = true;
  }
  cv_.notify_one();
}

bool UciEngine::poll(std::string& bestmoveLine, std::vector<std::string>& infoLines,
                     std::string& resultFen) {
  std::lock_guard<std::mutex> lock(mutex_);
  if (!hasResult_ || resultGen_ == consumedGen_) return false;
  bestmoveLine = resultBest_;
  infoLines = resultInfos_;
  resultFen = resultFen_;
  consumedGen_ = resultGen_;
  return true;
}

void UciEngine::worker() {
  for (;;) {
    std::string fen;
    int movetime = 800;
    {
      std::unique_lock<std::mutex> lock(mutex_);
      cv_.wait(lock, [this] { return !running_ || hasRequest_; });
      if (!running_) break;
      fen = requestFen_;
      movetime = requestTime_;
      hasRequest_ = false;
    }

    if (!writeAll("position fen " + fen + "\n")) break;
    if (!writeAll("go movetime " + std::to_string(movetime) + "\n")) break;

    std::string best;
    std::map<int, std::string> infoByPv;
    bool gotBest = false;

    for (;;) {
      if (!running_) break;
      std::string line;
      if (!readLineTimeout(line, 30000)) break;

      if (line.rfind("bestmove", 0) == 0) {
        best = line;
        gotBest = true;
        break;
      }
      if (line.rfind("info", 0) == 0 && line.find(" score ") != std::string::npos &&
          line.find(" pv ") != std::string::npos) {
        int index = 1;
        const size_t tag = line.find(" multipv ");
        if (tag != std::string::npos) {
          index = std::atoi(line.c_str() + tag + 9);
          if (index < 1) index = 1;
        }
        infoByPv[index] = line;
      }
    }

    if (gotBest) {
      std::lock_guard<std::mutex> lock(mutex_);
      resultBest_ = best;
      resultFen_ = fen;
      resultInfos_.clear();
      resultInfos_.reserve(infoByPv.size());
      for (const auto& entry : infoByPv) {
        resultInfos_.push_back(entry.second);
      }
      hasResult_ = true;
      ++resultGen_;
    } else if (!running_) {
      break;
    } else {
      // Движок умер или завис.
      std::lock_guard<std::mutex> lock(mutex_);
      dead_ = true;
      running_ = false;
      break;
    }
  }
}

bool UciEngine::writeAll(const std::string& text) {
  std::lock_guard<std::mutex> lock(writeMutex_);
  if (stdinWrite_ == nullptr) return false;
  size_t offset = 0;
  while (offset < text.size()) {
    DWORD written = 0;
    const DWORD chunk = static_cast<DWORD>(text.size() - offset);
    if (!WriteFile(stdinWrite_, text.data() + offset, chunk, &written, nullptr) ||
        written == 0) {
      return false;
    }
    offset += written;
  }
  return true;
}

bool UciEngine::tryExtractLine(std::string& out) {
  const size_t position = readBuffer_.find('\n');
  if (position == std::string::npos) return false;
  out.assign(readBuffer_, 0, position);
  readBuffer_.erase(0, position + 1);
  if (!out.empty() && out.back() == '\r') out.pop_back();
  return true;
}

bool UciEngine::readLineTimeout(std::string& out, int timeoutMs) {
  const DWORD started = GetTickCount();
  for (;;) {
    if (tryExtractLine(out)) return true;

    DWORD available = 0;
    if (PeekNamedPipe(stdoutRead_, nullptr, 0, nullptr, &available, nullptr) && available > 0) {
      char buffer[8192];
      DWORD read = 0;
      if (!ReadFile(stdoutRead_, buffer, static_cast<DWORD>(sizeof(buffer)), &read, nullptr) ||
          read == 0) {
        return false;
      }
      readBuffer_.append(buffer, read);
      continue;
    }

    if (process_ != nullptr && WaitForSingleObject(process_, 0) == WAIT_OBJECT_0) return false;
    if (GetTickCount() - started > static_cast<DWORD>(timeoutMs)) return false;
    Sleep(3);
  }
}
