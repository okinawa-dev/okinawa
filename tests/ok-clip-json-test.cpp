// tests/ok-clip-json-test.cpp
#include "okinawa/animation/clip.hpp"
#include "okinawa/animation/skeleton.hpp"
#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>
#include <filesystem>
#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>
#include <nlohmann/json.hpp>
#include <string>
#include <unistd.h>
#include <vector>

using Catch::Matchers::WithinAbs;

namespace {

  const float EXACT = 1e-6f;

  OkClip wave() {
    OkClip                   clip;
    std::vector<std::string> names;
    names.push_back("pelvis");
    names.push_back("wrist_l");
    clip.setBoneNames(names);
    clip.setFps(8.0f);
    clip.setLoop(true);
    for (int i = 0; i < 3; i++) {
      std::vector<glm::quat> rotations;
      rotations.push_back(OkSkeleton::makeQuat(0.0f, 0.0f, 0.0f, 1.0f));
      rotations.push_back(glm::angleAxis(0.2f * static_cast<float>(i),
                                         glm::vec3(0.0f, 0.0f, 1.0f)));
      clip.addFrame(glm::vec3(0.0f, 1.0f + 0.01f * static_cast<float>(i), 0.0f),
                    rotations);
    }
    return clip;
  }

  bool mentions(const std::string &text, const std::string &part) {
    return text.find(part) != std::string::npos;
  }

  // A valid document with one bone and two frames; the tests break it.
  nlohmann::json validDoc() {
    return nlohmann::json::parse(
        R"({"format":"okinawa-clip","version":1,"fps":12,"loop":false,)"
        R"("frameCount":2,"bones":["root"],"frames":[)"
        R"({"root":[0,0,0],"rotations":[[0,0,0,1]]},)"
        R"({"root":[1,0,0],"rotations":[[0,0,0,1]]}]})");
  }

}  // namespace

TEST_CASE("A clip survives a round trip through its JSON", "[clip-json]") {
  OkClip      clip = wave();
  std::string text = clip.toJson();
  REQUIRE(mentions(text, "\"okinawa-clip\""));
  OkClip      back;
  std::string error;
  REQUIRE(back.fromJson(text, &error));
  REQUIRE(back.getFrameCount() == 3);
  REQUIRE(back.getLoop());
  REQUIRE(back.getFps() == 8.0f);
  REQUIRE(back.getBoneNames()[1] == "wrist_l");
  REQUIRE_THAT(back.getFrame(2).root.y, WithinAbs(1.02f, EXACT));
  REQUIRE_THAT(back.getFrame(2).rotations[1].z,
               WithinAbs(clip.getFrame(2).rotations[1].z, EXACT));
}

TEST_CASE("The document carries its frame count", "[clip-json]") {
  nlohmann::json doc = nlohmann::json::parse(wave().toJson());
  REQUIRE(doc["frameCount"] == 3);
  REQUIRE(doc["frames"][0]["rotations"][1].size() == 4);
}

TEST_CASE("A bad clip document is refused with a message saying where",
          "[clip-json]") {
  OkClip         clip = wave();
  std::string    error;
  nlohmann::json doc = validDoc();

  SECTION("a frame count that does not match") {
    doc["frameCount"] = 5;
    REQUIRE_FALSE(clip.fromJson(doc.dump(), &error));
    REQUIRE(mentions(error, "frameCount"));
  }
  SECTION("a frame with too few rotations") {
    doc["frames"][1]["rotations"] = nlohmann::json::array();
    REQUIRE_FALSE(clip.fromJson(doc.dump(), &error));
    REQUIRE(mentions(error, "frame 1"));
  }
  SECTION("a rate that is not one") {
    doc["fps"] = 0;
    REQUIRE_FALSE(clip.fromJson(doc.dump(), &error));
    REQUIRE(mentions(error, "fps"));
  }
  SECTION("a rate too large for a float") {
    doc["fps"] = 1e300;
    REQUIRE_FALSE(clip.fromJson(doc.dump(), &error));
    REQUIRE(mentions(error, "fps"));
  }
  SECTION("a version past the range of an int") {
    // 2^32 + 1 truncates to 1 when read as a 32-bit int.
    doc["version"] = 4294967297LL;
    REQUIRE_FALSE(clip.fromJson(doc.dump(), &error));
    REQUIRE(mentions(error, "version"));
  }
  SECTION("a root too large for a float") {
    doc["frames"][0]["root"][1] = -1e300;
    REQUIRE_FALSE(clip.fromJson(doc.dump(), &error));
    REQUIRE(mentions(error, "frame 0"));
    REQUIRE(mentions(error, "root"));
  }
  SECTION("a rotation of zero length") {
    doc["frames"][1]["rotations"][0] = nlohmann::json::array({0, 0, 0, 0});
    REQUIRE_FALSE(clip.fromJson(doc.dump(), &error));
    REQUIRE(mentions(error, "frame 1"));
    REQUIRE(mentions(error, "'root'"));
  }
  SECTION("a bone named twice") {
    doc["bones"] = nlohmann::json::array({"root", "root"});
    REQUIRE_FALSE(clip.fromJson(doc.dump(), &error));
    REQUIRE(mentions(error, "root"));
  }
  REQUIRE(clip.getFrameCount() == 3);
}

TEST_CASE("A valid document without frameCount reads", "[clip-json]") {
  nlohmann::json doc = validDoc();
  doc.erase("frameCount");
  OkClip      clip;
  std::string error;
  REQUIRE(clip.fromJson(doc.dump(), &error));
  REQUIRE(clip.getFrameCount() == 2);
}

TEST_CASE("A clip with no bones is not saved", "[clip-json]") {
  std::filesystem::path file =
      std::filesystem::temp_directory_path() /
      ("okinawa-test-empty-" + std::to_string(getpid()) + ".clip.json");
  std::filesystem::remove(file);
  OkClip      empty;
  std::string error;
  REQUIRE_FALSE(empty.save(file.string(), &error));
  REQUIRE(mentions(error, "Clip has no bones"));
  REQUIRE(mentions(error, file.string()));
  REQUIRE_FALSE(std::filesystem::exists(file));
}

TEST_CASE("Clips save and load through a file", "[clip-json]") {
  // One name per process, so two test runs never share the file.
  std::filesystem::path file =
      std::filesystem::temp_directory_path() /
      ("okinawa-test-" + std::to_string(getpid()) + ".clip.json");
  std::filesystem::remove(file);
  std::string error;
  REQUIRE(wave().save(file.string(), &error));
  OkClip back;
  REQUIRE(back.load(file.string(), &error));
  REQUIRE(back.getFrameCount() == 3);
  std::filesystem::remove(file);
  REQUIRE_FALSE(back.load(file.string(), &error));
  REQUIRE(mentions(error, file.string()));
}

TEST_CASE("A clip that moves every bone keeps its translations through JSON",
          "[clip-json]") {
  OkClip                   clip;
  std::vector<std::string> names;
  names.push_back("root");
  names.push_back("foot");
  clip.setBoneNames(names);
  std::vector<glm::quat> still(2, OkSkeleton::makeQuat(0, 0, 0, 1));
  std::vector<glm::vec3> moves;
  moves.push_back(glm::vec3(0.0f, 1.0f, 0.0f));
  moves.push_back(glm::vec3(0.25f, 0.0f, -0.5f));
  REQUIRE(clip.addFrame(moves, still));
  nlohmann::json doc = nlohmann::json::parse(clip.toJson());
  // Version 2 only for what version 1 cannot say.
  REQUIRE(doc["version"] == 2);
  REQUIRE(doc["frames"][0]["translations"].size() == 2);
  REQUIRE(nlohmann::json::parse(wave().toJson())["version"] == 1);
  OkClip      back;
  std::string error;
  REQUIRE(back.fromJson(clip.toJson(), &error));
  REQUIRE(back.hasTranslations());
  REQUIRE_THAT(back.getFrame(0).translations[1].z, WithinAbs(-0.5f, EXACT));
  REQUIRE_THAT(back.getFrame(0).root.y, WithinAbs(1.0f, EXACT));

  nlohmann::json broken = doc;
  broken["frames"][0]["translations"].erase(1);
  REQUIRE_FALSE(back.fromJson(broken.dump(), &error));
  REQUIRE(mentions(error, "translations"));
}
