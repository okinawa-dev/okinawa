// src/okinawa/mcp/mcp-image.hpp
#ifndef OK_MCP_IMAGE_HPP
#define OK_MCP_IMAGE_HPP

#include <cstddef>
#include <string>
#include <vector>

/**
 * @brief RGBA8 buffer helpers for images an agent is shown.
 *
 * Every buffer is RGBA, 4 bytes a pixel, rows from the top. Kept apart
 * from the server so the capture tools that do not need HTTP (named
 * render targets) and the tests can use them in any build.
 */
class OkMcpImage {
public:
  OkMcpImage() = delete;

  static std::string base64(const std::vector<unsigned char> &bytes);
  static bool        encodePng(const std::vector<unsigned char> &rgba,
                               int width, int height,
                               std::vector<unsigned char> &png);
  // OpenGL reads rows from the bottom; this turns them round in place.
  static void flipRows(std::vector<unsigned char> &rgba, int width,
                       int height);
  // False when the rectangle is empty or reaches outside the image.
  static bool crop(const std::vector<unsigned char> &rgba, int width,
                   int height, int x, int y, int cropWidth, int cropHeight,
                   std::vector<unsigned char> &out);
  // Shrinks so the longest side is at most maxSide, averaging boxes;
  // copies unchanged when it already fits or maxSide <= 0; gives an empty
  // 0 x 0 result for a non-positive size or a short buffer. `out` must not
  // be the same vector as `rgba`.
  static void fitInside(const std::vector<unsigned char> &rgba, int width,
                        int height, int maxSide,
                        std::vector<unsigned char> &out, int &outWidth,
                        int &outHeight);
  // Repeats every pixel factor x factor times (nearest), for pixel art.
  static void enlarge(const std::vector<unsigned char> &rgba, int width,
                      int height, int factor,
                      std::vector<unsigned char> &out);
};

#endif  // OK_MCP_IMAGE_HPP
