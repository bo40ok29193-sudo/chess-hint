#include "image.h"

#include <windows.h>
#include <objidl.h>
#include <gdiplus.h>

#include <algorithm>
#include <cmath>
#include <cstring>

Image cropImage(const Image& src, int x, int y, int w, int h) {
  Image out(w, h);
  if (src.empty() || w <= 0 || h <= 0) return out;

  for (int row = 0; row < h; ++row) {
    const int sy = y + row;
    if (sy < 0 || sy >= src.h) continue;
    for (int col = 0; col < w; ++col) {
      const int sx = x + col;
      if (sx < 0 || sx >= src.w) continue;
      std::memcpy(out.at(col, row), src.at(sx, sy), 4);
    }
  }
  return out;
}

Image resizeImage(const Image& src, int newW, int newH) {
  Image out(newW, newH);
  if (src.empty() || newW <= 0 || newH <= 0) return out;

  const float scaleX = static_cast<float>(src.w) / static_cast<float>(newW);
  const float scaleY = static_cast<float>(src.h) / static_cast<float>(newH);

  for (int y = 0; y < newH; ++y) {
    const float fy = (static_cast<float>(y) + 0.5f) * scaleY - 0.5f;
    const int y0 = static_cast<int>(std::floor(fy));
    const float ty = fy - static_cast<float>(y0);
    const int cy0 = std::clamp(y0, 0, src.h - 1);
    const int cy1 = std::clamp(y0 + 1, 0, src.h - 1);

    for (int x = 0; x < newW; ++x) {
      const float fx = (static_cast<float>(x) + 0.5f) * scaleX - 0.5f;
      const int x0 = static_cast<int>(std::floor(fx));
      const float tx = fx - static_cast<float>(x0);
      const int cx0 = std::clamp(x0, 0, src.w - 1);
      const int cx1 = std::clamp(x0 + 1, 0, src.w - 1);

      const uint8_t* p00 = src.at(cx0, cy0);
      const uint8_t* p10 = src.at(cx1, cy0);
      const uint8_t* p01 = src.at(cx0, cy1);
      const uint8_t* p11 = src.at(cx1, cy1);

      uint8_t* dst = out.at(x, y);
      for (int c = 0; c < 4; ++c) {
        const float top = p00[c] * (1.0f - tx) + p10[c] * tx;
        const float bottom = p01[c] * (1.0f - tx) + p11[c] * tx;
        const float value = top * (1.0f - ty) + bottom * ty;
        dst[c] = static_cast<uint8_t>(std::clamp(value + 0.5f, 0.0f, 255.0f));
      }
    }
  }
  return out;
}

GrayImage toGrayImage(const Image& src) {
  GrayImage out(src.w, src.h);
  for (int y = 0; y < src.h; ++y) {
    for (int x = 0; x < src.w; ++x) {
      const uint8_t* p = src.at(x, y);
      out.at(x, y) = 0.114f * p[0] + 0.587f * p[1] + 0.299f * p[2];
    }
  }
  return out;
}

GrayImage resizeGrayImage(const GrayImage& src, int newW, int newH) {
  GrayImage out(newW, newH);
  if (src.empty() || newW <= 0 || newH <= 0) return out;

  const float scaleX = static_cast<float>(src.w) / static_cast<float>(newW);
  const float scaleY = static_cast<float>(src.h) / static_cast<float>(newH);

  for (int y = 0; y < newH; ++y) {
    const float fy = (static_cast<float>(y) + 0.5f) * scaleY - 0.5f;
    const int y0 = static_cast<int>(std::floor(fy));
    const float ty = fy - static_cast<float>(y0);
    const int cy0 = std::clamp(y0, 0, src.h - 1);
    const int cy1 = std::clamp(y0 + 1, 0, src.h - 1);

    for (int x = 0; x < newW; ++x) {
      const float fx = (static_cast<float>(x) + 0.5f) * scaleX - 0.5f;
      const int x0 = static_cast<int>(std::floor(fx));
      const float tx = fx - static_cast<float>(x0);
      const int cx0 = std::clamp(x0, 0, src.w - 1);
      const int cx1 = std::clamp(x0 + 1, 0, src.w - 1);

      const float top = src.at(cx0, cy0) * (1.0f - tx) + src.at(cx1, cy0) * tx;
      const float bottom = src.at(cx0, cy1) * (1.0f - tx) + src.at(cx1, cy1) * tx;
      out.at(x, y) = top * (1.0f - ty) + bottom * ty;
    }
  }
  return out;
}

double nccScore(const GrayImage& a, const GrayImage& b) {
  if (a.w != b.w || a.h != b.h || a.v.empty() || b.v.empty()) return -1.0;

  const size_t n = a.v.size();
  double meanA = 0.0;
  double meanB = 0.0;
  for (size_t i = 0; i < n; ++i) {
    meanA += a.v[i];
    meanB += b.v[i];
  }
  meanA /= static_cast<double>(n);
  meanB /= static_cast<double>(n);

  double num = 0.0;
  double denA = 0.0;
  double denB = 0.0;
  for (size_t i = 0; i < n; ++i) {
    const double da = a.v[i] - meanA;
    const double db = b.v[i] - meanB;
    num += da * db;
    denA += da * da;
    denB += db * db;
  }
  if (denA < 1e-9 || denB < 1e-9) return 0.0;
  return num / std::sqrt(denA * denB);
}

namespace {

int findEncoderClsid(const wchar_t* mimeType, CLSID* clsid) {
  UINT count = 0;
  UINT size = 0;
  Gdiplus::GetImageEncodersSize(&count, &size);
  if (size == 0) return -1;

  std::vector<uint8_t> buffer(size);
  auto* codecs = reinterpret_cast<Gdiplus::ImageCodecInfo*>(buffer.data());
  if (Gdiplus::GetImageEncoders(count, size, codecs) != Gdiplus::Ok) return -1;

  for (UINT i = 0; i < count; ++i) {
    if (wcscmp(codecs[i].MimeType, mimeType) == 0) {
      *clsid = codecs[i].Clsid;
      return static_cast<int>(i);
    }
  }
  return -1;
}

std::wstring toWide(const std::string& text) {
  if (text.empty()) return L"";
  const int size = MultiByteToWideChar(CP_UTF8, 0, text.c_str(), -1, nullptr, 0);
  std::wstring out(static_cast<size_t>(size), L'\0');
  MultiByteToWideChar(CP_UTF8, 0, text.c_str(), -1, &out[0], size);
  if (!out.empty() && out.back() == L'\0') out.pop_back();
  return out;
}

// Пути приходят из ANSI-API (GetModuleFileNameA), поэтому это не UTF-8.
std::wstring toWidePath(const std::string& text) {
  if (text.empty()) return L"";
  const int size = MultiByteToWideChar(CP_ACP, 0, text.c_str(), -1, nullptr, 0);
  if (size <= 0) return L"";
  std::wstring out(static_cast<size_t>(size), L'\0');
  MultiByteToWideChar(CP_ACP, 0, text.c_str(), -1, &out[0], size);
  if (!out.empty() && out.back() == L'\0') out.pop_back();
  return out;
}

}  // namespace

bool savePng(const Image& img, const std::string& path) {
  if (img.empty()) return false;

  Gdiplus::Bitmap bmp(img.w, img.h, img.w * 4, PixelFormat32bppARGB,
                      const_cast<BYTE*>(img.px.data()));
  if (bmp.GetLastStatus() != Gdiplus::Ok) return false;

  CLSID clsid{};
  if (findEncoderClsid(L"image/png", &clsid) < 0) return false;

  const std::wstring widePath = toWidePath(path);
  return bmp.Save(widePath.c_str(), &clsid, nullptr) == Gdiplus::Ok;
}
