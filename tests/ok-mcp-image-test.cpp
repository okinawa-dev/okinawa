// tests/ok-mcp-image-test.cpp
#include "okinawa/mcp/mcp-image.hpp"
#include <catch2/catch_test_macros.hpp>
#include <climits>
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

TEST_CASE("Base64 handles empty input and a longer string", "[mcp-image]") {
  std::vector<unsigned char> none;
  REQUIRE(OkMcpImage::base64(none).empty());
  std::string                text = "foobar";
  std::vector<unsigned char> bytes(text.begin(), text.end());
  REQUIRE(OkMcpImage::base64(bytes) == "Zm9vYmFy");
}

TEST_CASE("PNG encoding refuses bad sizes and records the size",
          "[mcp-image]") {
  std::vector<unsigned char> png;
  REQUIRE_FALSE(OkMcpImage::encodePng(ramp(3, 2), 0, 2, png));
  REQUIRE_FALSE(OkMcpImage::encodePng(ramp(3, 2), 3, 0, png));
  REQUIRE_FALSE(OkMcpImage::encodePng(ramp(1, 1), 3, 2, png));
  REQUIRE(OkMcpImage::encodePng(ramp(3, 2), 3, 2, png));
  REQUIRE(png.size() > 24);
  REQUIRE(png[16] == 0);
  REQUIRE(png[17] == 0);
  REQUIRE(png[18] == 0);
  REQUIRE(png[19] == 3);
  REQUIRE(png[20] == 0);
  REQUIRE(png[21] == 0);
  REQUIRE(png[22] == 0);
  REQUIRE(png[23] == 2);
}

TEST_CASE("Flipping an odd number of rows keeps the middle", "[mcp-image]") {
  std::vector<unsigned char> px = ramp(2, 3);
  OkMcpImage::flipRows(px, 2, 3);
  REQUIRE(px[1] == 20);
  REQUIRE(px[(2 * 1) * 4 + 1] == 10);
  REQUIRE(px[(2 * 2) * 4 + 1] == 0);
  SECTION("Bad input is left alone") {
    std::vector<unsigned char> small = ramp(1, 1);
    OkMcpImage::flipRows(small, 0, 5);
    OkMcpImage::flipRows(small, 4, 4);
    REQUIRE(small == ramp(1, 1));
  }
}

TEST_CASE("Shrinking handles odd shapes and bad input", "[mcp-image]") {
  std::vector<unsigned char> out;
  int                        w = 99;
  int                        h = 99;
  OkMcpImage::fitInside(ramp(5, 3), 5, 3, 2, out, w, h);
  REQUIRE(w == 2);
  REQUIRE(h == 1);
  REQUIRE(out.size() == 2 * 1 * 4);
  OkMcpImage::fitInside(ramp(10, 1), 10, 1, 5, out, w, h);
  REQUIRE(w == 5);
  REQUIRE(h == 1);
  OkMcpImage::fitInside(ramp(4, 2), 4, 2, 0, out, w, h);
  REQUIRE(w == 4);
  REQUIRE(h == 2);
  REQUIRE(out == ramp(4, 2));
  OkMcpImage::fitInside(ramp(4, 2), 0, 2, 2, out, w, h);
  REQUIRE(w == 0);
  REQUIRE(h == 0);
  REQUIRE(out.empty());
  OkMcpImage::fitInside(ramp(1, 1), 4, 4, 2, out, w, h);
  REQUIRE(w == 0);
  REQUIRE(h == 0);
  REQUIRE(out.empty());
}

TEST_CASE("Shrinking a very wide strip keeps one row", "[mcp-image]") {
  std::vector<unsigned char> out;
  int                        w = 0;
  int                        h = 0;
  OkMcpImage::fitInside(ramp(100, 1), 100, 1, 10, out, w, h);
  REQUIRE(w == 10);
  REQUIRE(h == 1);
}

TEST_CASE("Crop edges are exact and overflow safe", "[mcp-image]") {
  std::vector<unsigned char> out;
  REQUIRE(OkMcpImage::crop(ramp(4, 4), 4, 4, 2, 2, 2, 2, out));
  REQUIRE(out.size() == 2 * 2 * 4);
  REQUIRE_FALSE(OkMcpImage::crop(ramp(4, 4), 4, 4, -1, 0, 2, 2, out));
  REQUIRE_FALSE(OkMcpImage::crop(ramp(4, 4), 4, 4, 0, -1, 2, 2, out));
  REQUIRE_FALSE(OkMcpImage::crop(ramp(4, 4), 4, 4, 1, 0, INT_MAX, 2, out));
  REQUIRE_FALSE(OkMcpImage::crop(ramp(4, 4), 4, 4, 0, 1, 2, INT_MAX, out));
  REQUIRE_FALSE(OkMcpImage::crop(ramp(1, 1), 4, 4, 0, 0, 2, 2, out));
  REQUIRE_FALSE(OkMcpImage::crop(ramp(4, 4), 0, 4, 0, 0, 1, 1, out));
}

TEST_CASE("Enlarging treats a factor below one as one", "[mcp-image]") {
  std::vector<unsigned char> out;
  OkMcpImage::enlarge(ramp(2, 2), 2, 2, 0, out);
  REQUIRE(out == ramp(2, 2));
  OkMcpImage::enlarge(ramp(2, 2), 0, 2, 3, out);
  REQUIRE(out.empty());
}
