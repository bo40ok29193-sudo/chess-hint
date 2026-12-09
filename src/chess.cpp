#include "chess.h"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <sstream>
#include <vector>

namespace chess {
namespace {

bool isWhitePiece(char c) { return c >= 'A' && c <= 'Z'; }
bool isPawn(char c) { return c == 'P' || c == 'p'; }
bool isKing(char c) { return c == 'K' || c == 'k'; }

std::string pieceToFenChar(char c) { return std::string(1, c); }

}  // namespace

Board startBoard() {
  Board b{};
  const char* backRank = "RNBQKBNR";
  for (int file = 0; file < 8; ++file) {
    b.sq[file] = backRank[file];                                            // 1-я горизонталь
    b.sq[8 + file] = 'P';                                                   // 2-я
    b.sq[48 + file] = 'p';                                                  // 7-я
    b.sq[56 + file] = static_cast<char>(backRank[file] - 'A' + 'a');       // 8-я
  }
  return b;
}

Position startPosition() {
  Position p;
  p.b = startBoard();
  p.whiteToMove = true;
  p.castling = 0x0F;
  p.epSquare = -1;
  p.halfmove = 0;
  p.fullmove = 1;
  return p;
}

std::string squareName(int index) {
  const int file = index % 8;
  const int rank = index / 8;
  std::string s;
  s += static_cast<char>('a' + file);
  s += static_cast<char>('1' + rank);
  return s;
}

bool parseFen(const std::string& fen, Position& out) {
  std::istringstream stream(fen);
  std::string placement;
  std::string side;
  std::string rights;
  std::string enPassant;
  std::string halfmove;
  std::string fullmove;
  if (!(stream >> placement >> side >> rights >> enPassant)) return false;
  stream >> halfmove >> fullmove;

  Position parsed;
  int rank = 7;
  int file = 0;
  for (const char c : placement) {
    if (c == '/') {
      if (file != 8) return false;
      --rank;
      file = 0;
      if (rank < 0) return false;
      continue;
    }
    if (c >= '1' && c <= '8') {
      file += c - '0';
      if (file > 8) return false;
      continue;
    }
    if (file >= 8 || rank < 0) return false;
    parsed.b.sq[rank * 8 + file] = c;
    ++file;
  }
  if (rank != 0 || file != 8) return false;

  parsed.whiteToMove = side != "b";

  parsed.castling = 0;
  if (rights.find('K') != std::string::npos) parsed.castling |= 1;
  if (rights.find('Q') != std::string::npos) parsed.castling |= 2;
  if (rights.find('k') != std::string::npos) parsed.castling |= 4;
  if (rights.find('q') != std::string::npos) parsed.castling |= 8;

  parsed.epSquare = -1;
  if (enPassant.size() == 2 && enPassant[0] >= 'a' && enPassant[0] <= 'h' &&
      enPassant[1] >= '1' && enPassant[1] <= '8') {
    parsed.epSquare = (enPassant[1] - '1') * 8 + (enPassant[0] - 'a');
  }

  parsed.halfmove = halfmove.empty() ? 0 : std::atoi(halfmove.c_str());
  parsed.fullmove = fullmove.empty() ? 1 : std::atoi(fullmove.c_str());
  if (parsed.halfmove < 0) parsed.halfmove = 0;
  if (parsed.fullmove < 1) parsed.fullmove = 1;

  out = parsed;
  return true;
}

std::string Position::fen() const {
  std::string out;
  for (int rank = 7; rank >= 0; --rank) {
    int empty = 0;
    for (int file = 0; file < 8; ++file) {
      const char c = b.sq[rank * 8 + file];
      if (c == 0) {
        ++empty;
      } else {
        if (empty > 0) {
          out += static_cast<char>('0' + empty);
          empty = 0;
        }
        out += c;
      }
    }
    if (empty > 0) out += static_cast<char>('0' + empty);
    if (rank > 0) out += '/';
  }

  out += ' ';
  out += whiteToMove ? 'w' : 'b';
  out += ' ';

  std::string rights;
  if (castling & 1) rights += 'K';
  if (castling & 2) rights += 'Q';
  if (castling & 4) rights += 'k';
  if (castling & 8) rights += 'q';
  out += rights.empty() ? "-" : rights;

  out += ' ';
  if (epSquare >= 0 && epSquare < 64) {
    out += squareName(epSquare);
  } else {
    out += '-';
  }

  out += ' ';
  out += std::to_string(halfmove);
  out += ' ';
  out += std::to_string(fullmove);
  return out;
}

bool applyBoardDiff(Position& pos, const Board& next, std::string& uciOut) {
  std::vector<int> changed;
  changed.reserve(8);
  for (int i = 0; i < 64; ++i) {
    if (pos.b.sq[i] != next.sq[i]) changed.push_back(i);
  }
  if (changed.empty() || changed.size() > 4) return false;

  int from = -1;
  int to = -1;
  int capturedSq = -1;
  bool castlingMove = false;

  if (changed.size() == 2) {
    const int a = changed[0];
    const int b = changed[1];
    if (pos.b.sq[a] != 0 && next.sq[a] == 0) {
      from = a;
      to = b;
    } else if (pos.b.sq[b] != 0 && next.sq[b] == 0) {
      from = b;
      to = a;
    } else {
      return false;
    }
  } else if (changed.size() == 3) {
    // Взятие на проходе: пешка ушла, вражеская пешка исчезла, одна клетка заполнилась.
    int filled = -1;
    for (int s : changed) {
      if (pos.b.sq[s] == 0 && next.sq[s] != 0) {
        if (filled != -1) return false;
        filled = s;
      }
    }
    if (filled == -1) return false;

    // Из двух опустевших клеток пешка стороны, которая ходит, — источник,
    // а пешка соперника — взятая на проходе.
    for (int s : changed) {
      if (s == filled) continue;
      const char piece = pos.b.sq[s];
      if (piece == 0 || next.sq[s] != 0 || !isPawn(piece)) return false;
      if (isWhitePiece(piece) == pos.whiteToMove) {
        if (from != -1) return false;
        from = s;
      } else {
        if (capturedSq != -1) return false;
        capturedSq = s;
      }
    }
    if (from == -1 || capturedSq == -1) return false;

    to = filled;
    if (std::abs((to % 8) - (from % 8)) != 1) return false;
    if (capturedSq != ((from & ~7) | (to & 7))) return false;
    if (!isPawn(next.sq[to]) || isWhitePiece(next.sq[to]) != pos.whiteToMove) return false;
  } else if (changed.size() == 4) {
    // Рокировка: король сместился на две вертикали, ладья тоже поменяла клетку.
    int kingFrom = -1;
    int kingTo = -1;
    for (int s : changed) {
      if (isKing(pos.b.sq[s]) && next.sq[s] == 0) kingFrom = s;
      if (isKing(next.sq[s]) && pos.b.sq[s] != next.sq[s]) kingTo = s;
    }
    if (kingFrom == -1 || kingTo == -1) return false;
    if (kingFrom / 8 != kingTo / 8) return false;
    if (std::abs((kingTo % 8) - (kingFrom % 8)) != 2) return false;
    from = kingFrom;
    to = kingTo;
    castlingMove = true;
  } else {
    return false;
  }

  if (from < 0 || to < 0) return false;

  const char mover = pos.b.sq[from];
  if (mover == 0) return false;
  if (next.sq[to] == 0) return false;
  if (isWhitePiece(mover) != pos.whiteToMove) return false;

  const char captured = pos.b.sq[to];
  if (captured != 0 && isWhitePiece(captured) == isWhitePiece(mover)) return false;

  char placed = next.sq[to];
  std::string promotion;
  if (isPawn(mover)) {
    const int rank = to / 8;
    const bool lastRank = isWhitePiece(mover) ? (rank == 7) : (rank == 0);
    if (lastRank) {
      if (isPawn(placed)) {
        placed = isWhitePiece(mover) ? 'Q' : 'q';
        promotion = "q";
      } else {
        promotion = pieceToFenChar(static_cast<char>(std::tolower(placed)));
      }
    }
  }
  if (isWhitePiece(placed) != isWhitePiece(mover)) return false;

  Board updated = next;
  updated.sq[to] = placed;
  updated.sq[from] = 0;
  if (capturedSq >= 0) updated.sq[capturedSq] = 0;

  // Права на рокировку.
  int cast = pos.castling;
  if (isKing(mover)) cast = isWhitePiece(mover) ? (cast & ~3) : (cast & ~12);
  auto clearCorner = [&cast](int square) {
    if (square == 0) cast &= ~2;
    else if (square == 7) cast &= ~1;
    else if (square == 56) cast &= ~8;
    else if (square == 63) cast &= ~4;
  };
  clearCorner(from);
  clearCorner(to);
  if (castlingMove) cast = isWhitePiece(mover) ? (cast & ~3) : (cast & ~12);

  int ep = -1;
  if (isPawn(mover) && std::abs(to - from) == 16) ep = (from + to) / 2;

  int half = pos.halfmove;
  if (isPawn(mover) || captured != 0 || capturedSq >= 0) {
    half = 0;
  } else {
    ++half;
  }
  const int full = pos.fullmove + (pos.whiteToMove ? 0 : 1);

  uciOut = squareName(from) + squareName(to) + promotion;

  pos.b = updated;
  pos.castling = cast;
  pos.epSquare = ep;
  pos.halfmove = half;
  pos.fullmove = full;
  pos.whiteToMove = !pos.whiteToMove;
  return true;
}

std::string boardToAscii(const Board& b) {
  std::string out;
  for (int rank = 7; rank >= 0; --rank) {
    out += std::to_string(rank + 1);
    out += ' ';
    for (int file = 0; file < 8; ++file) {
      const char c = b.sq[rank * 8 + file];
      out += c == 0 ? '.' : c;
      out += ' ';
    }
    out += '\n';
  }
  out += "  a b c d e f g h\n";
  return out;
}

}  // namespace chess
