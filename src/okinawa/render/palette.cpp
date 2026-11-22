// src/okinawa/render/palette.cpp
#include "palette.hpp"

#include <algorithm>
#include <array>
#include <vector>

namespace {

  // A pixel at least this opaque is part of the picture.
  const unsigned char OPAQUE_ALPHA = 128;
  const float         BYTE_SCALE   = 255.0f;

  // Colours are handled as 0xRRGGBB while being cut.
  unsigned int pack(unsigned char r, unsigned char g, unsigned char b) {
    return (static_cast<unsigned int>(r) << 16u) |
           (static_cast<unsigned int>(g) << 8u) | static_cast<unsigned int>(b);
  }

  int channelOf(unsigned int packed, int channel) {
    unsigned int shift = static_cast<unsigned int>(16 - 8 * channel);
    return static_cast<int>((packed >> shift) & 0xFFu);
  }

  // Orders by one channel, then by the whole colour, so a sort is total
  // and every run sorts alike.
  bool byRed(unsigned int a, unsigned int b) {
    int ca = channelOf(a, 0);
    int cb = channelOf(b, 0);
    return ca != cb ? ca < cb : a < b;
  }

  bool byGreen(unsigned int a, unsigned int b) {
    int ca = channelOf(a, 1);
    int cb = channelOf(b, 1);
    return ca != cb ? ca < cb : a < b;
  }

  bool byBlue(unsigned int a, unsigned int b) {
    int ca = channelOf(a, 2);
    int cb = channelOf(b, 2);
    return ca != cb ? ca < cb : a < b;
  }

  struct Box {
    size_t begin;
    size_t end;
  };

  /** @brief The channel a box is widest in, and how wide. */
  int widestChannel(const std::vector<unsigned int> &pixels, const Box &box,
                    int *range) {
    int best      = 0;
    int bestRange = -1;
    for (int channel = 0; channel < 3; channel++) {
      int low  = 255;
      int high = 0;
      for (size_t i = box.begin; i < box.end; i++) {
        int value = channelOf(pixels[i], channel);
        low       = std::min(low, value);
        high      = std::max(high, value);
      }
      if (high - low > bestRange) {
        bestRange = high - low;
        best      = channel;
      }
    }
    *range = bestRange;
    return best;
  }

  float luma(const std::array<float, 3> &c) {
    return 0.299f * c[0] + 0.587f * c[1] + 0.114f * c[2];
  }

}  // namespace

const int OkPalette::MAX_COLORS;

OkPalette::OkPalette() {
  noColor.fill(0.0f);
}

bool OkPalette::addColor(float r, float g, float b) {
  if (static_cast<int>(colors.size()) >= MAX_COLORS) {
    return false;
  }
  std::array<float, 3> color;
  color[0] = r;
  color[1] = g;
  color[2] = b;
  colors.push_back(color);
  return true;
}

void OkPalette::clear() {
  colors.clear();
}

int OkPalette::getSize() const {
  return static_cast<int>(colors.size());
}

const std::array<float, 3> &OkPalette::getColor(int index) const {
  if (index < 0 || index >= static_cast<int>(colors.size())) {
    return noColor;
  }
  return colors[static_cast<size_t>(index)];
}

int OkPalette::nearest(float r, float g, float b) const {
  int   best     = -1;
  float bestDist = 0.0f;
  for (size_t i = 0; i < colors.size(); i++) {
    float dr   = r - colors[i][0];
    float dg   = g - colors[i][1];
    float db   = b - colors[i][2];
    float dist = dr * dr + dg * dg + db * db;
    if (best < 0 || dist < bestDist) {
      best     = static_cast<int>(i);
      bestDist = dist;
    }
  }
  return best;
}

int OkPalette::darkest() const {
  int   best     = -1;
  float bestLuma = 0.0f;
  for (size_t i = 0; i < colors.size(); i++) {
    float value = luma(colors[i]);
    if (best < 0 || value < bestLuma) {
      best     = static_cast<int>(i);
      bestLuma = value;
    }
  }
  return best;
}

OkPalette OkPalette::fromImage(const std::vector<unsigned char> &rgba,
                               int width, int height, int maxColors) {
  OkPalette out;
  int       cap   = MAX_COLORS;
  int       limit = std::min(maxColors, cap);
  if (limit <= 0 || width <= 0 || height <= 0 ||
      rgba.size() < static_cast<size_t>(width) * height * 4) {
    return out;
  }
  std::vector<unsigned int> pixels;
  size_t                    count = static_cast<size_t>(width) * height;
  for (size_t i = 0; i < count; i++) {
    if (rgba[i * 4 + 3] >= OPAQUE_ALPHA) {
      pixels.push_back(pack(rgba[i * 4], rgba[i * 4 + 1], rgba[i * 4 + 2]));
    }
  }
  if (pixels.empty()) {
    return out;
  }
  std::sort(pixels.begin(), pixels.end());
  std::vector<unsigned int> distinct = pixels;
  distinct.erase(std::unique(distinct.begin(), distinct.end()), distinct.end());
  if (static_cast<int>(distinct.size()) <= limit) {
    for (size_t i = 0; i < distinct.size(); i++) {
      out.addColor(static_cast<float>(channelOf(distinct[i], 0)) / BYTE_SCALE,
                   static_cast<float>(channelOf(distinct[i], 1)) / BYTE_SCALE,
                   static_cast<float>(channelOf(distinct[i], 2)) / BYTE_SCALE);
    }
    return out;
  }

  std::vector<Box> boxes;
  Box              all;
  all.begin = 0;
  all.end   = pixels.size();
  boxes.push_back(all);
  while (static_cast<int>(boxes.size()) < limit) {
    int bestBox     = -1;
    int bestRange   = 0;
    int bestChannel = 0;
    for (size_t b = 0; b < boxes.size(); b++) {
      int range   = 0;
      int channel = widestChannel(pixels, boxes[b], &range);
      if (range > bestRange) {
        bestRange   = range;
        bestBox     = static_cast<int>(b);
        bestChannel = channel;
      }
    }
    if (bestBox < 0) {
      break;  // every box is one colour already
    }
    Box box = boxes[static_cast<size_t>(bestBox)];
    std::vector<unsigned int>::iterator first =
        pixels.begin() + static_cast<long>(box.begin);
    std::vector<unsigned int>::iterator last =
        pixels.begin() + static_cast<long>(box.end);
    if (bestChannel == 0) {
      std::sort(first, last, byRed);
    } else if (bestChannel == 1) {
      std::sort(first, last, byGreen);
    } else {
      std::sort(first, last, byBlue);
    }
    // The median, moved so that equal values of the channel stay in the
    // same half: forward to the next change, or else back to one.
    size_t middle = box.begin + (box.end - box.begin) / 2;
    if (middle == box.begin) {
      middle = box.begin + 1;
    }
    size_t split = middle;
    while (split < box.end && channelOf(pixels[split - 1], bestChannel) ==
                                  channelOf(pixels[split], bestChannel)) {
      split++;
    }
    if (split >= box.end) {
      split = middle;
      while (split > box.begin + 1 &&
             channelOf(pixels[split - 1], bestChannel) ==
                 channelOf(pixels[split], bestChannel)) {
        split--;
      }
    }
    Box low;
    low.begin = box.begin;
    low.end   = split;
    Box high;
    high.begin                          = split;
    high.end                            = box.end;
    boxes[static_cast<size_t>(bestBox)] = low;
    boxes.push_back(high);
  }

  for (size_t b = 0; b < boxes.size(); b++) {
    std::array<unsigned long long, 3> sum = {0, 0, 0};
    size_t                            n   = boxes[b].end - boxes[b].begin;
    for (size_t i = boxes[b].begin; i < boxes[b].end; i++) {
      for (int c = 0; c < 3; c++) {
        sum[c] += static_cast<unsigned long long>(channelOf(pixels[i], c));
      }
    }
    std::array<float, 3> average;
    for (int c = 0; c < 3; c++) {
      unsigned long long rounded = (sum[c] + n / 2) / n;
      average[static_cast<size_t>(c)] =
          static_cast<float>(rounded) / BYTE_SCALE;
    }
    int same = out.nearest(average[0], average[1], average[2]);
    if (same >= 0 && out.getColor(same) == average) {
      continue;  // two boxes that average alike are one colour
    }
    out.addColor(average[0], average[1], average[2]);
  }
  return out;
}
