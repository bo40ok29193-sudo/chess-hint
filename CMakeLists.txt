cmake_minimum_required(VERSION 3.16)
project(chess_hint CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

add_executable(chess_hint
  src/main.cpp
  src/chess.cpp
  src/config.cpp
  src/engine.cpp
  src/image.cpp
  src/input.cpp
  src/overlay.cpp
  src/recognizer.cpp
  src/screen.cpp
  src/selector.cpp
  src/util.cpp
)

target_compile_definitions(chess_hint PRIVATE
  WIN32_LEAN_AND_MEAN
  NOMINMAX
  _CRT_SECURE_NO_WARNINGS
)

if (MSVC)
  target_compile_options(chess_hint PRIVATE /utf-8 /W4 /permissive-)
else()
  target_compile_options(chess_hint PRIVATE -Wall -Wextra -O2 -finput-charset=UTF-8)
endif()

target_link_libraries(chess_hint PRIVATE
  gdiplus
  user32
  gdi32
)

if (WIN32 AND NOT MSVC)
  # Для MinGW, чтобы не тянуть рантайм DLL.
  target_link_options(chess_hint PRIVATE -static)
endif()
