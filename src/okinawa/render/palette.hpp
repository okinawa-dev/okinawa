// src/okinawa/render/palette.hpp
#ifndef OK_PALETTE_HPP
#define OK_PALETTE_HPP

#include <array>
#include <vector>

/**
 * @brief A short list of colours a picture is allowed to use.
 *
 * Colours are RGB from 0 to 1, in the engine's (sRGB) space, and are
 * compared by plain squared distance -- the same arithmetic the pixel
 * pass's shader uses, so a colour lands on the same entry either way.
 */
class OkPalette {
public:
  /// The most colours a palette holds (the shader's array).
  static const int MAX_COLORS = 64;

  OkPalette();

  /** @brief Append a colour; false when the palette is full. */
  bool addColor(float r, float g, float b);
  void clear();
  int  getSize() const;
  /** @brief A colour; black when out of range. */
  const std::array<float, 3> &getColor(int index) const;
  /** @brief The closest colour's index (ties: the lowest); -1 if empty. */
  int nearest(float r, float g, float b) const;
  /** @brief The colour of least luma (ties: the lowest); -1 if empty. */
  int darkest() const;

  /**
   * @brief Up to `maxColors` colours that stand for an image.
   *
   * Only opaque pixels count (alpha of 128 or more). An image with no
   * more distinct colours than asked gives exactly those; otherwise the
   * colours are split by median cut -- the box with the widest channel
   * is halved at its median until there are enough boxes -- and each box
   * gives its average. The same pixels always give the same palette.
   *
   * @param rgba RGBA8, width * height pixels.
   */
  static OkPalette fromImage(const std::vector<unsigned char> &rgba, int width,
                             int height, int maxColors);

private:
  std::vector<std::array<float, 3>> colors;
  std::array<float, 3>              noColor;
};

#endif
