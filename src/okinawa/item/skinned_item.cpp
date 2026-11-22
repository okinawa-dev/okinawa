// src/okinawa/item/skinned_item.cpp
#include "skinned_item.hpp"

#include "../shaders/shaders.hpp"
#include "../utils/logger.hpp"
#include <algorithm>
#include <cmath>
#include <glm/glm.hpp>
#include <glm/gtc/type_ptr.hpp>
#include <string>
#include <utility>
#include <vector>

namespace {

  // Four joints then four weights, per vertex, in the skin buffer.
  const int SKIN_FLOATS = 8;
  // Weights adding up to less than this are no weights at all.
  const float NO_WEIGHT = 1e-6f;

}  // namespace

const int OkSkinnedItem::MAX_INFLUENCES;
const int OkSkinnedItem::MAX_BONES;
const int OkSkinnedItem::ATTR_JOINTS;
const int OkSkinnedItem::ATTR_WEIGHTS;

OkSkinnedItem::OkSkinnedItem(const std::string &name) : OkItem(name) {
  skinVbo   = 0;
  skinVao   = 0;
  skinDirty = true;
}

OkSkinnedItem::~OkSkinnedItem() {
  // The objects outlive this item: they go back to being placed by
  // their own position, rotation and scale.
  for (size_t i = 0; i < attachments.size(); i++) {
    if (isOwnChild(attachments[i].object)) {
      attachments[i].object->clearLocalMatrix();
    }
  }
  attachments.clear();
  if (skinVbo != 0) {
    glDeleteBuffers(1, &skinVbo);
    skinVbo = 0;
  }
}

bool OkSkinnedItem::setSkeleton(const OkSkeleton &newSkeleton) {
  int count = newSkeleton.getBoneCount();
  int limit = MAX_BONES;
  if (count <= 0 || count > limit) {
    OkLogger::error("SkinnedItem", "'" + name + "': a skeleton of " +
                                       std::to_string(count) +
                                       " bones cannot be drawn (1 to " +
                                       std::to_string(limit) + ")");
    return false;
  }
  // The vertices already stored must still name bones of the new one,
  // or the shader would read matrices past the ones sent.
  float highest = -1.0f;
  for (size_t i = 0; i < joints.size() && i < weights.size(); i++) {
    if (weights[i] > 0.0f && joints[i] > highest) {
      highest = joints[i];
    }
  }
  if (highest >= static_cast<float>(count)) {
    OkLogger::error("SkinnedItem",
                    "'" + name + "': its vertices are weighted to bone " +
                        std::to_string(static_cast<int>(highest)) +
                        ", which a skeleton of " + std::to_string(count) +
                        " bones does not have");
    return false;
  }
  skeleton = newSkeleton;
  pose     = skeleton.restPose();
  std::vector<glm::mat4> rest;
  skeleton.worldTransforms(pose, &rest);
  inverseBind.assign(rest.size(), glm::mat4(1.0f));
  for (size_t i = 0; i < rest.size(); i++) {
    inverseBind[i] = glm::inverse(rest[i]);
  }
  updateSkinMatrices();
  return true;
}

bool OkSkinnedItem::setInverseBindMatrices(
    const std::vector<glm::mat4> &matrices) {
  if (matrices.size() != static_cast<size_t>(skeleton.getBoneCount()) ||
      matrices.empty()) {
    OkLogger::error("SkinnedItem",
                    "'" + name + "': " + std::to_string(matrices.size()) +
                        " inverse bind matrices for " +
                        std::to_string(skeleton.getBoneCount()) + " bones");
    return false;
  }
  inverseBind = matrices;
  updateSkinMatrices();
  return true;
}

void OkSkinnedItem::padInfluences() {
  size_t wanted = static_cast<size_t>(getVertexCount()) * MAX_INFLUENCES;
  while (joints.size() < wanted) {
    joints.push_back(0.0f);
    weights.push_back(0.0f);
  }
}

bool OkSkinnedItem::addSkinnedMesh(const float *vertexData, long vertexCount,
                                   const unsigned int *indexData,
                                   long                indexCount,
                                   const std::string  &texturePath,
                                   int vertexStride, const float *jointData,
                                   const float *weightData) {
  if (skeleton.getBoneCount() == 0) {
    OkLogger::error("SkinnedItem",
                    "'" + name +
                        "': give it a skeleton before skinned geometry");
    return false;
  }
  if (vertexData == nullptr || jointData == nullptr || weightData == nullptr ||
      vertexStride <= 0) {
    OkLogger::error("SkinnedItem",
                    "'" + name +
                        "': skinned geometry needs vertices, joints, weights "
                        "and a stride above zero");
    return false;
  }
  long  piece = vertexCount / vertexStride;
  float bones = static_cast<float>(skeleton.getBoneCount());
  for (long i = 0; i < piece * MAX_INFLUENCES; i++) {
    float joint = jointData[i];
    if (weightData[i] > 0.0f &&
        (joint < 0.0f || joint >= bones || joint != std::floor(joint))) {
      OkLogger::error("SkinnedItem", "'" + name + "': joint " +
                                         std::to_string(joint) +
                                         " is not a bone of its skeleton");
      return false;
    }
  }
  padInfluences();
  long before = numVertices;
  addMesh(vertexData, vertexCount, indexData, indexCount, texturePath,
          vertexStride);
  if (numVertices - before != piece * VERTEX_STRIDE) {
    return false;  // addMesh refused it, and has said why
  }
  for (long v = 0; v < piece; v++) {
    float total = 0.0f;
    for (int k = 0; k < MAX_INFLUENCES; k++) {
      total += std::max(weightData[v * MAX_INFLUENCES + k], 0.0f);
    }
    for (int k = 0; k < MAX_INFLUENCES; k++) {
      float weight = std::max(weightData[v * MAX_INFLUENCES + k], 0.0f);
      bool  counts = total > NO_WEIGHT && weight > 0.0f;
      joints.push_back(counts ? jointData[v * MAX_INFLUENCES + k] : 0.0f);
      weights.push_back(counts ? weight / total : 0.0f);
    }
  }
  skinDirty = true;
  return true;
}

bool OkSkinnedItem::setPose(const OkPose &newPose) {
  size_t count = static_cast<size_t>(skeleton.getBoneCount());
  if (count == 0 || newPose.translations.size() != count ||
      newPose.rotations.size() != count) {
    return false;
  }
  pose = newPose;
  updateSkinMatrices();
  return true;
}

void OkSkinnedItem::updateSkinMatrices() {
  if (!skeleton.worldTransforms(pose, &boneWorld) ||
      boneWorld.size() != inverseBind.size()) {
    // Nothing from a failed pose is left to place props by.
    skinMatrices.clear();
    boneWorld.clear();
    return;
  }
  skinMatrices.assign(boneWorld.size(), glm::mat4(1.0f));
  for (size_t i = 0; i < boneWorld.size(); i++) {
    skinMatrices[i] = boneWorld[i] * inverseBind[i];
  }
  placeAttachments();
}

glm::vec3 OkSkinnedItem::skinPoint(const glm::vec3 &point,
                                   const float     *jointsOfVertex,
                                   const float     *weightsOfVertex,
                                   const std::vector<glm::mat4> &matrices) {
  // The shader's sum, term for term: weights are normalised when stored,
  // so there is nothing to divide by.
  if (matrices.empty()) {
    return point;
  }
  glm::vec4 sum(0.0f);
  float     total = 0.0f;
  long      last  = static_cast<long>(matrices.size()) - 1;
  for (int k = 0; k < MAX_INFLUENCES; k++) {
    float weight = weightsOfVertex[k];
    if (weight <= 0.0f) {
      continue;
    }
    // A joint out of range is clamped to the nearest bone, as the shader
    // clamps it: the two never disagree about a vertex.
    long joint = std::lround(jointsOfVertex[k]);
    joint      = std::min(std::max(joint, 0L), last);
    sum += weight *
           (matrices[static_cast<size_t>(joint)] * glm::vec4(point, 1.0f));
    total += weight;
  }
  if (total <= NO_WEIGHT) {
    return point;
  }
  return glm::vec3(sum);
}

void OkSkinnedItem::skinPositions(std::vector<float> *out) const {
  if (out == nullptr) {
    return;
  }
  long count = getVertexCount();
  out->assign(static_cast<size_t>(count) * 3, 0.0f);
  for (long v = 0; v < count; v++) {
    const float *at = vertices + v * VERTEX_STRIDE;
    glm::vec3    p(at[0], at[1], at[2]);
    size_t       first = static_cast<size_t>(v) * MAX_INFLUENCES;
    if (first + MAX_INFLUENCES <= joints.size()) {
      p = skinPoint(p, &joints[first], &weights[first], skinMatrices);
    }
    (*out)[static_cast<size_t>(v) * 3]     = p.x;
    (*out)[static_cast<size_t>(v) * 3 + 1] = p.y;
    (*out)[static_cast<size_t>(v) * 3 + 2] = p.z;
  }
}

void OkSkinnedItem::ensureSkinBuffer() {
  if (VAO == 0) {
    return;  // not uploaded yet
  }
  if (skinVbo != 0 && skinVao == VAO && !skinDirty) {
    return;
  }
  padInfluences();
  long               count = getVertexCount();
  std::vector<float> packed(static_cast<size_t>(count) * SKIN_FLOATS, 0.0f);
  for (long v = 0; v < count; v++) {
    for (int k = 0; k < MAX_INFLUENCES; k++) {
      size_t from                 = static_cast<size_t>(v) * MAX_INFLUENCES + k;
      size_t to                   = static_cast<size_t>(v) * SKIN_FLOATS + k;
      packed[to]                  = joints[from];
      packed[to + MAX_INFLUENCES] = weights[from];
    }
  }
  if (skinVbo == 0) {
    glGenBuffers(1, &skinVbo);
  }
  // With the item's vertex array bound: an attribute pointer belongs to
  // the array that was bound when it was set.
  glBindVertexArray(VAO);
  glBindBuffer(GL_ARRAY_BUFFER, skinVbo);
  glBufferData(GL_ARRAY_BUFFER,
               static_cast<GLsizeiptr>(packed.size() * sizeof(float)),
               packed.data(), GL_STATIC_DRAW);
  GLsizei stride = static_cast<GLsizei>(SKIN_FLOATS * sizeof(float));
  glVertexAttribPointer(ATTR_JOINTS, MAX_INFLUENCES, GL_FLOAT, GL_FALSE, stride,
                        nullptr);
  glEnableVertexAttribArray(ATTR_JOINTS);
  glVertexAttribPointer(
      ATTR_WEIGHTS, MAX_INFLUENCES, GL_FLOAT, GL_FALSE, stride,
      reinterpret_cast<GLvoid *>(MAX_INFLUENCES * sizeof(float)));
  glEnableVertexAttribArray(ATTR_WEIGHTS);
  glBindVertexArray(0);
  glBindBuffer(GL_ARRAY_BUFFER, 0);
  skinVao   = VAO;
  skinDirty = false;
}

void OkSkinnedItem::_onVertexArrayCreated() {
  skinDirty = true;
}

void OkSkinnedItem::drawSelf() {
  GLint program = 0;
  glGetIntegerv(GL_CURRENT_PROGRAM, &program);
  if (program == 0 || skinMatrices.empty() || VAO == 0) {
    OkItem::drawSelf();
    return;
  }
  ensureSkinBuffer();
  // Looked up once per program, as OkItem does for itemFade: by the
  // program's name and by how many have been linked, since a name is
  // handed out again once its program is gone.
  static GLuint        cachedProgram    = 0;
  static unsigned long cachedGeneration = 0;
  static GLint         skinnedLoc       = -1;
  static GLint         matricesLoc      = -1;
  GLuint               prog             = static_cast<GLuint>(program);
  if (cachedProgram != prog || cachedGeneration != OkShader::generation()) {
    cachedProgram    = prog;
    cachedGeneration = OkShader::generation();
    skinnedLoc       = glGetUniformLocation(prog, "skinned");
    matricesLoc      = glGetUniformLocation(prog, "skinMatrices");
  }
  bool skinning = skinnedLoc != -1 && matricesLoc != -1;
  if (skinning) {
    glUniform1i(skinnedLoc, 1);
    glUniformMatrix4fv(matricesLoc, static_cast<GLsizei>(skinMatrices.size()),
                       GL_FALSE, glm::value_ptr(skinMatrices[0]));
  }
  OkItem::drawSelf();
  // Program state, not item state: left on, the next item drawn would be
  // bent by this one's bones.
  if (skinning) {
    glUniform1i(skinnedLoc, 0);
  }
}

bool OkSkinnedItem::isOwnChild(const OkObject *object) const {
  for (OkObject *child = getFirstChild(); child != nullptr;
       child           = child->getNextSibling()) {
    if (child == object) {
      return true;
    }
  }
  return false;
}

bool OkSkinnedItem::attachToBone(OkObject *object, const std::string &bone,
                                 bool keepScale) {
  int index = skeleton.findBone(bone);
  if (object == nullptr || index < 0) {
    OkLogger::error("SkinnedItem", "'" + name + "' has no bone '" + bone +
                                       "' to hang an object from");
    return false;
  }
  detachFromBone(object);
  attach(object);
  BoneAttachment attachment;
  attachment.object    = object;
  attachment.bone      = index;
  attachment.keepScale = keepScale;
  attachments.push_back(attachment);
  placeAttachments();
  return true;
}

void OkSkinnedItem::detachFromBone(OkObject *object) {
  std::vector<BoneAttachment> alive;
  for (size_t i = 0; i < attachments.size(); i++) {
    // Only pointers are compared: a deleted object is never touched.
    if (!isOwnChild(attachments[i].object)) {
      continue;
    }
    if (attachments[i].object == object) {
      object->clearLocalMatrix();
      object->detachFromParent();
      continue;
    }
    alive.push_back(attachments[i]);
  }
  attachments = std::move(alive);
}

int OkSkinnedItem::getBoneAttachmentCount() const {
  int count = 0;
  for (size_t i = 0; i < attachments.size(); i++) {
    if (isOwnChild(attachments[i].object)) {
      count++;
    }
  }
  return count;
}

void OkSkinnedItem::placeAttachments() {
  std::vector<BoneAttachment> alive;
  for (size_t i = 0; i < attachments.size(); i++) {
    // An object deleted (it unlinks itself) or moved elsewhere is no
    // longer this item's child: forget it rather than touch it.
    if (!isOwnChild(attachments[i].object)) {
      continue;
    }
    alive.push_back(attachments[i]);
    size_t bone = static_cast<size_t>(attachments[i].bone);
    if (bone >= boneWorld.size()) {
      continue;
    }
    glm::mat4 place = boneWorld[bone];
    if (!attachments[i].keepScale) {
      for (int axis = 0; axis < 3; axis++) {
        glm::vec3 column(place[axis]);
        float     length = glm::length(column);
        if (length > 1e-8f) {
          place[axis] = glm::vec4(column / length, 0.0f);
        }
      }
    }
    attachments[i].object->setLocalMatrix(place);
  }
  attachments = std::move(alive);
}
