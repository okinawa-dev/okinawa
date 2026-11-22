// tests/ok-palette-test.cpp
#include "okinawa/render/palette.hpp"
#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>
#include <vector>

using Catch::Matchers::WithinAbs;

namespace {

  const float BYTE = 1.0f / 255.0f;

  void put(std::vector<unsigned char> *rgba, unsigned char r, unsigned char g,
           unsigned char b, unsigned char a, int times) {
    for (int i = 0; i < times; i++) {
      rgba->push_back(r);
      rgba->push_back(g);
      rgba->push_back(b);
      rgba->push_back(a);
    }
  }

}  // namespace

TEST_CASE("A palette finds the nearest and the darkest colour", "[palette]") {
  OkPalette palette;
  REQUIRE(palette.nearest(0.5f, 0.5f, 0.5f) == -1);
  REQUIRE(palette.darkest() == -1);
  palette.addColor(1.0f, 1.0f, 1.0f);
  palette.addColor(0.1f, 0.1f, 0.2f);
  palette.addColor(1.0f, 0.0f, 0.0f);
  REQUIRE(palette.getSize() == 3);
  REQUIRE(palette.nearest(0.9f, 0.1f, 0.1f) == 2);
  REQUIRE(palette.nearest(0.8f, 0.8f, 0.8f) == 0);
  REQUIRE(palette.darkest() == 1);
}

TEST_CASE("A palette holds at most 64 colours", "[palette]") {
  OkPalette palette;
  for (int i = 0; i < OkPalette::MAX_COLORS; i++) {
    REQUIRE(palette.addColor(0.0f, 0.0f, static_cast<float>(i) / 64.0f));
  }
  REQUIRE_FALSE(palette.addColor(1.0f, 1.0f, 1.0f));
  REQUIRE(palette.getSize() == OkPalette::MAX_COLORS);
}

TEST_CASE("Few colours come out of an image exactly", "[palette]") {
  std::vector<unsigned char> rgba;
  put(&rgba, 200, 10, 10, 255, 5);
  put(&rgba, 10, 10, 200, 255, 2);
  put(&rgba, 10, 200, 10, 255, 1);
  put(&rgba, 255, 255, 255, 0, 8);  // transparent: not part of the sprite
  OkPalette palette = OkPalette::fromImage(rgba, 4, 4, 16);
  REQUIRE(palette.getSize() == 3);
  int red = palette.nearest(200 * BYTE, 10 * BYTE, 10 * BYTE);
  REQUIRE_THAT(palette.getColor(red)[0], WithinAbs(200 * BYTE, 1e-6f));
}

TEST_CASE("Many colours are cut down by median cut, deterministically",
          "[palette]") {
  std::vector<unsigned char> rgba;
  put(&rgba, 250, 0, 0, 255, 4);
  put(&rgba, 230, 20, 0, 255, 4);
  put(&rgba, 0, 0, 250, 255, 4);
  put(&rgba, 0, 20, 230, 255, 4);
  OkPalette two = OkPalette::fromImage(rgba, 4, 4, 2);
  REQUIRE(two.getSize() == 2);
  // The two reds share a colour, the two blues the other.
  int a = two.nearest(250 * BYTE, 0, 0);
  int b = two.nearest(230 * BYTE, 20 * BYTE, 0);
  int c = two.nearest(0, 0, 250 * BYTE);
  REQUIRE(a == b);
  REQUIRE(a != c);
  REQUIRE_THAT(two.getColor(a)[0], WithinAbs(240 * BYTE, 1e-6f));
  // The same image always gives the same palette.
  OkPalette again = OkPalette::fromImage(rgba, 4, 4, 2);
  REQUIRE(again.getColor(0) == two.getColor(0));
  REQUIRE(again.getColor(1) == two.getColor(1));
}

TEST_CASE("A bad image gives an empty palette", "[palette]") {
  std::vector<unsigned char> rgba(8, 255);
  REQUIRE(OkPalette::fromImage(rgba, 4, 4, 16).getSize() == 0);
  REQUIRE(OkPalette::fromImage(rgba, 2, 1, 0).getSize() == 0);
}
