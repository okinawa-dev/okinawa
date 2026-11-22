// tests/ok-skeleton-json-test.cpp
#include "okinawa/animation/skeleton.hpp"
#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>
#include <filesystem>
#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>
#include <nlohmann/json.hpp>
#include <string>
#include <unistd.h>

using Catch::Matchers::WithinAbs;

namespace {

  const float EXACT = 1e-7f;

  glm::quat identity() {
    return OkSkeleton::makeQuat(0.0f, 0.0f, 0.0f, 1.0f);
  }

  OkSkeleton pelvisAndNeck() {
    OkSkeleton skeleton;
    skeleton.addBone("pelvis", -1, glm::vec3(0.0f, 1.0f, 0.0f), identity());
    skeleton.addBone("neck", 0, glm::vec3(0.0f, 0.5f, 0.0f),
                     glm::angleAxis(0.3f, glm::vec3(1.0f, 0.0f, 0.0f)),
                     glm::vec3(1.0f, 2.0f, 1.0f));
    return skeleton;
  }

  bool mentions(const std::string &text, const std::string &part) {
    return text.find(part) != std::string::npos;
  }

  const char *const ONE_BONE =
      R"({"format":"okinawa-skeleton","version":1,"bones":[)"
      R"({"name":"a","parent":null,"translation":[0,0,0],)"
      R"("rotation":[0,0,0,1]}]})";

}  // namespace

TEST_CASE("A skeleton survives a round trip through its JSON",
          "[skeleton-json]") {
  OkSkeleton  skeleton = pelvisAndNeck();
  std::string text     = skeleton.toJson();
  REQUIRE(mentions(text, "\"okinawa-skeleton\""));

  OkSkeleton  back;
  std::string error;
  REQUIRE(back.fromJson(text, &error));
  REQUIRE(error.empty());
  REQUIRE(back.getBoneCount() == 2);
  REQUIRE(back.getBone(1).name == "neck");
  REQUIRE(back.getBone(1).parent == 0);
  REQUIRE_THAT(back.getBone(0).translation.y, WithinAbs(1.0f, EXACT));
  REQUIRE_THAT(back.getBone(1).rotation.x,
               WithinAbs(skeleton.getBone(1).rotation.x, EXACT));
  REQUIRE_THAT(back.getBone(1).rotation.w,
               WithinAbs(skeleton.getBone(1).rotation.w, EXACT));
  REQUIRE_THAT(back.getBone(1).scale.y, WithinAbs(2.0f, EXACT));
}

TEST_CASE("The document names parents and writes quaternions x, y, z, w",
          "[skeleton-json]") {
  nlohmann::json doc = nlohmann::json::parse(pelvisAndNeck().toJson());
  REQUIRE(doc["version"] == 1);
  REQUIRE(doc["bones"][0]["parent"].is_null());
  REQUIRE(doc["bones"][1]["parent"] == "pelvis");
  REQUIRE(doc["bones"][0]["rotation"].size() == 4);
  REQUIRE(doc["bones"][0]["rotation"][3].get<float>() == 1.0f);
}

TEST_CASE("A minimal document reads, with scale defaulting to one",
          "[skeleton-json]") {
  OkSkeleton  skeleton;
  std::string error;
  REQUIRE(skeleton.fromJson(ONE_BONE, &error));
  REQUIRE(skeleton.getBoneCount() == 1);
  REQUIRE(skeleton.getBone(0).scale.x == 1.0f);
}

TEST_CASE("A bad document is refused with a message saying where",
          "[skeleton-json]") {
  OkSkeleton  skeleton = pelvisAndNeck();
  std::string error;

  SECTION("not JSON") {
    REQUIRE_FALSE(skeleton.fromJson("{oops", &error));
    REQUIRE(mentions(error, "JSON"));
  }
  SECTION("another format") {
    REQUIRE_FALSE(skeleton.fromJson(
        R"({"format":"okinawa-clip","version":1,"bones":[]})", &error));
    REQUIRE(mentions(error, "okinawa-skeleton"));
  }
  SECTION("a version from the future") {
    REQUIRE_FALSE(skeleton.fromJson(
        R"({"format":"okinawa-skeleton","version":99,"bones":[]})", &error));
    REQUIRE(mentions(error, "version"));
  }
  SECTION("a version past the range of an int") {
    // 2^32 + 1 truncates to 1 when read as a 32-bit int.
    REQUIRE_FALSE(skeleton.fromJson(
        R"({"format":"okinawa-skeleton","version":4294967297,"bones":[)"
        R"({"name":"a","parent":null,"translation":[0,0,0],)"
        R"("rotation":[0,0,0,1]}]})",
        &error));
    REQUIRE(mentions(error, "version"));
  }
  SECTION("a translation too large for a float") {
    REQUIRE_FALSE(skeleton.fromJson(
        R"({"format":"okinawa-skeleton","version":1,"bones":[)"
        R"({"name":"a","translation":[1e300,0,0],"rotation":[0,0,0,1]}]})",
        &error));
    REQUIRE(mentions(error, "translation"));
  }
  SECTION("a rotation too large for a float") {
    REQUIRE_FALSE(skeleton.fromJson(
        R"({"format":"okinawa-skeleton","version":1,"bones":[)"
        R"({"name":"a","translation":[0,0,0],"rotation":[0,0,-1e300,1]}]})",
        &error));
    REQUIRE(mentions(error, "rotation"));
  }
  SECTION("a scale too large for a float") {
    REQUIRE_FALSE(skeleton.fromJson(
        R"({"format":"okinawa-skeleton","version":1,"bones":[)"
        R"({"name":"a","translation":[0,0,0],"rotation":[0,0,0,1],)"
        R"("scale":[1,1e300,1]}]})",
        &error));
    REQUIRE(mentions(error, "scale"));
  }
  SECTION("a scale with a zero") {
    REQUIRE_FALSE(skeleton.fromJson(
        R"({"format":"okinawa-skeleton","version":1,"bones":[)"
        R"({"name":"a","translation":[0,0,0],"rotation":[0,0,0,1],)"
        R"("scale":[1,0,1]}]})",
        &error));
    REQUIRE(mentions(error, "scale"));
  }
  SECTION("a parent that comes later") {
    REQUIRE_FALSE(skeleton.fromJson(
        R"({"format":"okinawa-skeleton","version":1,"bones":[)"
        R"({"name":"a","parent":"b","translation":[0,0,0],)"
        R"("rotation":[0,0,0,1]},)"
        R"({"name":"b","parent":null,"translation":[0,0,0],)"
        R"("rotation":[0,0,0,1]}]})",
        &error));
    REQUIRE(mentions(error, "bone 0"));
    REQUIRE(mentions(error, "'b'"));
  }
  SECTION("a rotation with three numbers") {
    REQUIRE_FALSE(skeleton.fromJson(
        R"({"format":"okinawa-skeleton","version":1,"bones":[)"
        R"({"name":"a","translation":[0,0,0],"rotation":[0,0,0]}]})",
        &error));
    REQUIRE(mentions(error, "rotation"));
  }
  // Whatever failed, the skeleton is what it was.
  REQUIRE(skeleton.getBoneCount() == 2);
}

TEST_CASE("An empty skeleton is not saved", "[skeleton-json]") {
  std::filesystem::path file =
      std::filesystem::temp_directory_path() /
      ("okinawa-test-empty-" + std::to_string(getpid()) + ".skeleton.json");
  std::filesystem::remove(file);
  OkSkeleton  empty;
  std::string error;
  REQUIRE_FALSE(empty.save(file.string(), &error));
  REQUIRE(mentions(error, "Skeleton has no bones"));
  REQUIRE(mentions(error, file.string()));
  REQUIRE_FALSE(std::filesystem::exists(file));
}

TEST_CASE("save and load go through a file", "[skeleton-json]") {
  // One name per process, so two test runs never share the file.
  std::filesystem::path file =
      std::filesystem::temp_directory_path() /
      ("okinawa-test-" + std::to_string(getpid()) + ".skeleton.json");
  std::filesystem::remove(file);
  std::string error;
  REQUIRE(pelvisAndNeck().save(file.string(), &error));
  OkSkeleton back;
  REQUIRE(back.load(file.string(), &error));
  REQUIRE(back.getBoneCount() == 2);
  std::filesystem::remove(file);

  REQUIRE_FALSE(back.load(file.string(), &error));
  REQUIRE(mentions(error, file.string()));
}
