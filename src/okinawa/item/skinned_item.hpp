// src/okinawa/item/skinned_item.hpp
#ifndef OK_SKINNED_ITEM_HPP
#define OK_SKINNED_ITEM_HPP

#include "../animation/skeleton.hpp"
#include "item.hpp"
#include <glm/ext/matrix_float4x4.hpp>
#include <glm/ext/vector_float3.hpp>
#include <string>
#include <vector>

/**
 * @brief A mesh bent by a skeleton: each vertex follows up to four bones,
 *        weighted.
 *
 * Built like any item made of pieces -- addMesh / addSkinnedMesh, then
 * upload() once -- so it keeps everything an item has: material ranges,
 * textures, tints, picking, previews. What it adds is a skeleton, the
 * inverse bind matrix of every bone (where the bone stood when the mesh
 * was modelled), four joints and four weights per vertex, and a pose.
 *
 * A pose gives each bone a world transform W; the vertex shader moves
 * every vertex by the weighted sum of W * inverseBind of its bones. With
 * no inverse binds given, the skeleton's rest pose is taken as the bind
 * pose, so at rest every skin matrix is the identity.
 *
 * Pieces added with plain addMesh() carry no weights and are not moved:
 * rigid parts of a skinned item. The bounding sphere is the bind pose's;
 * a pose that moves the mesh far from it can be culled by a frustum (the
 * previews and the pixel pass draw with no frustum).
 *
 * Skinned and instanced together is not supported: the vertex stages
 * skin only the item's own vertices, and an instanced draw ignores the
 * skin (see world.vert.glsl).
 */
class OkSkinnedItem : public OkItem {
public:
  /// Influences per vertex.
  static const int MAX_INFLUENCES = 4;
  /// Bones a skin can have: the size of skinMatrices[] in the shaders.
  static const int MAX_BONES = 128;
  /// Attribute locations of the joints and the weights (world.vert.glsl).
  static const int ATTR_JOINTS  = 8;
  static const int ATTR_WEIGHTS = 9;

  explicit OkSkinnedItem(const std::string &name);
  ~OkSkinnedItem() override;

  /**
   * @brief Take a copy of the skeleton, bind it at its rest pose and pose
   *        it there.
   * @return false, keeping the skeleton it had, for an empty skeleton,
   *         one of more than MAX_BONES, or one too small for a joint the
   *         stored vertices are weighted to.
   */
  bool              setSkeleton(const OkSkeleton &newSkeleton);
  const OkSkeleton &getSkeleton() const {
    return skeleton;
  }
  /**
   * @brief Where each bone stood when the mesh was modelled, as the
   *        inverse of its world transform then. One per bone.
   */
  bool setInverseBindMatrices(const std::vector<glm::mat4> &matrices);
  const std::vector<glm::mat4> &getInverseBindMatrices() const {
    return inverseBind;
  }

  /**
   * @brief Append a piece of mesh whose vertices follow the skeleton.
   *
   * The geometry is what addMesh() takes. `jointData` and `weightData`
   * hold four values per vertex: bone indices and their weights. Weights
   * are normalised here; a vertex whose weights add up to zero is not
   * moved. Needs a skeleton first.
   *
   * @return false, adding nothing, without a skeleton, with a weighted
   *         joint that is not a bone, or when addMesh() refuses the piece.
   */
  bool addSkinnedMesh(const float *vertexData, long vertexCount,
                      const unsigned int *indexData, long indexCount,
                      const std::string &texturePath, int vertexStride,
                      const float *jointData, const float *weightData);

  /** @brief Pose the skeleton; false unless there is an entry a bone. */
  bool          setPose(const OkPose &newPose);
  const OkPose &getPose() const {
    return pose;
  }
  /** @brief W * inverseBind for every bone, as last posed. */
  const std::vector<glm::mat4> &getSkinMatrices() const {
    return skinMatrices;
  }
  /** @brief Every bone's world transform (item space), as last posed. */
  const std::vector<glm::mat4> &getBoneTransforms() const {
    return boneWorld;
  }

  /**
   * @brief Hang an object from a bone: it becomes a child of this item
   *        and is placed, every time the item is posed, where the bone is.
   *
   * For props held at a socket joint (a weapon at `handslot.r`). The
   * object is not owned: delete it as before; a deleted or re-parented
   * object is forgotten at the next pose.
   *
   * @param keepScale false drops the bone's scale, so a prop modelled in
   *        scene units keeps its size on a rig whose bones carry an
   *        armature's scale; true keeps the whole bone transform.
   * @return false for a null object or a bone the skeleton does not have.
   */
  bool attachToBone(OkObject *object, const std::string &bone, bool keepScale);
  /**
   * @brief Take an object off its bone and off this item.
   *
   * The object goes back to being placed by its own position, rotation
   * and scale, the ones it had before it was attached: any local matrix
   * it carries is dropped, including one the caller set before
   * attaching (attachToBone overwrote it). Entries for objects already
   * deleted or re-parented are forgotten too.
   */
  void detachFromBone(OkObject *object);
  /** @brief Objects hanging from bones, not counting deleted ones. */
  int getBoneAttachmentCount() const;

  long getVertexCount() const {
    return numVertices / VERTEX_STRIDE;
  }
  /** @brief Four joints per vertex (zeros for unweighted vertices). */
  const std::vector<float> &getJoints() const {
    return joints;
  }
  /** @brief Four weights per vertex, normalised. */
  const std::vector<float> &getWeights() const {
    return weights;
  }

  /**
   * @brief Where the current pose puts every vertex, worked out on the
   *        CPU the way the shader does it: x, y, z per vertex, in the
   *        item's own space.
   *
   * The reference the GPU is tested against, and what a tool uses to
   * measure a posed mesh (bounds, framing) without drawing it.
   *
   * skinPoint: a joint is rounded to the nearest whole number and
   * clamped to 0..matrices.size() - 1, as the shader clamps it; with no
   * matrices the point is returned as it is.
   */
  void             skinPositions(std::vector<float> *out) const;
  static glm::vec3 skinPoint(const glm::vec3              &point,
                             const float                  *jointsOfVertex,
                             const float                  *weightsOfVertex,
                             const std::vector<glm::mat4> &matrices);

  void drawSelf() override;

protected:
  /** @brief The skin attributes are pointed again in the new array. */
  void _onVertexArrayCreated() override;

private:
  void padInfluences();
  void updateSkinMatrices();
  void ensureSkinBuffer();

  OkSkeleton             skeleton;
  OkPose                 pose;
  std::vector<glm::mat4> inverseBind;
  std::vector<glm::mat4> skinMatrices;
  std::vector<float>     joints;
  std::vector<float>     weights;
  GLuint                 skinVbo;
  // The vertex array the skin attributes were pointed in, and whether
  // they have to be pointed again (new geometry since).
  GLuint skinVao;
  bool   skinDirty;

  struct BoneAttachment {
    OkObject *object;
    int       bone;
    bool      keepScale;
  };
  void                        placeAttachments();
  bool                        isOwnChild(const OkObject *object) const;
  std::vector<glm::mat4>      boneWorld;
  std::vector<BoneAttachment> attachments;
};

#endif
