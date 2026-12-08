// src/okinawa/importers/gltf.hpp
#ifndef OK_GLTF_HPP
#define OK_GLTF_HPP

#include "../animation/clip.hpp"
#include "../animation/skeleton.hpp"
#include "../item/item.hpp"
#include <string>
#include <vector>

/**
 * @brief glTF 2.0 import (.gltf with its buffers, or .glb): meshes,
 *        skins, animations of the skin, and materials as base colour and
 *        base colour texture.
 *
 * A file becomes ONE item with a material range per primitive, the way
 * a mesh of several materials is one item everywhere else in the engine.
 * With a skin it is an OkSkinnedItem whose skeleton is the file's joints
 * (and their tip nodes), at rest in the bind pose the inverse bind
 * matrices describe, in the glTF scene's space: Y up, metres.
 *
 * Every animation of a skinned file comes back as an OkClip of the
 * item's skeleton (see Animation). What the file has and the engine does
 * not draw -- cameras, lights, morph targets, PBR inputs other than base colour, double
 * sides, samplers, extensions -- is listed in `unsupported` instead of
 * being dropped without a word. A file that REQUIRES an extension the
 * engine does not read (meshopt or Draco compression, Basis textures) is
 * refused: its data cannot be read without it.
 *
 * Touches GL (buffers, textures): call it on the loop thread.
 */
class OkGltfImporter {
public:
  /// The rate animations are resampled at unless the caller says.
  static const int DEFAULT_ANIMATION_FPS = 30;

  /**
   * @brief One of the file's animations, baked into a clip.
   *
   * The clip names every bone of the skeleton, in its order, and places
   * each of them in every frame (OkClip::hasTranslations): the file's
   * translation and rotation keys (LINEAR, STEP and CUBICSPLINE) are
   * evaluated over the node tree, nodes without keys standing where
   * the file puts them, and every bone read back the way `nodePose` is.
   * So a clip moves the feet of a rig that hangs them from the root, and
   * keys on a node above the skeleton (an armature) move its root.
   * Scale and morph weight keys are not read; keys on nodes that are
   * not bones nor above one are not either (both are listed in
   * `unsupported`).
   *
   * Frames span the animation from its first key to its last, both
   * included, at the rate asked or a little over it: adjusted so that a
   * whole number of frames lasts exactly as long as the animation. The
   * clip does not loop (getLoop() is false): an exported cycle ends on
   * the pose it starts with, so play it with OkClip::sampleFor(...,
   * loop = true, ...) or OkAnimator, which wrap over getDuration().
   */
  struct Animation {
    /// The animation's name without the armature prefix exporters add
    /// ("CharacterArmature|Idle" is "Idle"); "animation N" when unnamed.
    /// When two would share a name the later keeps its full one.
    std::string name;
    /// The name as the file writes it.
    std::string sourceName;
    OkClip      clip;
  };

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
    /// The file's animations, in the file's order; empty without a skin.
    std::vector<Animation> animations;
    /// What was found and ignored, one line per kind.
    std::vector<std::string> unsupported;
    /// Why the import failed; empty on success.
    std::string error;

    Result();
    /** @brief The animation with this name or source name, or -1. */
    int findAnimation(const std::string &name) const;
  };

  OkGltfImporter() = delete;

  /** @brief Read a file into `out`; false with `out->error` on failure. */
  static bool importFile(const std::string &path, Result *out);
  /**
   * @brief importFile, with the animations resampled at about
   *        `animationFps` frames a second (DEFAULT_ANIMATION_FPS when it
   *        is not a positive finite rate).
   */
  static bool importFile(const std::string &path, Result *out,
                         float animationFps);

  /** @brief The sRGB curve: glTF colour factors are linear. */
  static float linearToSrgb(float linear);
};

#endif
