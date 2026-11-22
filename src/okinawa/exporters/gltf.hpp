// src/okinawa/exporters/gltf.hpp
#ifndef OK_GLTF_EXPORTER_HPP
#define OK_GLTF_EXPORTER_HPP

#include "../animation/skeleton.hpp"
#include <array>
#include <glm/ext/matrix_float4x4.hpp>
#include <map>
#include <string>
#include <vector>

/**
 * @brief glTF 2.0 export as one .glb: meshes, an optional skin and
 *        materials as a base colour.
 *
 * The model is one mesh node with a primitive per material; with a
 * skeleton, one node per bone (parents first, at their rest transforms)
 * and a skin over all of them, the mesh bound where the inverse bind
 * matrices say (by default the skeleton's rest pose). What
 * OkGltfImporter reads back is the same: vertices, normals, joints,
 * weights, bones and colours (within 1/255: colours are written linear
 * and read back in sRGB).
 *
 * Builds bytes only, no GL: safe from a job.
 */
class OkGltfExporter {
public:
  struct Primitive {
    /// x, y, z per vertex.
    std::vector<float> positions;
    /// x, y, z per vertex, finite and not zero (written unit length);
    /// empty writes none.
    std::vector<float> normals;
    /// Three per triangle, counted from this primitive's first vertex.
    std::vector<unsigned int> indices;
    /// Four bone indices and four weights per vertex; both empty for a
    /// model without a skeleton. Weights are finite, not negative and not
    /// all 0; each vertex's are written normalised to add up to 1.
    std::vector<float> joints;
    std::vector<float> weights;
    /// sRGB red, green, blue and an alpha (coverage), 0..1; an alpha
    /// below 1 is written with alphaMode BLEND.
    std::array<float, 4> baseColor;
    std::string          materialName;

    Primitive();
  };

  struct Model {
    std::string            name;
    std::vector<Primitive> primitives;
    /// No bones: a plain mesh.
    OkSkeleton skeleton;
    /// One per bone; empty takes the inverse of each bone's world
    /// transform at the skeleton's rest pose.
    std::vector<glm::mat4> inverseBind;
    /// The file's asset.generator; empty writes "okinawa OkGltfExporter".
    /// A tool that must know its own files again later can name itself.
    std::string generator;
    /// Written as asset.extras, name to text, when not empty: what the
    /// tool that wrote the file wants to read back from it (where it came
    /// from), which other tools pass over.
    std::map<std::string, std::string> extras;
  };

  OkGltfExporter() = delete;

  /**
   * @brief The model as .glb bytes; false with `error` naming the fault
   *        (the primitive and vertex, for a value that is not finite, a
   *        normal with no length or one past what a float holds, weights
   *        that are negative, all 0 or add up past what a float holds;
   *        inverse bind matrices with no skeleton).
   */
  static bool toGlb(const Model &model, std::vector<unsigned char> *bytes,
                    std::string *error);
  /** @brief toGlb written to `path`. */
  static bool writeGlb(const Model &model, const std::string &path,
                       std::string *error);

  /** @brief The inverse of the sRGB curve: glTF colour factors are linear. */
  static float srgbToLinear(float srgb);
};

#endif
