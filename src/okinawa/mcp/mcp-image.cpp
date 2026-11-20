// src/okinawa/mcp/mcp-image.cpp
#include "mcp-image.hpp"

#include <cmath>
#include <cstring>

// The one definition of the PNG writer in the engine. It used to live in
// mcp-server.cpp, which is empty without MCP, so a build without the
// server had no encoder at all.
#define STB_IMAGE_WRITE_IMPLEMENTATION
#include <stb_image_write.h>

namespace {
  void appendBytes(void *context, void *data, int size) {
    std::vector<unsigned char> *out =
        static_cast<std::vector<unsigned char> *>(context);
    unsigned char *bytes = static_cast<unsigned char *>(data);
    out->insert(out->end(), bytes, bytes + size);
  }
}  // namespace

std::string OkMcpImage::base64(const std::vector<unsigned char> &data) {
  static const std::string table =
      "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
  std::string out;
  out.reserve(((data.size() + 2) / 3) * 4);
  size_t i = 0;
  while (i + 2 < data.size()) {
    unsigned int n = (static_cast<unsigned int>(data[i]) << 16) |
                     (static_cast<unsigned int>(data[i + 1]) << 8) |
                     data[i + 2];
    out.push_back(table[(n >> 18) & 0x3F]);
    out.push_back(table[(n >> 12) & 0x3F]);
    out.push_back(table[(n >> 6) & 0x3F]);
    out.push_back(table[n & 0x3F]);
    i += 3;
  }
  size_t remaining = data.size() - i;
  if (remaining == 1) {
    unsigned int n = static_cast<unsigned int>(data[i]) << 16;
    out.push_back(table[(n >> 18) & 0x3F]);
    out.push_back(table[(n >> 12) & 0x3F]);
    out += "==";
  } else if (remaining == 2) {
    unsigned int n = (static_cast<unsigned int>(data[i]) << 16) |
                     (static_cast<unsigned int>(data[i + 1]) << 8);
    out.push_back(table[(n >> 18) & 0x3F]);
    out.push_back(table[(n >> 12) & 0x3F]);
    out.push_back(table[(n >> 6) & 0x3F]);
    out.push_back('=');
  }
  return out;
}

bool OkMcpImage::encodePng(const std::vector<unsigned char> &rgba, int width,
                           int height, std::vector<unsigned char> &png) {
  png.clear();
  if (width <= 0 || height <= 0 ||
      rgba.size() < static_cast<size_t>(width) * height * 4) {
    return false;
  }
  int rc = stbi_write_png_to_func(appendBytes, &png, width, height, 4,
                                  rgba.data(), width * 4);
  return rc != 0 && !png.empty();
}

void OkMcpImage::flipRows(std::vector<unsigned char> &rgba, int width,
                          int height) {
  size_t                     stride = static_cast<size_t>(width) * 4;
  std::vector<unsigned char> row(stride);
  for (int y = 0; y < height / 2; y++) {
    unsigned char *top    = &rgba[stride * y];
    unsigned char *bottom = &rgba[stride * (height - 1 - y)];
    memcpy(row.data(), top, stride);
    memcpy(top, bottom, stride);
    memcpy(bottom, row.data(), stride);
  }
}

bool OkMcpImage::crop(const std::vector<unsigned char> &rgba, int width,
                      int height, int x, int y, int cropWidth, int cropHeight,
                      std::vector<unsigned char> &out) {
  if (cropWidth <= 0 || cropHeight <= 0 || x < 0 || y < 0 ||
      x + cropWidth > width || y + cropHeight > height) {
    return false;
  }
  out.resize(static_cast<size_t>(cropWidth) * cropHeight * 4);
  for (int row = 0; row < cropHeight; row++) {
    memcpy(&out[static_cast<size_t>(row) * cropWidth * 4],
           &rgba[(static_cast<size_t>(y + row) * width + x) * 4],
           static_cast<size_t>(cropWidth) * 4);
  }
  return true;
}

void OkMcpImage::fitInside(const std::vector<unsigned char> &rgba, int width,
                           int height, int maxSide,
                           std::vector<unsigned char> &out, int &outWidth,
                           int &outHeight) {
  int longest = width > height ? width : height;
  if (maxSide <= 0 || longest <= maxSide) {
    out       = rgba;
    outWidth  = width;
    outHeight = height;
    return;
  }
  double scale = static_cast<double>(maxSide) / longest;
  outWidth     = static_cast<int>(std::floor(width * scale + 0.5));
  outHeight    = static_cast<int>(std::floor(height * scale + 0.5));
  if (outWidth < 1) {
    outWidth = 1;
  }
  if (outHeight < 1) {
    outHeight = 1;
  }
  out.assign(static_cast<size_t>(outWidth) * outHeight * 4, 0);
  for (int oy = 0; oy < outHeight; oy++) {
    int y0 = oy * height / outHeight;
    int y1 = (oy + 1) * height / outHeight;
    if (y1 <= y0) {
      y1 = y0 + 1;
    }
    for (int ox = 0; ox < outWidth; ox++) {
      int x0 = ox * width / outWidth;
      int x1 = (ox + 1) * width / outWidth;
      if (x1 <= x0) {
        x1 = x0 + 1;
      }
      unsigned long sum[4] = {0, 0, 0, 0};
      unsigned long count  = 0;
      for (int y = y0; y < y1; y++) {
        for (int x = x0; x < x1; x++) {
          size_t i = (static_cast<size_t>(y) * width + x) * 4;
          for (int c = 0; c < 4; c++) {
            sum[c] += rgba[i + c];
          }
          count++;
        }
      }
      size_t o = (static_cast<size_t>(oy) * outWidth + ox) * 4;
      for (int c = 0; c < 4; c++) {
        out[o + c] = static_cast<unsigned char>(sum[c] / count);
      }
    }
  }
}

void OkMcpImage::enlarge(const std::vector<unsigned char> &rgba, int width,
                         int height, int factor,
                         std::vector<unsigned char> &out) {
  if (factor < 1) {
    factor = 1;
  }
  int bigWidth  = width * factor;
  int bigHeight = height * factor;
  out.resize(static_cast<size_t>(bigWidth) * bigHeight * 4);
  for (int y = 0; y < bigHeight; y++) {
    for (int x = 0; x < bigWidth; x++) {
      size_t from = (static_cast<size_t>(y / factor) * width + x / factor) * 4;
      size_t to   = (static_cast<size_t>(y) * bigWidth + x) * 4;
      memcpy(&out[to], &rgba[from], 4);
    }
  }
}
