// tests/ok-mcp-image-test.cpp
#include "okinawa/mcp/mcp-image.hpp"
#include <catch2/catch_test_macros.hpp>
#include <string>
#include <vector>

namespace {
  // A width x height image where pixel (x, y) is (x*10, y*10, 7, 255).
  std::vector<unsigned char> ramp(int width, int height) {
    std::vector<unsigned char> px(static_cast<size_t>(width) * height * 4);
    for (int y = 0; y < height; y++) {
      for (int x = 0; x < width; x++) {
        size_t i  = (static_cast<size_t>(y) * width + x) * 4;
        px[i]     = static_cast<unsigned char>(x * 10);
        px[i + 1] = static_cast<unsigned char>(y * 10);
        px[i + 2] = 7;
        px[i + 3] = 255;
      }
    }
    return px;
  }
}  // namespace

TEST_CASE("Base64 pads like the standard says", "[mcp-image]") {
  std::vector<unsigned char> man;
  man.push_back('M');
  man.push_back('a');
  man.push_back('n');
  REQUIRE(OkMcpImage::base64(man) == "TWFu");
  man.pop_back();
  REQUIRE(OkMcpImage::base64(man) == "TWE=");
  man.pop_back();
  REQUIRE(OkMcpImage::base64(man) == "TQ==");
}

TEST_CASE("A PNG starts with its signature", "[mcp-image]") {
  std::vector<unsigned char> png;
  REQUIRE(OkMcpImage::encodePng(ramp(3, 2), 3, 2, png));
  REQUIRE(png.size() > 8);
  REQUIRE(png[0] == 0x89);
  REQUIRE(png[1] == 'P');
  REQUIRE(png[2] == 'N');
  REQUIRE(png[3] == 'G');
}

TEST_CASE("Rows flip top to bottom", "[mcp-image]") {
  std::vector<unsigned char> px = ramp(2, 3);
  OkMcpImage::flipRows(px, 2, 3);
  REQUIRE(px[1] == 20);  // first row now holds y = 2
}

TEST_CASE("A crop keeps the pixels it names", "[mcp-image]") {
  std::vector<unsigned char> out;
  REQUIRE(OkMcpImage::crop(ramp(4, 4), 4, 4, 1, 2, 2, 2, out));
  REQUIRE(out.size() == 2 * 2 * 4);
  REQUIRE(out[0] == 10);  // x = 1
  REQUIRE(out[1] == 20);  // y = 2
  SECTION("A crop outside the image is refused") {
    REQUIRE_FALSE(OkMcpImage::crop(ramp(4, 4), 4, 4, 3, 3, 2, 2, out));
    REQUIRE_FALSE(OkMcpImage::crop(ramp(4, 4), 4, 4, 0, 0, 0, 2, out));
  }
}

TEST_CASE("Shrinking averages boxes and keeps the shape", "[mcp-image]") {
  std::vector<unsigned char> out;
  int                        w = 0;
  int                        h = 0;
  OkMcpImage::fitInside(ramp(4, 2), 4, 2, 2, out, w, h);
  REQUIRE(w == 2);
  REQUIRE(h == 1);
  REQUIRE(out[0] == 5);  // mean of x = 0 and x = 1, times 10
  REQUIRE(out[1] == 5);  // mean of y = 0 and y = 1, times 10
  SECTION("An image already small enough is left alone") {
    OkMcpImage::fitInside(ramp(4, 2), 4, 2, 10, out, w, h);
    REQUIRE(w == 4);
    REQUIRE(h == 2);
    REQUIRE(out == ramp(4, 2));
  }
}

TEST_CASE("Enlarging repeats every pixel", "[mcp-image]") {
  std::vector<unsigned char> out;
  OkMcpImage::enlarge(ramp(2, 1), 2, 1, 3, out);
  REQUIRE(out.size() == 6 * 3 * 4);
  REQUIRE(out[2 * 4] == 0);   // (2, 0) still comes from x = 0
  REQUIRE(out[3 * 4] == 10);  // (3, 0) comes from x = 1
}
