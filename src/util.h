// Мелкие утилиты: пути, время, конвертация строк.
#pragma once

#include <string>

std::string exeDirectory();
std::string joinPath(const std::string& dir, const std::string& name);
bool fileExists(const std::string& path);
std::wstring toWide(const std::string& text);
std::string toUtf8(const std::wstring& text);
long long nowMs();
