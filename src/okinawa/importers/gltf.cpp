// src/okinawa/importers/gltf.cpp
#include "gltf.hpp"

#include "../handlers/textures.hpp"
#include "../item/material.hpp"
#include "../item/skinned_item.hpp"
#include "../utils/logger.hpp"

#include <algorithm>
#include <array>
#include <cgltf.h>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/quaternion.hpp>
#include <glm/gtc/type_ptr.hpp>
#include <iomanip>
#include <iterator>
#include <map>
#include <set>
#include <sstream>
#include <stb_image.h>
#include <string>
#include <vector>

namespace {

  // Two inverse bind matrices this close (relative to the size of their
  // entries) describe the same bind pose: exporters write them as floats.
  const float BIND_TOLERANCE = 1e-4f;
  const int   INFLUENCES     = 4;
  const int   IMAGE_CHANNELS = 4;

  std::string resultText(cgltf_result result) {
    switch (result) {
    case cgltf_result_data_too_short:
      return "the data is shorter than it says";
    case cgltf_result_unknown_format:
      return "not a glTF file";
    case cgltf_result_invalid_json:
      return "invalid JSON";
    case cgltf_result_invalid_gltf:
      return "invalid glTF";
    case cgltf_result_file_not_found:
      return "file not found";
    case cgltf_result_io_error:
      return "read error";
    case cgltf_result_out_of_memory:
      return "out of memory";
    case cgltf_result_legacy_gltf:
      return "glTF 1.0 is not supported";
    default:
      return "error " + std::to_string(static_cast<int>(result));
    }
  }

  /** @brief A node's transform in the scene, through all its parents. */
  glm::mat4 nodeWorld(const cgltf_node *node) {
    std::array<float, 16> m;
    cgltf_node_transform_world(node, m.data());
    return glm::make_mat4(m.data());
  }

  /** @brief An accessor's values as floats, `components` per element. */
  bool readFloats(const cgltf_accessor *accessor, size_t components,
                  std::vector<float> *out) {
    if (accessor == nullptr ||
        cgltf_num_components(accessor->type) != components ||
        accessor->count == 0) {
      return false;
    }
    out->assign(accessor->count * components, 0.0f);
    return cgltf_accessor_unpack_floats(accessor, out->data(), out->size()) ==
           out->size();
  }

  bool sameMatrix(const glm::mat4 &a, const glm::mat4 &b) {
    for (int c = 0; c < 4; c++) {
      for (int r = 0; r < 4; r++) {
        float size = std::max(1.0f, std::fabs(a[c][r]));
        if (std::fabs(a[c][r] - b[c][r]) > BIND_TOLERANCE * size) {
          return false;
        }
      }
    }
    return true;
  }

  /**
   * @brief A file's path as the texture cache knows it: one spelling for
   *        every way of writing it (relative, absolute, through links).
   */
  std::string canonicalName(const std::filesystem::path &file) {
    std::error_code       err;
    std::filesystem::path full = std::filesystem::weakly_canonical(file, err);
    if (err) {
      full = std::filesystem::absolute(file, err);
      if (err) {
        full = file;
      }
    }
    return full.string();
  }

  /**
   * @brief When a file was last written and how big it is, as text; what
   *        tells a file exported again from the one cached before.
   */
  std::string fileStamp(const std::filesystem::path &file) {
    std::error_code                 err;
    std::filesystem::file_time_type when =
        std::filesystem::last_write_time(file, err);
    long long ticks = 0;
    if (!err) {
      ticks = static_cast<long long>(when.time_since_epoch().count());
    }
    std::uintmax_t size = std::filesystem::file_size(file, err);
    if (err) {
      size = 0;
    }
    return std::to_string(ticks) + ":" + std::to_string(size);
  }

  /** @brief FNV-1a over bytes, as hex: the image's own fingerprint. */
  std::string fingerprint(const unsigned char *bytes, size_t size) {
    unsigned long long hash = 14695981039346656037ULL;
    for (size_t i = 0; i < size; i++) {
      hash ^= static_cast<unsigned long long>(bytes[i]);
      hash *= 1099511628211ULL;
    }
    std::ostringstream text;
    text << std::hex << std::setw(16) << std::setfill('0') << hash;
    return text.str();
  }

  /**
   * @brief Whether the importer reads what a glTF extension adds.
   *        Quantized attributes are read like any other: cgltf unpacks
   *        them.
   */
  bool isHandledExtension(const std::string &extension) {
    return extension == "KHR_mesh_quantization";
  }

  /**
   * @brief Whether a glTF extension changes what the buffers or images
   *        hold (compressed geometry, other image formats). Read without
   *        it, such a file comes in wrong or empty, so a file that
   *        requires one is refused; any other required extension
   *        (texture transforms, materials, lights) only changes how the
   *        data is drawn, and the file is imported without it.
   */
  bool isDataExtension(const std::string &extension) {
    if (extension == "EXT_meshopt_compression" ||
        extension == "KHR_draco_mesh_compression" ||
        extension == "KHR_texture_basisu" || extension == "EXT_texture_webp" ||
        extension == "EXT_texture_avif") {
      return true;
    }
    std::string suffix = "_compression";
    return extension.size() > suffix.size() &&
           extension.compare(extension.size() - suffix.size(), suffix.size(),
                             suffix) == 0;
  }

  /** @brief One bone's share of a vertex, before the four are chosen. */
  struct Influence {
    int   bone;
    float weight;
  };

  std::string nameOr(const char *name, const std::string &fallback) {
    if (name != nullptr && name[0] != '\0') {
      return std::string(name);
    }
    return fallback;
  }

  /**
   * @brief One import: the file's data in, one item out.
   *
   * A class rather than a function because the steps share what they
   * learn: which nodes are bones, where each bone stood at bind time,
   * which textures were made for this file.
   */
  class GltfBuilder {
  public:
    GltfBuilder(const cgltf_data *source, const std::string &file,
                OkGltfImporter::Result *result, float animationFps);
    bool run();

  private:
    void        note(const std::string &text);
    void        noteFileFeatures();
    void        noteMaterialFeatures();
    void        collectSceneNodes(std::vector<const cgltf_node *> *nodes) const;
    static void collectBelow(const cgltf_node                *node,
                             std::vector<const cgltf_node *> *nodes);
    void        gatherJoints(const std::vector<const cgltf_node *> &nodes);
    static const cgltf_node *rootJointOf(const cgltf_skin *skin, size_t *index);
    bool                     buildSkeleton();
    bool                     visit(const cgltf_node *node, int parentBone);
    int addBoneFor(const cgltf_node *node, int parentBone, bool isJoint);
    int boneAbove(const cgltf_node *node) const;
    std::string uniqueName(const cgltf_node *node) const;
    std::string imagePath(const cgltf_image *image);
    std::string cacheImage(const std::string &name, const unsigned char *bytes,
                           size_t size);
    std::string texturePathFor(const cgltf_material *material);
    OkMaterial  materialFor(const cgltf_material *source);
    void addPrimitive(const cgltf_node *node, const cgltf_primitive *primitive,
                      size_t index);
    void readInfluences(const cgltf_skin                          *skin,
                        const std::vector<const cgltf_accessor *> &jointSets,
                        const std::vector<const cgltf_accessor *> &weightSets,
                        size_t count, const std::string &where,
                        std::vector<float> *jointData,
                        std::vector<float> *weightData);
    void releaseOwnTextures();
    void readAnimations();
    bool bakeAnimation(const cgltf_animation              &animation,
                       const std::set<const cgltf_node *> &moving,
                       OkClip                             *clip);

    const cgltf_data       *data;
    float                   fps;
    std::string             path;
    std::filesystem::path   folder;
    OkGltfImporter::Result *out;

    // Every joint of the skins kept, in the order first seen, and its
    // inverse bind matrix.
    std::vector<const cgltf_node *>         jointOrder;
    std::map<const cgltf_node *, glm::mat4> jointBind;
    std::set<const cgltf_skin *>            rejectedSkins;
    // Where each skin's vertex space (its bind shape) stands in the
    // scene: nodeWorld(root joint) * IBM(root joint). See gatherJoints.
    std::map<const cgltf_skin *, glm::mat4> skinToScene;

    // The bones: which node each is, where it stood at bind time, and
    // the inverse of that.
    std::map<const cgltf_node *, int> boneOf;
    std::vector<const cgltf_node *>   boneNodes;
    std::vector<glm::mat4>            bindWorld;
    std::vector<glm::mat4>            inverseBind;
    bool                              tooManyBones;

    // Textures this import put in the texture cache, to hand back once
    // the item holds its own references.
    std::map<const cgltf_image *, std::string> imagePaths;
    std::vector<std::string>                   ownTextures;

    OkSkeleton     skeleton;
    OkItem        *item;
    OkSkinnedItem *skinnedItem;
  };

  GltfBuilder::GltfBuilder(const cgltf_data *source, const std::string &file,
                           OkGltfImporter::Result *result, float animationFps) {
    data         = source;
    fps          = animationFps;
    path         = file;
    folder       = std::filesystem::path(file).parent_path();
    out          = result;
    tooManyBones = false;
    item         = nullptr;
    skinnedItem  = nullptr;
  }

  void GltfBuilder::note(const std::string &text) {
    if (std::find(out->unsupported.begin(), out->unsupported.end(), text) ==
        out->unsupported.end()) {
      out->unsupported.push_back(text);
    }
  }

  /**
   * @brief The file-wide things an item has no place for.
   *
   * Extensions the file requires were refused before (importFile); the
   * ones it only uses are listed, whatever part of them was read.
   */
  void GltfBuilder::noteFileFeatures() {
    if (data->cameras_count > 0) {
      note(std::to_string(data->cameras_count) + " camera(s) ignored");
    }
    if (data->lights_count > 0) {
      note(std::to_string(data->lights_count) + " light(s) ignored");
    }
    if (data->scenes_count > 1) {
      note("only the default scene is imported (the file has " +
           std::to_string(data->scenes_count) + ")");
    }
    // Required ones that reach here change only how the file is drawn
    // (the others were refused before the buffers were read).
    std::set<std::string> required;
    for (size_t i = 0; i < data->extensions_required_count; i++) {
      std::string extension = data->extensions_required[i];
      required.insert(extension);
      if (!isHandledExtension(extension)) {
        note("required extension '" + extension +
             "' is not supported: drawn without it");
      }
    }
    for (size_t i = 0; i < data->extensions_used_count; i++) {
      std::string extension = data->extensions_used[i];
      if (!isHandledExtension(extension) && required.count(extension) == 0) {
        note("extension '" + extension + "' ignored");
      }
    }
    // The engine samples every texture with linear filtering, mipmaps
    // and repeat; a sampler that asks for anything else is not obeyed.
    int differentSamplers = 0;
    for (size_t i = 0; i < data->textures_count; i++) {
      const cgltf_sampler *sampler = data->textures[i].sampler;
      if (sampler == nullptr) {
        continue;
      }
      bool magnifies = sampler->mag_filter == cgltf_filter_type_undefined ||
                       sampler->mag_filter == cgltf_filter_type_linear;
      bool minifies =
          sampler->min_filter == cgltf_filter_type_undefined ||
          sampler->min_filter == cgltf_filter_type_linear_mipmap_linear;
      bool repeats = sampler->wrap_s == cgltf_wrap_mode_repeat &&
                     sampler->wrap_t == cgltf_wrap_mode_repeat;
      if (!magnifies || !minifies || !repeats) {
        differentSamplers++;
      }
    }
    if (differentSamplers > 0) {
      note("sampler settings (filters, wrapping) ignored on " +
           std::to_string(differentSamplers) +
           " texture(s): drawn linear, mipmapped and repeating");
    }
  }

  /**
   * @brief The material inputs beyond base colour, one line per kind
   *        with how many materials use it.
   */
  void GltfBuilder::noteMaterialFeatures() {
    std::map<std::string, int> uses;
    int                        doubleSided = 0;
    for (size_t i = 0; i < data->materials_count; i++) {
      const cgltf_material &m = data->materials[i];
      if (m.double_sided) {
        doubleSided++;
      }
      if (m.has_pbr_metallic_roughness) {
        const cgltf_pbr_metallic_roughness &pbr = m.pbr_metallic_roughness;
        // Fully rough with no texture, metallic either at glTF's default
        // (1) or off (0, what OkGltfExporter writes), is a plain colour:
        // what the engine draws, so nothing is lost.
        bool plain =
            pbr.roughness_factor == 1.0f &&
            (pbr.metallic_factor == 1.0f || pbr.metallic_factor == 0.0f) &&
            pbr.metallic_roughness_texture.texture == nullptr;
        if (!plain) {
          uses["metallic and roughness"]++;
        }
      }
      if (m.normal_texture.texture != nullptr) {
        uses["normal textures"]++;
      }
      if (m.occlusion_texture.texture != nullptr) {
        uses["occlusion textures"]++;
      }
      if (m.emissive_texture.texture != nullptr ||
          m.emissive_factor[0] > 0.0f || m.emissive_factor[1] > 0.0f ||
          m.emissive_factor[2] > 0.0f || m.has_emissive_strength) {
        uses["emission"]++;
      }
      if (m.has_pbr_specular_glossiness) {
        uses["specular-glossiness"]++;
      }
      if (m.has_clearcoat) {
        uses["clearcoat"]++;
      }
      if (m.has_transmission || m.has_diffuse_transmission) {
        uses["transmission"]++;
      }
      if (m.has_volume) {
        uses["volume"]++;
      }
      if (m.has_sheen) {
        uses["sheen"]++;
      }
      if (m.has_specular || m.has_ior) {
        uses["specular and index of refraction"]++;
      }
      if (m.has_iridescence) {
        uses["iridescence"]++;
      }
      if (m.has_anisotropy) {
        uses["anisotropy"]++;
      }
      if (m.has_dispersion) {
        uses["dispersion"]++;
      }
      if (m.unlit) {
        uses["unlit shading"]++;
      }
    }
    for (std::map<std::string, int>::const_iterator it = uses.begin();
         it != uses.end(); ++it) {
      note(it->first + " ignored on " + std::to_string(it->second) +
           " material(s)");
    }
    if (doubleSided > 0) {
      note("double-sided ignored on " + std::to_string(doubleSided) +
           " material(s): the world pass culls back faces (previews and the "
           "pixel pass draw both sides)");
    }
  }

  void GltfBuilder::collectBelow(const cgltf_node                *node,
                                 std::vector<const cgltf_node *> *nodes) {
    nodes->push_back(node);
    for (size_t c = 0; c < node->children_count; c++) {
      collectBelow(node->children[c], nodes);
    }
  }

  void
  GltfBuilder::collectSceneNodes(std::vector<const cgltf_node *> *nodes) const {
    const cgltf_scene *scene = data->scene;
    if (scene == nullptr && data->scenes_count > 0) {
      scene = &data->scenes[0];
    }
    if (scene != nullptr) {
      for (size_t i = 0; i < scene->nodes_count; i++) {
        collectBelow(scene->nodes[i], nodes);
      }
      return;
    }
    // No scene at all: every tree of nodes is drawn.
    for (size_t i = 0; i < data->nodes_count; i++) {
      if (data->nodes[i].parent == nullptr) {
        collectBelow(&data->nodes[i], nodes);
      }
    }
  }

  /**
   * @brief The joint a skin hangs from: its `skeleton` node when that is
   *        one of its joints, otherwise the first joint with no joint of
   *        the same skin above it. Null for a skin without joints.
   */
  const cgltf_node *GltfBuilder::rootJointOf(const cgltf_skin *skin,
                                             size_t           *index) {
    std::set<const cgltf_node *> joints;
    for (size_t k = 0; k < skin->joints_count; k++) {
      joints.insert(skin->joints[k]);
    }
    for (size_t k = 0; k < skin->joints_count; k++) {
      if (skin->skeleton != nullptr && skin->joints[k] == skin->skeleton) {
        *index = k;
        return skin->joints[k];
      }
    }
    for (size_t k = 0; k < skin->joints_count; k++) {
      bool topmost = true;
      for (const cgltf_node *up         = skin->joints[k]->parent;
           up != nullptr && topmost; up = up->parent) {
        if (joints.count(up) > 0) {
          topmost = false;
        }
      }
      if (topmost) {
        *index = k;
        return skin->joints[k];
      }
    }
    return nullptr;
  }

  /**
   * @brief Collect the joints of every skin a scene mesh uses, with their
   *        inverse bind matrices taken to scene space.
   *
   * A skin's inverse bind matrices lead from the space its meshes'
   * vertices are written in (their bind shape) to each joint, and
   * exporters do not agree on that space: some write the vertices in
   * the scene, others in the mesh node's own space (the Quaternius
   * stand-in: Z up, a hundredth of a metre, so that nodeWorld(Root) *
   * IBM(Root) is the mesh node's -90 degrees about X and scale 100).
   *
   * ASSUMPTION: the skin's root joint stands at its bind pose in the node
   * tree. Then toScene = nodeWorld(root) * IBM(root) is where the bind
   * shape stands in the scene; every inverse bind becomes
   * IBM * inverse(toScene) (scene to joint) and the skin's vertices are
   * carried into the scene by toScene (addPrimitive). A file whose root
   * joint is posed away from its bind comes in moved by that pose.
   *
   * Skins over the same joints are one skeleton: a model split into
   * parts (body, head, legs, feet) often carries a skin per part, all
   * naming the same bones. A joint seen in two skins must have the same
   * scene-space inverse bind matrix in both; a skin that disagrees cannot
   * share the skeleton, and its meshes are skipped.
   */
  void GltfBuilder::gatherJoints(const std::vector<const cgltf_node *> &nodes) {
    std::set<const cgltf_skin *> seen;
    for (size_t i = 0; i < nodes.size(); i++) {
      const cgltf_skin *skin = nodes[i]->skin;
      if (nodes[i]->mesh == nullptr || skin == nullptr ||
          seen.count(skin) > 0) {
        continue;
      }
      seen.insert(skin);
      std::string name = "skin " + std::to_string(cgltf_skin_index(data, skin));
      std::vector<float> binds;
      bool               hasBinds = skin->inverse_bind_matrices != nullptr;
      if (hasBinds && (!readFloats(skin->inverse_bind_matrices, 16, &binds) ||
                       binds.size() != skin->joints_count * 16)) {
        note(name + ": its inverse bind matrices cannot be read, its "
                    "meshes are skipped");
        rejectedSkins.insert(skin);
        continue;
      }
      size_t            rootIndex = 0;
      const cgltf_node *root      = rootJointOf(skin, &rootIndex);
      if (root == nullptr) {
        note(name + ": no joints, its meshes are skipped");
        rejectedSkins.insert(skin);
        continue;
      }
      glm::mat4 rootInverseBind = hasBinds
                                      ? glm::make_mat4(&binds[rootIndex * 16])
                                      : glm::mat4(1.0f);  // glTF's default
      glm::mat4 toScene         = nodeWorld(root) * rootInverseBind;
      glm::mat4 fromScene       = glm::inverse(toScene);
      std::vector<glm::mat4> sceneBinds;
      for (size_t k = 0; k < skin->joints_count; k++) {
        glm::mat4 local =
            hasBinds ? glm::make_mat4(&binds[k * 16]) : glm::mat4(1.0f);
        sceneBinds.push_back(local * fromScene);
      }
      std::string conflict;
      for (size_t k = 0; k < skin->joints_count && conflict.empty(); k++) {
        std::map<const cgltf_node *, glm::mat4>::const_iterator known =
            jointBind.find(skin->joints[k]);
        if (known != jointBind.end() &&
            !sameMatrix(known->second, sceneBinds[k])) {
          conflict = nameOr(skin->joints[k]->name, "?");
        }
      }
      if (!conflict.empty()) {
        std::string text = name;
        text +=
            " disagrees with an earlier skin about the bind pose of joint '";
        text += conflict;
        text += "': its meshes are skipped";
        note(text);
        rejectedSkins.insert(skin);
        continue;
      }
      skinToScene[skin] = toScene;
      for (size_t k = 0; k < skin->joints_count; k++) {
        if (jointBind.find(skin->joints[k]) == jointBind.end()) {
          jointBind[skin->joints[k]] = sceneBinds[k];
          jointOrder.push_back(skin->joints[k]);
        }
      }
    }
  }

  /**
   * @brief The skeleton: every joint, and every tip node under one, in
   *        node-tree order so parents come first.
   *
   * A bone's rest transform is its BIND transform (from the inverse bind
   * matrices), relative to its parent bone. Root bones take their whole
   * bind transform, so whatever stood above the first joint -- an
   * armature turned or scaled -- is inside them, and the skeleton's
   * world is the scene's.
   */
  bool GltfBuilder::buildSkeleton() {
    for (size_t i = 0; i < data->nodes_count; i++) {
      const cgltf_node *node = &data->nodes[i];
      if (node->parent == nullptr && !visit(node, -1)) {
        break;
      }
    }
    int limit = OkSkinnedItem::MAX_BONES;
    if (tooManyBones) {
      out->error = "'" + path + "': the skeleton has more than " +
                   std::to_string(limit) + " bones, more than the engine draws";
      return false;
    }
    if (!out->error.empty()) {
      return false;
    }
    for (size_t j = 0; j < jointOrder.size(); j++) {
      if (boneOf.find(jointOrder[j]) == boneOf.end()) {
        out->error = "'" + path + "': joint '" +
                     nameOr(jointOrder[j]->name, "?") +
                     "' is not in the node tree";
        return false;
      }
    }
    // The pose the nodes themselves stand in, as local transforms of the
    // same bones.
    out->nodePose.translations.clear();
    out->nodePose.rotations.clear();
    for (size_t b = 0; b < boneNodes.size(); b++) {
      int       parent = skeleton.getBone(static_cast<int>(b)).parent;
      glm::mat4 local  = nodeWorld(boneNodes[b]);
      if (parent >= 0) {
        local =
            glm::inverse(nodeWorld(boneNodes[static_cast<size_t>(parent)])) *
            local;
      }
      glm::vec3 t(0.0f);
      glm::quat r = OkSkeleton::makeQuat(0.0f, 0.0f, 0.0f, 1.0f);
      glm::vec3 s(1.0f);
      OkSkeleton::decompose(local, &t, &r, &s);
      out->nodePose.translations.push_back(t);
      out->nodePose.rotations.push_back(r);
    }
    return true;
  }

  bool GltfBuilder::visit(const cgltf_node *node, int parentBone) {
    bool isJoint = jointBind.find(node) != jointBind.end();
    // A tip: nothing but an end point under a joint (Head_end), which
    // gives the last bone of a chain its direction. A camera or a light
    // hung from a joint is something else, not the end of the chain.
    bool isTip = !isJoint && parentBone >= 0 && node->mesh == nullptr &&
                 node->camera == nullptr && node->light == nullptr &&
                 node->children_count == 0 && node->parent != nullptr &&
                 jointBind.find(node->parent) != jointBind.end();
    int  here  = parentBone;
    if (isJoint || isTip) {
      here = addBoneFor(node, parentBone, isJoint);
      if (here < 0) {
        return false;
      }
    }
    for (size_t c = 0; c < node->children_count; c++) {
      if (!visit(node->children[c], here)) {
        return false;
      }
    }
    return true;
  }

  int GltfBuilder::addBoneFor(const cgltf_node *node, int parentBone,
                              bool isJoint) {
    int limit = OkSkinnedItem::MAX_BONES;
    if (static_cast<int>(boneNodes.size()) >= limit) {
      tooManyBones = true;
      return -1;
    }
    glm::mat4 bind(1.0f);
    if (isJoint) {
      bind = glm::inverse(jointBind.find(node)->second);
    } else {
      // Where the tip stands from its joint in the node tree, carried
      // onto the joint's bind transform.
      size_t up = static_cast<size_t>(parentBone);
      bind      = bindWorld[up] * glm::inverse(nodeWorld(boneNodes[up])) *
                  nodeWorld(node);
    }
    glm::mat4 local = bind;
    if (parentBone >= 0) {
      local = glm::inverse(bindWorld[static_cast<size_t>(parentBone)]) * bind;
    }
    glm::vec3 t(0.0f);
    glm::quat r = OkSkeleton::makeQuat(0.0f, 0.0f, 0.0f, 1.0f);
    glm::vec3 s(1.0f);
    OkSkeleton::decompose(local, &t, &r, &s);
    std::string name  = uniqueName(node);
    int         index = skeleton.addBone(name, parentBone, t, r, s);
    if (index < 0) {
      out->error = "'" + path + "': bone '" + name + "' could not be added";
      return -1;
    }
    boneOf[node] = index;
    boneNodes.push_back(node);
    bindWorld.push_back(bind);
    inverseBind.push_back(isJoint ? jointBind.find(node)->second
                                  : glm::inverse(bind));
    return index;
  }

  int GltfBuilder::boneAbove(const cgltf_node *node) const {
    for (const cgltf_node *at = node; at != nullptr; at = at->parent) {
      std::map<const cgltf_node *, int>::const_iterator found = boneOf.find(at);
      if (found != boneOf.end()) {
        return found->second;
      }
    }
    return -1;
  }

  std::string GltfBuilder::uniqueName(const cgltf_node *node) const {
    std::string index = std::to_string(cgltf_node_index(data, node));
    std::string base  = nameOr(node->name, "node" + index);
    if (skeleton.findBone(base) < 0) {
      return base;
    }
    return base + "#" + index;
  }

  /**
   * @brief The texture-cache name an image is drawn from, loading it the
   *        first time; empty when it cannot be had.
   *
   * Every image -- inside the buffer (every .glb image) or a file beside
   * a .gltf -- is decoded here and put in the cache with one reference
   * that this import hands back once the item holds its own. Its name is
   * the file's canonical path, which one spelling of the path shares
   * with every other, then the image's place in it, then a stamp of what
   * it held: the file's write time and size and the image bytes' own
   * fingerprint. A file exported again under the same name is read
   * again, rather than drawn with the pixels cached from the first time;
   * an item imported earlier keeps the image it was imported with.
   */
  std::string GltfBuilder::imagePath(const cgltf_image *image) {
    std::map<const cgltf_image *, std::string>::const_iterator known =
        imagePaths.find(image);
    if (known != imagePaths.end()) {
      return known->second;
    }
    std::string index = std::to_string(cgltf_image_index(data, image));
    std::string found;
    if (image->buffer_view != nullptr) {
      const unsigned char *bytes = cgltf_buffer_view_data(image->buffer_view);
      if (bytes == nullptr) {
        note("image " + index + " has no data, drawn without it");
      } else {
        size_t      size = image->buffer_view->size;
        std::string name = canonicalName(path) + "#image" + index + "@" +
                           fileStamp(path) + ":" + fingerprint(bytes, size);
        found            = cacheImage(name, bytes, size);
        if (found.empty()) {
          note("image " + index + " could not be decoded, drawn without it");
        }
      }
    } else if (image->uri != nullptr) {
      std::string uri = image->uri;
      if (uri.compare(0, 5, "data:") == 0) {
        note("images embedded as data URIs are not supported: use .glb or "
             "an image file");
      } else {
        // A file URI names a path on this machine; anything else is a
        // path relative to the .gltf, or an absolute one.
        std::string written = uri;
        // file:///path and file://localhost/path both name /path.
        if (written.compare(0, 16, "file://localhost") == 0) {
          written = written.substr(16);
        } else if (written.compare(0, 7, "file://") == 0) {
          written = written.substr(7);
        }
        std::vector<char> decoded(written.begin(), written.end());
        decoded.push_back('\0');
        cgltf_decode_uri(decoded.data());
        std::filesystem::path file(std::string(decoded.data()));
        if (file.is_relative()) {
          file = folder / file;
        }
        std::error_code err;
        if (!std::filesystem::is_regular_file(file, err)) {
          note("image '" + uri + "' not found (looked for '" + file.string() +
               "')");
        } else {
          std::vector<unsigned char> bytes;
          std::ifstream in(file.string().c_str(), std::ios::binary);
          bytes.assign(std::istreambuf_iterator<char>(in),
                       std::istreambuf_iterator<char>());
          std::string name = canonicalName(file) + "@" + fileStamp(file) + ":" +
                             fingerprint(bytes.data(), bytes.size());
          found            = cacheImage(name, bytes.data(), bytes.size());
          if (found.empty()) {
            note("image '" + uri + "' could not be decoded, drawn without it");
          }
        }
      }
    }
    imagePaths[image] = found;
    return found;
  }

  /**
   * @brief Put an encoded image (PNG, JPEG, ...) in the texture cache
   *        under `name`, decoding it unless it is there already; the
   *        reference taken is this import's. Empty when it cannot be
   *        decoded.
   */
  std::string GltfBuilder::cacheImage(const std::string   &name,
                                      const unsigned char *bytes, size_t size) {
    OkTextureHandler *textures = OkTextureHandler::getInstance();
    if (textures->getTexture(name) != nullptr) {
      ownTextures.push_back(name);
      return name;
    }
    if (bytes == nullptr || size == 0) {
      return "";
    }
    // Bottom row first, like every texture the engine loads.
    stbi_set_flip_vertically_on_load(1);
    int            width    = 0;
    int            height   = 0;
    int            channels = 0;
    unsigned char *pixels =
        stbi_load_from_memory(bytes, static_cast<int>(size), &width, &height,
                              &channels, IMAGE_CHANNELS);
    if (pixels == nullptr) {
      return "";
    }
    OkTexture *texture = textures->createTextureFromRawData(
        name, pixels, width, height, IMAGE_CHANNELS);
    stbi_image_free(pixels);
    if (texture == nullptr) {
      return "";
    }
    ownTextures.push_back(name);
    return name;
  }

  std::string GltfBuilder::texturePathFor(const cgltf_material *material) {
    if (material == nullptr || !material->has_pbr_metallic_roughness) {
      return "";
    }
    const cgltf_texture_view &view =
        material->pbr_metallic_roughness.base_color_texture;
    if (view.texture == nullptr) {
      return "";
    }
    if (view.texcoord != 0) {
      note("base colour textures on a second texture coordinate set are "
           "drawn with the first");
    }
    if (view.has_transform) {
      note("texture transforms (KHR_texture_transform) ignored");
    }
    if (view.texture->image == nullptr) {
      note("textures without a PNG or JPEG image (basisu, webp) are not "
           "supported");
      return "";
    }
    return imagePath(view.texture->image);
  }

  // Base colour and alpha mode only. `doubleSided` and the texture's
  // sampler (filters, wrapping) are not obeyed, and listed when the file
  // asks for them (noteMaterialFeatures, noteFileFeatures). The world
  // pass culls back faces (every mesh is single-sided there), but
  // previews and the pixel pass cull nothing, which is where imported
  // models are drawn; and the pixel pass samples the base mip level with
  // the texture's own filter, so a sampler in the file would change
  // nothing a sprite shows.
  OkMaterial GltfBuilder::materialFor(const cgltf_material *source) {
    OkMaterial material;
    if (source == nullptr) {
      return material;  // glTF's default material: white, opaque
    }
    if (source->has_pbr_metallic_roughness) {
      const cgltf_float *factor =
          source->pbr_metallic_roughness.base_color_factor;
      material.tint[0] = OkGltfImporter::linearToSrgb(factor[0]);
      material.tint[1] = OkGltfImporter::linearToSrgb(factor[1]);
      material.tint[2] = OkGltfImporter::linearToSrgb(factor[2]);
      material.tint[3] = factor[3];  // alpha is coverage, never encoded
    }
    if (source->alpha_mode == cgltf_alpha_mode_mask) {
      material.blend = OK_BLEND_CUTOUT;
      if (std::fabs(source->alpha_cutoff - 0.5f) > 1e-4f) {
        note("alpha cutoffs other than 0.5 are drawn at 0.5");
      }
    } else if (source->alpha_mode == cgltf_alpha_mode_blend) {
      material.blend = OK_BLEND_ALPHA;
    }
    return material;
  }

  void GltfBuilder::addPrimitive(const cgltf_node      *node,
                                 const cgltf_primitive *primitive,
                                 size_t                 index) {
    std::string meshIndex = std::to_string(cgltf_mesh_index(data, node->mesh));
    std::string where     = "mesh '" +
                            nameOr(node->mesh->name, "mesh" + meshIndex) +
                            "' primitive " + std::to_string(index);
    bool        isList    = primitive->type == cgltf_primitive_type_triangles;
    bool isStrip = primitive->type == cgltf_primitive_type_triangle_strip;
    bool isFan   = primitive->type == cgltf_primitive_type_triangle_fan;
    if (!isList && !isStrip && !isFan) {
      note(where + ": points and lines are not drawn (only triangle lists, "
                   "strips and fans are), skipped");
      return;
    }
    if (primitive->has_draco_mesh_compression) {
      note(where + ": Draco compression is not supported, skipped");
      return;
    }
    if (primitive->targets_count > 0) {
      note("morph targets ignored");
    }
    const cgltf_accessor *positions = nullptr;
    const cgltf_accessor *normals   = nullptr;
    const cgltf_accessor *uvs       = nullptr;
    // JOINTS_n and WEIGHTS_n by n: four influences per set.
    std::vector<const cgltf_accessor *> jointSets;
    std::vector<const cgltf_accessor *> weightSets;
    for (size_t a = 0; a < primitive->attributes_count; a++) {
      const cgltf_attribute &attribute = primitive->attributes[a];
      if (attribute.type == cgltf_attribute_type_position &&
          attribute.index == 0) {
        positions = attribute.data;
      } else if (attribute.type == cgltf_attribute_type_normal &&
                 attribute.index == 0) {
        normals = attribute.data;
      } else if (attribute.type == cgltf_attribute_type_texcoord) {
        if (attribute.index == 0) {
          uvs = attribute.data;
        } else {
          note("texture coordinate sets after the first ignored");
        }
      } else if (attribute.type == cgltf_attribute_type_joints ||
                 attribute.type == cgltf_attribute_type_weights) {
        std::vector<const cgltf_accessor *> *sets = &weightSets;
        if (attribute.type == cgltf_attribute_type_joints) {
          sets = &jointSets;
        }
        size_t set = static_cast<size_t>(std::max(attribute.index, 0));
        if (sets->size() <= set) {
          sets->resize(set + 1, nullptr);
        }
        (*sets)[set] = attribute.data;
      } else if (attribute.type == cgltf_attribute_type_color) {
        note("vertex colours ignored");
      } else if (attribute.type == cgltf_attribute_type_custom) {
        note("custom attribute '" + nameOr(attribute.name, "?") + "' ignored");
      }
      // Tangents serve normal maps, which are listed with the materials.
    }

    std::vector<float> position;
    if (!readFloats(positions, 3, &position)) {
      note(where + ": no readable positions, skipped");
      return;
    }
    size_t             count = positions->count;
    std::vector<float> normal;
    bool               hasNormals =
        readFloats(normals, 3, &normal) && normal.size() == count * 3;
    std::vector<float> uv;
    bool hasUv = readFloats(uvs, 2, &uv) && uv.size() == count * 2;

    // The corners as the file lists them, then as a triangle list.
    std::vector<unsigned int> listed;
    if (primitive->indices != nullptr) {
      const cgltf_accessor *list = primitive->indices;
      // cgltf reads neither sparse indices nor a view without data: both
      // come back as zeros, which would draw nothing that is in the file.
      if (list->is_sparse) {
        note(where + ": sparse index data is not supported, skipped");
        return;
      }
      if (list->buffer_view == nullptr ||
          cgltf_buffer_view_data(list->buffer_view) == nullptr) {
        note(where + ": its indices have no data, skipped");
        return;
      }
      listed.assign(list->count, 0u);
      if (!listed.empty() && cgltf_accessor_unpack_indices(
                                 list, listed.data(), sizeof(unsigned int),
                                 listed.size()) != listed.size()) {
        note(where + ": its indices cannot be read, skipped");
        return;
      }
      for (size_t i = 0; i < listed.size(); i++) {
        if (listed[i] >= count) {
          note(where + ": an index points past the vertices, skipped");
          return;
        }
      }
    } else {
      for (size_t i = 0; i < count; i++) {
        listed.push_back(static_cast<unsigned int>(i));
      }
    }
    std::vector<unsigned int> indices;
    if (isList) {
      if (listed.size() % 3 != 0) {
        note(where + ": its corner count is not a multiple of three (an "
                     "invalid file), the leftover dropped");
      }
      indices.assign(listed.begin(),
                     listed.begin() +
                         static_cast<long>(listed.size() - listed.size() % 3));
    } else if (isStrip) {
      // Every other triangle of a strip is listed the other way round;
      // swapping its last two corners keeps them all facing one side.
      for (size_t i = 0; i + 2 < listed.size(); i++) {
        indices.push_back(listed[i]);
        if (i % 2 == 0) {
          indices.push_back(listed[i + 1]);
          indices.push_back(listed[i + 2]);
        } else {
          indices.push_back(listed[i + 2]);
          indices.push_back(listed[i + 1]);
        }
      }
    } else {
      for (size_t i = 1; i + 1 < listed.size(); i++) {
        indices.push_back(listed[0]);
        indices.push_back(listed[i]);
        indices.push_back(listed[i + 1]);
      }
    }
    if (indices.empty()) {
      note(where + ": not one whole triangle, skipped");
      return;
    }

    // Where the vertices go. A skinned mesh's vertices are written in
    // its skin's bind-shape space; they are carried into the scene by
    // the transform the skin's root joint gives that space (see
    // gatherJoints), and the mesh node's own transform is ignored, as
    // glTF says. A mesh hanging under a bone is placed at that bone's
    // bind transform and weighted to it, so it moves with the bone.
    // Anything else is baked where its node is.
    bool      skinnedHere = skinnedItem != nullptr && node->skin != nullptr;
    int       rigidBone   = -1;
    glm::mat4 place(1.0f);
    if (skinnedHere) {
      std::map<const cgltf_skin *, glm::mat4>::const_iterator space =
          skinToScene.find(node->skin);
      if (space != skinToScene.end()) {
        place = space->second;
      }
    } else {
      if (skinnedItem != nullptr) {
        rigidBone = boneAbove(node);
      }
      if (rigidBone >= 0) {
        size_t b = static_cast<size_t>(rigidBone);
        place    = bindWorld[b] * glm::inverse(nodeWorld(boneNodes[b])) *
                   nodeWorld(node);
      } else {
        place = nodeWorld(node);
      }
    }
    // A mirroring transform (a negative scale) turns every triangle
    // inside out: swap two corners so the front faces stay in front.
    glm::mat3 linear      = glm::mat3(place);
    float     determinant = glm::determinant(linear);
    if (determinant < 0.0f) {
      for (size_t i = 0; i + 2 < indices.size(); i += 3) {
        std::swap(indices[i + 1], indices[i + 2]);
      }
    }
    // Normals go through the inverse transpose; a flattening transform
    // (a zero scale) has none, and its own linear part stands in.
    glm::mat3 normalPlace = linear;
    if (determinant != 0.0f && std::isfinite(determinant)) {
      normalPlace = glm::transpose(glm::inverse(linear));
    }
    // Not `?:` between the two members: that would bind one by reference,
    // and OkItem defines neither out of class.
    int stride = OkItem::VERTEX_STRIDE_IN;
    if (hasNormals) {
      stride = OkItem::VERTEX_STRIDE;
    }
    size_t             step = static_cast<size_t>(stride);
    std::vector<float> vertices(count * step, 0.0f);
    for (size_t v = 0; v < count; v++) {
      glm::vec4 p      = place * glm::vec4(position[v * 3], position[v * 3 + 1],
                                           position[v * 3 + 2], 1.0f);
      size_t    at     = v * step;
      vertices[at]     = p.x;
      vertices[at + 1] = p.y;
      vertices[at + 2] = p.z;
      if (hasUv) {
        // glTF counts v down from the top of the image; the engine's
        // textures are uploaded bottom row first.
        vertices[at + 3] = uv[v * 2];
        vertices[at + 4] = 1.0f - uv[v * 2 + 1];
      }
      if (hasNormals) {
        glm::vec3 n = normalPlace * glm::vec3(normal[v * 3], normal[v * 3 + 1],
                                              normal[v * 3 + 2]);
        float     length = glm::length(n);
        if (!(length > 1e-8f) || !std::isfinite(length)) {
          n = linear *
              glm::vec3(normal[v * 3], normal[v * 3 + 1], normal[v * 3 + 2]);
          length = glm::length(n);
        }
        if (length > 1e-8f && std::isfinite(length)) {
          n = n / length;
        } else {
          n = glm::vec3(0.0f, 1.0f, 0.0f);  // nothing left to point with
        }
        vertices[at + 5] = n.x;
        vertices[at + 6] = n.y;
        vertices[at + 7] = n.z;
      }
    }

    std::string texture      = texturePathFor(primitive->material);
    OkMaterial  material     = materialFor(primitive->material);
    size_t      rangesBefore = item->getMaterialCount();
    long        floats       = static_cast<long>(vertices.size());
    long        corners      = static_cast<long>(indices.size());
    if (skinnedHere || rigidBone >= 0) {
      std::vector<float> jointData(count * INFLUENCES, 0.0f);
      std::vector<float> weightData(count * INFLUENCES, 0.0f);
      if (rigidBone >= 0) {
        for (size_t v = 0; v < count; v++) {
          jointData[v * INFLUENCES]  = static_cast<float>(rigidBone);
          weightData[v * INFLUENCES] = 1.0f;
        }
      } else {
        readInfluences(node->skin, jointSets, weightSets, count, where,
                       &jointData, &weightData);
      }
      if (!skinnedItem->addSkinnedMesh(vertices.data(), floats, indices.data(),
                                       corners, texture, stride,
                                       jointData.data(), weightData.data())) {
        note(where + ": refused by the skinned item, skipped");
        return;
      }
    } else {
      item->addMesh(vertices.data(), floats, indices.data(), corners, texture,
                    stride);
    }
    if (item->getMaterialCount() != rangesBefore + 1) {
      note(where + ": refused by the item, skipped");
      return;
    }
    item->setRangeMaterial(rangesBefore, material);
    out->primitiveCount++;
  }

  /**
   * @brief Every vertex's four influences, numbered as bones of the item.
   *
   * The skin numbers its own joints; the item numbers bones. With more
   * than one set (JOINTS_1 and WEIGHTS_1, ...) the four heaviest of all
   * are kept; a joint index past the skin's joints is dropped. What is
   * kept is renormalised to add up to one, so dropping never shrinks the
   * vertex towards the origin.
   */
  void GltfBuilder::readInfluences(
      const cgltf_skin                          *skin,
      const std::vector<const cgltf_accessor *> &jointSets,
      const std::vector<const cgltf_accessor *> &weightSets, size_t count,
      const std::string &where, std::vector<float> *jointData,
      std::vector<float> *weightData) {
    std::vector<std::vector<float>> joints;
    std::vector<std::vector<float>> weights;
    size_t sets = std::max(jointSets.size(), weightSets.size());
    for (size_t set = 0; set < sets; set++) {
      const cgltf_accessor *j = nullptr;
      const cgltf_accessor *w = nullptr;
      if (set < jointSets.size()) {
        j = jointSets[set];
      }
      if (set < weightSets.size()) {
        w = weightSets[set];
      }
      std::vector<float> rawJoints;
      std::vector<float> rawWeights;
      bool               readable = readFloats(j, INFLUENCES, &rawJoints) &&
                                    readFloats(w, INFLUENCES, &rawWeights) &&
                                    rawJoints.size() == count * INFLUENCES &&
                                    rawWeights.size() == count * INFLUENCES;
      if (!readable) {
        if (set == 0) {
          note(where + ": skinned without readable JOINTS_0 and WEIGHTS_0, "
                       "drawn unskinned");
          return;
        }
        note(where + ": JOINTS_" + std::to_string(set) + " and WEIGHTS_" +
             std::to_string(set) + " cannot be read, ignored");
        continue;
      }
      joints.push_back(rawJoints);
      weights.push_back(rawWeights);
    }
    if (joints.size() > 1) {
      note(where + ": more than four bone influences per vertex: the four "
                   "heaviest are kept, renormalised");
    }
    bool past = false;
    for (size_t v = 0; v < count; v++) {
      std::vector<Influence> found;
      for (size_t set = 0; set < joints.size(); set++) {
        for (size_t k = v * INFLUENCES; k < (v + 1) * INFLUENCES; k++) {
          float weight = weights[set][k];
          if (!(weight > 0.0f)) {
            continue;  // nothing to carry, whatever joint it names
          }
          size_t local = static_cast<size_t>(std::lround(joints[set][k]));
          if (local >= skin->joints_count) {
            past = true;
            continue;
          }
          std::map<const cgltf_node *, int>::const_iterator bone =
              boneOf.find(skin->joints[local]);
          if (bone == boneOf.end()) {
            continue;
          }
          // Heaviest first; equal weights keep the order they came in.
          Influence influence;
          influence.bone   = bone->second;
          influence.weight = weight;
          size_t at        = found.size();
          while (at > 0 && found[at - 1].weight < weight) {
            at--;
          }
          found.insert(found.begin() + static_cast<long>(at), influence);
        }
      }
      if (found.size() > static_cast<size_t>(INFLUENCES)) {
        found.resize(static_cast<size_t>(INFLUENCES));
      }
      float total = 0.0f;
      for (size_t i = 0; i < found.size(); i++) {
        total += found[i].weight;
      }
      for (size_t i = 0; i < found.size(); i++) {
        (*jointData)[v * INFLUENCES + i]  = static_cast<float>(found[i].bone);
        (*weightData)[v * INFLUENCES + i] = found[i].weight / total;
      }
    }
    if (past) {
      note(where + ": joint index past the skin's joints, dropped");
    }
  }

  void GltfBuilder::releaseOwnTextures() {
    for (size_t i = 0; i < ownTextures.size(); i++) {
      OkTextureHandler::getInstance()->removeReference(ownTextures[i]);
    }
    ownTextures.clear();
  }

  /** @brief One channel's keys, read from its sampler. */
  struct Keys {
    const cgltf_node         *node;
    cgltf_animation_path_type path;
    cgltf_interpolation_type  interpolation;
    size_t                    components;
    std::vector<float>        times;
    std::vector<float>        values;  // in, value, out per key for cubic
  };

  /** @brief A key's value, the middle one of three for a cubic spline. */
  glm::vec4 keyValue(const Keys &keys, size_t key) {
    size_t stride =
        keys.interpolation == cgltf_interpolation_type_cubic_spline ? 3 : 1;
    size_t    at = (key * stride + (stride == 3 ? 1 : 0)) * keys.components;
    glm::vec4 v(0.0f);
    for (size_t c = 0; c < keys.components; c++) {
      v[static_cast<int>(c)] = keys.values[at + c];
    }
    return v;
  }

  glm::vec4 tangent(const Keys &keys, size_t key, bool outgoing) {
    size_t    at = (key * 3 + (outgoing ? 2 : 0)) * keys.components;
    glm::vec4 v(0.0f);
    for (size_t c = 0; c < keys.components; c++) {
      v[static_cast<int>(c)] = keys.values[at + c];
    }
    return v;
  }

  glm::quat asQuat(const glm::vec4 &v) {
    return OkSkeleton::makeQuat(v.x, v.y, v.z, v.w);
  }

  /**
   * @brief A channel at a time: held at its first and last keys outside
   *        them, stepped, straight (rotations along the shorter arc) or
   *        on the cubic spline between them.
   */
  glm::vec4 sampleKeys(const Keys &keys, float time) {
    size_t count = keys.times.size();
    if (count == 1 || time <= keys.times[0]) {
      return keyValue(keys, 0);
    }
    if (time >= keys.times[count - 1]) {
      return keyValue(keys, count - 1);
    }
    size_t k = static_cast<size_t>(
        std::upper_bound(keys.times.begin(), keys.times.end(), time) -
        keys.times.begin() - 1);
    float     span = keys.times[k + 1] - keys.times[k];
    float     u    = span > 0.0f ? (time - keys.times[k]) / span : 0.0f;
    glm::vec4 a    = keyValue(keys, k);
    glm::vec4 b    = keyValue(keys, k + 1);
    bool      quat = keys.components == 4;
    if (keys.interpolation == cgltf_interpolation_type_step) {
      return a;
    }
    if (keys.interpolation == cgltf_interpolation_type_cubic_spline) {
      float     u2 = u * u;
      float     u3 = u2 * u;
      glm::vec4 v  = (2 * u3 - 3 * u2 + 1) * a +
                     (u3 - 2 * u2 + u) * span * tangent(keys, k, true) +
                     (-2 * u3 + 3 * u2) * b +
                     (u3 - u2) * span * tangent(keys, k + 1, false);
      if (quat) {
        glm::quat q = asQuat(v);
        float     n = glm::length(q);
        if (n > 0.0f) {
          q = q / n;
        }
        return glm::vec4(q.x, q.y, q.z, q.w);
      }
      return v;
    }
    if (quat) {
      glm::quat q = glm::slerp(asQuat(a), asQuat(b), u);
      return glm::vec4(q.x, q.y, q.z, q.w);
    }
    return a + (b - a) * u;
  }

  /** @brief A node's own TRS, as the file writes it. */
  struct NodeTrs {
    glm::vec3 t;
    glm::quat r;
    glm::vec3 s;
    bool      matrix;
    glm::mat4 m;
  };

  NodeTrs restTrs(const cgltf_node *node) {
    NodeTrs trs;
    trs.t      = glm::vec3(0.0f);
    trs.r      = OkSkeleton::makeQuat(0.0f, 0.0f, 0.0f, 1.0f);
    trs.s      = glm::vec3(1.0f);
    trs.matrix = node->has_matrix != 0;
    trs.m      = trs.matrix ? glm::make_mat4(node->matrix) : glm::mat4(1.0f);
    if (node->has_translation) {
      trs.t = glm::make_vec3(node->translation);
    }
    if (node->has_rotation) {
      trs.r = OkSkeleton::makeQuat(node->rotation[0], node->rotation[1],
                                   node->rotation[2], node->rotation[3]);
    }
    if (node->has_scale) {
      trs.s = glm::make_vec3(node->scale);
    }
    return trs;
  }

  glm::mat4 localOf(const NodeTrs &trs) {
    if (trs.matrix) {
      return trs.m;
    }
    return glm::translate(glm::mat4(1.0f), trs.t) * glm::mat4_cast(trs.r) *
           glm::scale(glm::mat4(1.0f), trs.s);
  }

  /**
   * @brief Every animation, baked into a clip of the skeleton.
   *
   * A frame stands every node where the file puts it, moves the keyed
   * ones, and reads each bone back relative to its parent bone exactly
   * as buildSkeleton() reads `nodePose`, so a clip and the file's own
   * pose always agree.
   */
  void GltfBuilder::readAnimations() {
    // The nodes a key can move a bone through: the bones and what stands
    // above them.
    std::set<const cgltf_node *> moving;
    for (size_t b = 0; b < boneNodes.size(); b++) {
      for (const cgltf_node *at = boneNodes[b]; at != nullptr;
           at                   = at->parent) {
        moving.insert(at);
      }
    }
    for (size_t a = 0; a < data->animations_count; a++) {
      const cgltf_animation    &source = data->animations[a];
      OkGltfImporter::Animation animation;
      animation.sourceName =
          nameOr(source.name, "animation " + std::to_string(a));
      animation.name = animation.sourceName;
      size_t bar     = animation.name.rfind('|');
      if (bar != std::string::npos && bar + 1 < animation.name.size()) {
        animation.name = animation.name.substr(bar + 1);
      }
      for (size_t i = 0; i < out->animations.size(); i++) {
        if (out->animations[i].name == animation.name) {
          animation.name = animation.sourceName;
          break;
        }
      }
      if (bakeAnimation(source, moving, &animation.clip)) {
        out->animations.push_back(animation);
      }
    }
  }

  bool GltfBuilder::bakeAnimation(const cgltf_animation              &source,
                                  const std::set<const cgltf_node *> &moving,
                                  OkClip                             *clip) {
    std::string       label = nameOr(source.name, "?");
    std::vector<Keys> channels;
    float             start = 0.0f;
    float             end   = 0.0f;
    bool              timed = false;
    for (size_t c = 0; c < source.channels_count; c++) {
      const cgltf_animation_channel &channel = source.channels[c];
      if (channel.target_node == nullptr || channel.sampler == nullptr) {
        continue;
      }
      Keys keys;
      keys.node          = channel.target_node;
      keys.path          = channel.target_path;
      keys.interpolation = channel.sampler->interpolation;
      keys.components = keys.path == cgltf_animation_path_type_rotation ? 4 : 3;
      if (keys.path == cgltf_animation_path_type_weights) {
        note("morph weight keys ignored: the engine has no morph targets");
        continue;
      }
      size_t stride =
          keys.interpolation == cgltf_interpolation_type_cubic_spline ? 3 : 1;
      if (!readFloats(channel.sampler->input, 1, &keys.times) ||
          !readFloats(channel.sampler->output, keys.components, &keys.values) ||
          keys.values.size() != keys.times.size() * stride * keys.components) {
        note("animation '" + label + "': a channel cannot be read, skipped");
        continue;
      }
      if (!timed || keys.times.front() < start) {
        start = keys.times.front();
      }
      if (!timed || keys.times.back() > end) {
        end = keys.times.back();
      }
      timed = true;
      if (keys.path == cgltf_animation_path_type_scale) {
        note("scale keys ignored: a pose turns and moves bones, it does not "
             "scale them");
        continue;
      }
      if (keys.path != cgltf_animation_path_type_translation &&
          keys.path != cgltf_animation_path_type_rotation) {
        continue;
      }
      if (moving.count(keys.node) == 0) {
        note("animation keys on nodes outside the skeleton ignored");
        continue;
      }
      channels.push_back(keys);
    }

    std::vector<std::string> names;
    for (int b = 0; b < skeleton.getBoneCount(); b++) {
      names.push_back(skeleton.getBone(b).name);
    }
    clip->setBoneNames(names);
    clip->setLoop(false);
    float length    = timed ? end - start : 0.0f;
    int   intervals = 0;
    if (length > 0.0f) {
      // Never coarser than asked: 1.05 s at 30 is 32 intervals, not 31.
      intervals =
          std::max(1, static_cast<int>(std::ceil(length * fps - 1e-3f)));
      clip->setFps(static_cast<float>(intervals) / length);
    } else {
      clip->setFps(fps);
    }

    std::map<const cgltf_node *, NodeTrs> rest;
    for (size_t n = 0; n < data->nodes_count; n++) {
      rest[&data->nodes[n]] = restTrs(&data->nodes[n]);
    }
    for (int f = 0; f <= intervals; f++) {
      float time = intervals == 0 ? start
                                  : start + length * static_cast<float>(f) /
                                                static_cast<float>(intervals);
      if (f == intervals) {
        time = end;
      }
      std::map<const cgltf_node *, NodeTrs> now = rest;
      for (size_t k = 0; k < channels.size(); k++) {
        glm::vec4 v   = sampleKeys(channels[k], time);
        NodeTrs  &trs = now[channels[k].node];
        if (channels[k].path == cgltf_animation_path_type_rotation) {
          trs.r = asQuat(v);
        } else {
          trs.t = glm::vec3(v);
        }
      }
      std::map<const cgltf_node *, glm::mat4> world;
      std::vector<glm::vec3>                  translations;
      std::vector<glm::quat>                  rotations;
      for (size_t b = 0; b < boneNodes.size(); b++) {
        // A bone's world: its node and everything above it.
        std::vector<const cgltf_node *> chain;
        for (const cgltf_node *at = boneNodes[b]; at != nullptr;
             at                   = at->parent) {
          chain.push_back(at);
        }
        glm::mat4 m(1.0f);
        for (size_t i = chain.size(); i-- > 0;) {
          std::map<const cgltf_node *, glm::mat4>::const_iterator known =
              world.find(chain[i]);
          if (known != world.end()) {
            m = known->second;
          } else {
            m               = m * localOf(now[chain[i]]);
            world[chain[i]] = m;
          }
        }
        glm::mat4 local  = m;
        int       parent = skeleton.getBone(static_cast<int>(b)).parent;
        if (parent >= 0) {
          local =
              glm::inverse(world[boneNodes[static_cast<size_t>(parent)]]) * m;
        }
        glm::vec3 t(0.0f);
        glm::quat r = OkSkeleton::makeQuat(0.0f, 0.0f, 0.0f, 1.0f);
        glm::vec3 s(1.0f);
        OkSkeleton::decompose(local, &t, &r, &s);
        translations.push_back(t);
        rotations.push_back(r);
      }
      if (!clip->addFrame(translations, rotations)) {
        note("animation '" + label + "': a frame could not be baked, skipped");
        return false;
      }
    }
    return true;
  }

  bool GltfBuilder::run() {
    noteFileFeatures();
    noteMaterialFeatures();
    std::vector<const cgltf_node *> nodes;
    collectSceneNodes(&nodes);
    gatherJoints(nodes);

    std::string name = std::filesystem::path(path).stem().string();
    if (!jointOrder.empty()) {
      if (!buildSkeleton()) {
        // Every failure below names its cause; this is the backstop for
        // one that does not, so the caller is never left without a why.
        if (out->error.empty()) {
          out->error = "'" + path + "': the skeleton could not be built";
        }
        return false;
      }
      skinnedItem = new OkSkinnedItem(name);
      item        = skinnedItem;
      readAnimations();
      if (!skinnedItem->setSkeleton(skeleton) ||
          !skinnedItem->setInverseBindMatrices(inverseBind)) {
        out->error = "'" + path + "': the skeleton could not be bound";
        delete item;
        item = nullptr;
        return false;
      }
    } else {
      item = new OkItem(name);
      if (data->animations_count > 0) {
        note(std::to_string(data->animations_count) +
             " animation(s) ignored: the file has no skin to move");
      }
    }

    for (size_t i = 0; i < nodes.size(); i++) {
      const cgltf_node *node = nodes[i];
      if (node->mesh == nullptr) {
        continue;
      }
      if (node->skin != nullptr && rejectedSkins.count(node->skin) > 0) {
        continue;
      }
      for (size_t p = 0; p < node->mesh->primitives_count; p++) {
        addPrimitive(node, &node->mesh->primitives[p], p);
      }
    }
    // The ranges hold their own references now; this import's go back.
    releaseOwnTextures();

    if (out->primitiveCount == 0) {
      out->error = "'" + path + "' holds no triangles that can be imported";
      delete item;
      item = nullptr;
      return false;
    }
    // A skinned item keeps its skin attributes through OkItem::upload()
    // (its vertex array hook points them again).
    item->upload();
    out->item    = item;
    out->skinned = skinnedItem != nullptr;
    return true;
  }

}  // namespace

OkGltfImporter::Result::Result() {
  item           = nullptr;
  skinned        = false;
  primitiveCount = 0;
}

float OkGltfImporter::linearToSrgb(float linear) {
  float c = std::min(std::max(linear, 0.0f), 1.0f);
  if (c <= 0.0031308f) {
    return c * 12.92f;
  }
  if (c >= 1.0f) {
    return 1.0f;  // the curve's float rounding would give 0.99999994
  }
  return 1.055f * std::pow(c, 1.0f / 2.4f) - 0.055f;
}

int OkGltfImporter::Result::findAnimation(const std::string &name) const {
  for (size_t i = 0; i < animations.size(); i++) {
    if (animations[i].name == name || animations[i].sourceName == name) {
      return static_cast<int>(i);
    }
  }
  return -1;
}

bool OkGltfImporter::importFile(const std::string &path, Result *out) {
  return importFile(path, out, static_cast<float>(DEFAULT_ANIMATION_FPS));
}

bool OkGltfImporter::importFile(const std::string &path, Result *out,
                                float animationFps) {
  if (!(animationFps > 0.0f) || !std::isfinite(animationFps)) {
    animationFps = static_cast<float>(DEFAULT_ANIMATION_FPS);
  }
  if (out == nullptr) {
    return false;
  }
  *out = Result();
  cgltf_options options;
  std::memset(&options, 0, sizeof(options));
  cgltf_data  *data   = nullptr;
  cgltf_result parsed = cgltf_parse_file(&options, path.c_str(), &data);
  if (parsed != cgltf_result_success) {
    out->error = "Cannot read '" + path + "': " + resultText(parsed);
    OkLogger::error("Gltf", out->error);
    return false;
  }
  // A required extension that changes what the data holds (compressed
  // buffers, other image formats): read without it, the file would come
  // in wrong, or empty, with no word as to why. Other required ones are
  // listed in `unsupported` and the file is drawn without them.
  for (size_t i = 0; i < data->extensions_required_count; i++) {
    std::string extension = data->extensions_required[i];
    if (isDataExtension(extension)) {
      out->error = "'" + path;
      out->error += "' requires the glTF extension '";
      out->error += extension;
      out->error += "', which the engine does not support";
      OkLogger::error("Gltf", out->error);
      cgltf_free(data);
      return false;
    }
  }
  cgltf_result loaded = cgltf_load_buffers(&options, data, path.c_str());
  if (loaded != cgltf_result_success) {
    // Name the buffer file that could not be had, not only the .gltf.
    std::string missing;
    for (size_t b = 0; b < data->buffers_count && missing.empty(); b++) {
      const cgltf_buffer &buffer = data->buffers[b];
      if (buffer.data == nullptr && buffer.uri != nullptr &&
          std::strncmp(buffer.uri, "data:", 5) != 0) {
        missing = " ('" + std::string(buffer.uri) + "')";
      }
    }
    out->error = "Cannot load the buffers of '" + path + "'" + missing + ": " +
                 resultText(loaded);
    OkLogger::error("Gltf", out->error);
    cgltf_free(data);
    return false;
  }
  cgltf_result valid = cgltf_validate(data);
  if (valid != cgltf_result_success) {
    out->error = "'" + path + "' is not valid glTF: " + resultText(valid);
    OkLogger::error("Gltf", out->error);
    cgltf_free(data);
    return false;
  }
  GltfBuilder builder(data, path, out, animationFps);
  bool        ok = builder.run();
  cgltf_free(data);
  if (!ok) {
    OkLogger::error("Gltf", out->error);
    return false;
  }
  for (size_t i = 0; i < out->unsupported.size(); i++) {
    OkLogger::warning("Gltf", path + ": " + out->unsupported[i]);
  }
  OkLogger::info("Gltf", "Imported '" + path +
                             "': " + std::to_string(out->primitiveCount) +
                             " primitive(s)" +
                             (out->skinned ? ", skinned" : ""));
  return true;
}
