#include "okinawa/item/texture.hpp"
#include "test-opengl.hpp"
#include <array>
#include <catch2/catch_test_macros.hpp>
#include <filesystem>
#include <stb_image_write.h>
#include <string>
#include <vector>

// A texture holds what its image holds, whatever the image's channels.
//
// Uploading anything that is not four channels as three asked GL to read
// three bytes a texel from a buffer of one or two: a grey PNG came out as
// garbage read past the end of its pixels. And a row of three-byte texels
// is not a whole number of words unless the width happens to make it
// one, which GL assumes by default: an RGB image of odd width came out
// sheared. Each case is written to a PNG here, loaded, and read back.

namespace {

  // Odd, so no row of one, two or three bytes a texel is a whole number
  // of four-byte words.
  const int WIDTH  = 5;
  const int HEIGHT = 3;

  // What a texel of each source image holds, from its position: no two
  // texels alike, so a misread row or a shifted texel shows.
  unsigned char valueAt(int x, int y, int channel) {
    return static_cast<unsigned char>(10 + y * 60 + x * 9 + channel * 3);
  }

  std::vector<unsigned char> image(int channels) {
    int                        bytes = WIDTH * HEIGHT * channels;
    std::vector<unsigned char> img(static_cast<size_t>(bytes));
    for (int y = 0; y < HEIGHT; y++) {
      for (int x = 0; x < WIDTH; x++) {
        for (int c = 0; c < channels; c++) {
          int at                       = (y * WIDTH + x) * channels + c;
          img[static_cast<size_t>(at)] = valueAt(x, y, c);
        }
      }
    }
    return img;
  }

  // The RGBA a texel of a `channels` image should read back as: grey
  // stays grey, a missing alpha is opaque.
  std::vector<unsigned char> expectedRgba(const std::vector<unsigned char> &src,
                                          int channels, bool flipped) {
    std::vector<unsigned char> out(static_cast<size_t>(WIDTH * HEIGHT * 4));
    for (int y = 0; y < HEIGHT; y++) {
      int sy = flipped ? HEIGHT - 1 - y : y;
      for (int x = 0; x < WIDTH; x++) {
        int                  from = (sy * WIDTH + x) * channels;
        int                  to   = (y * WIDTH + x) * 4;
        const unsigned char *s    = &src[static_cast<size_t>(from)];
        unsigned char       *d    = &out[static_cast<size_t>(to)];
        if (channels <= 2) {
          d[0] = s[0];
          d[1] = s[0];
          d[2] = s[0];
          d[3] = channels == 2 ? s[1] : 255;
        } else {
          d[0] = s[0];
          d[1] = s[1];
          d[2] = s[2];
          d[3] = channels == 4 ? s[3] : 255;
        }
      }
    }
    return out;
  }

  // Level 0 of a texture, as RGBA.
  std::vector<unsigned char> readBack(const OkTexture &texture) {
    std::vector<unsigned char> px(static_cast<size_t>(WIDTH * HEIGHT * 4), 0);
    texture.bind();
    glPixelStorei(GL_PACK_ALIGNMENT, 1);
    glGetTexImage(GL_TEXTURE_2D, 0, GL_RGBA, GL_UNSIGNED_BYTE, px.data());
    OkTexture::unbind();
    return px;
  }

  std::string writePng(const std::string &name, int channels,
                       const std::vector<unsigned char> &img) {
    std::string path =
        (std::filesystem::temp_directory_path() / ("okinawa-texture-" + name))
            .string();
    int ok = stbi_write_png(path.c_str(), WIDTH, HEIGHT, channels, img.data(),
                            WIDTH * channels);
    REQUIRE(ok != 0);
    return path;
  }

}  // namespace

TEST_CASE("A PNG of any channel count loads as the image it is",
          "[texture][channels]") {
  TestGLFWContext context;
  for (int channels = 1; channels <= 4; channels++) {
    INFO("channels: " << channels);
    std::vector<unsigned char> img = image(channels);
    std::string path = writePng("channels-" + std::to_string(channels) + ".png",
                                channels, img);
    OkTexture   texture(path);
    REQUIRE(texture.isLoaded());
    REQUIRE(texture.getWidth() == WIDTH);
    REQUIRE(texture.getHeight() == HEIGHT);
    // Files are loaded flipped, the first row of the texture the image's
    // last.
    REQUIRE(readBack(texture) == expectedRgba(img, channels, true));
    // ...and read again from the same file, the same.
    REQUIRE(texture.reload());
    REQUIRE(readBack(texture) == expectedRgba(img, channels, true));
    std::filesystem::remove(path);
  }
}

TEST_CASE("Raw pixels of any channel count upload as what they are",
          "[texture][channels]") {
  TestGLFWContext context;
  for (int channels = 1; channels <= 4; channels++) {
    INFO("channels: " << channels);
    std::vector<unsigned char> img = image(channels);
    OkTexture                  texture(img.data(), WIDTH, HEIGHT, channels);
    REQUIRE(texture.isLoaded());
    REQUIRE(readBack(texture) == expectedRgba(img, channels, false));

    // Replaced in place with other pixels of the same layout.
    std::vector<unsigned char> other = img;
    for (size_t i = 0; i < other.size(); i++) {
      other[i] = static_cast<unsigned char>(255 - other[i]);
    }
    texture.updateRawData(other.data(), WIDTH, HEIGHT);
    REQUIRE(readBack(texture) == expectedRgba(other, channels, false));
  }
}

TEST_CASE("createFromRawData reads the layout its format names",
          "[texture][channels]") {
  TestGLFWContext             context;
  const std::array<GLenum, 4> formats = {GL_RED, GL_RG, GL_RGB, GL_RGBA};
  for (int channels = 1; channels <= 4; channels++) {
    INFO("channels: " << channels);
    std::vector<unsigned char> img = image(channels);
    OkTexture                  texture(WIDTH, HEIGHT, 4);
    REQUIRE(texture.createFromRawData(
        img.data(), WIDTH, HEIGHT, formats[static_cast<size_t>(channels - 1)]));
    REQUIRE(texture.getChannels() == channels);
    REQUIRE(readBack(texture) == expectedRgba(img, channels, false));
  }
}

TEST_CASE("An upload leaves the unpack alignment as it found it",
          "[texture][channels]") {
  TestGLFWContext context;
  glPixelStorei(GL_UNPACK_ALIGNMENT, 8);
  std::vector<unsigned char> img = image(3);
  OkTexture                  texture(img.data(), WIDTH, HEIGHT, 3);
  GLint                      alignment = 0;
  glGetIntegerv(GL_UNPACK_ALIGNMENT, &alignment);
  REQUIRE(alignment == 8);
  glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
}
