// src/okinawa/importers/gltf.hpp
#ifndef OK_GLTF_HPP
#define OK_GLTF_HPP

#include "../animation/skeleton.hpp"
#include "../item/item.hpp"
#include <string>
#include <vector>

/**
 * @brief glTF 2.0 import (.gltf with its buffers, or .glb): meshes,
 *        skins, and materials as base colour and base colour texture.
 *
 * A file becomes ONE item with a material range per primitive, the way
 * a mesh of several materials is one item everywhere else in the engine.
 * With a skin it is an OkSkinnedItem whose skeleton is the file's joints
 * (and their tip nodes), at rest in the bind pose the inverse bind
 * matrices describe, in the glTF scene's space: Y up, metres.
 *
 * What the file has and the engine does not draw -- animations, cameras,
 * lights, morph targets, PBR inputs other than base colour, double
 * sides, samplers, extensions -- is listed in `unsupported` instead of
 * being dropped without a word. A file that REQUIRES an extension the
 * engine does not read (meshopt or Draco compression, Basis textures) is
 * refused: its data cannot be read without it.
 *
 * Touches GL (buffers, textures): call it on the loop thread.
 */
class OkGltfImporter {
public:
  struct Result {
    /// The imported item, owned by the caller; an OkSkinnedItem when
    /// `skinned`. Null on failure.
    OkItem *item;
    bool    skinned;
    /// The pose the file's nodes stand in, as a pose of the item's
    /// skeleton. Empty without a skin. (The item itself starts at rest,
    /// in the bind pose.)
    OkPose nodePose;
    /// Primitives imported, one material range each.
    int primitiveCount;
    /// What was found and ignored, one line per kind.
    std::vector<std::string> unsupported;
    /// Why the import failed; empty on success.
    std::string error;

    Result();
  };

  OkGltfImporter() = delete;

  /** @brief Read a file into `out`; false with `out->error` on failure. */
  static bool importFile(const std::string &path, Result *out);

  /** @brief The sRGB curve: glTF colour factors are linear. */
  static float linearToSrgb(float linear);
};

#endif
