#include "item.hpp"

#include "../config/config.hpp"
#include "../core/gl_config.hpp"
#include "../handlers/meshes.hpp"
#include "../handlers/textures.hpp"
#include "../lighting/lighting.hpp"
#include "../math/frustum.hpp"
#include "../shaders/shaders.hpp"
#include "../utils/logger.hpp"
#include "core/object.hpp"
#include "item/texture.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <glm/ext/matrix_float4x4.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/type_ptr.hpp>
#include <string>

namespace {

  // Half, for midpoints and radii.
  const float HALF = 0.5f;
}  // namespace

/**
 * @brief Create a new item with the given name, vertices, and indices.
 * @param name        The name of the item.
 * @param vertexData  The vertex data.
 * @param vertexCount The number of vertices.
 * @param indexData   The index data.
 * @param indexCount  The number of indices.
 */
void OkItem::_initDefaults() {
  visible           = true;
  drawWireframe     = false;
  wireframeGlobal   = true;
  castsShadow       = true;
  drawMode          = GL_TRIANGLES;  // Default drawing mode
  fillColor[0]      = 1.0f;
  fillColor[1]      = 1.0f;
  fillColor[2]      = 1.0f;
  fillColor[3]      = 1.0f;
  wireframeColor[0] = 1.0f;
  wireframeColor[1] = 1.0f;
  wireframeColor[2] = 1.0f;

  texture         = nullptr;
  textureName     = "";
  sphereCenter[0] = 0.0f;
  sphereCenter[1] = 0.0f;
  sphereCenter[2] = 0.0f;
  material        = OkMaterial();
  fade            = 1.0f;
  fadeInverted    = false;
  nearLightCount  = 0;
  nearLightGen    = -1;
  // No GL objects yet. Every constructor sets these before anything
  // reads them except the empty one (geometry by addMesh), which used to
  // leave them holding whatever the heap did -- and _initBuffers deletes
  // any name that is not zero.
  VAO = 0;
  VBO = 0;
  EBO = 0;
}

OkItem::OkItem(const std::string &name) : OkObject(name) {
  // An item with nothing in it yet: geometry arrives piece by piece
  // through addMesh(), and upload() hands the finished mesh to the GPU.
  _initDefaults();
  vertices    = nullptr;
  indices     = nullptr;
  numVertices = 0;
  numIndices  = 0;
  radius      = 0.0f;  // no geometry yet; upload() measures it
}

OkItem::OkItem(const std::string &name, float *vertexData, long vertexCount,
               unsigned int *indexData, long indexCount, int vertexStride)
    : OkObject(name) {

  OkLogger::info("Item", "Creating item " + name + " with " +
                             std::to_string(vertexCount) + " vertices and " +
                             std::to_string(indexCount) + " indices");

  _initDefaults();
  numIndices = indexCount;

  _adoptVertexData(vertexData, vertexCount, indexData, indexCount,
                   vertexStride);

  // Allocate and copy index data
  indices = new unsigned int[indexCount];
  std::memcpy(indices, indexData, indexCount * sizeof(unsigned int));
  numIndices = indexCount;

  _calculateRadius();

  _initBuffers();
}

OkItem::OkItem(const std::string &name, const std::string &meshKey,
               const float *vertexData, long vertexCount,
               const unsigned int *indexData, long indexCount, int vertexStride)
    : OkObject(name) {
  _initDefaults();
  OkSharedMesh *mesh = OkMeshHandler::getInstance()->acquire(
      meshKey, vertexData, vertexCount, indexData, indexCount, vertexStride);
  if (mesh == nullptr) {
    vertices    = nullptr;
    indices     = nullptr;
    numVertices = 0;
    numIndices  = 0;
    return;
  }
  // Borrowed, every one of them: the arrays, the buffers and the extent
  // the mesh reaches. Nothing here is freed by this item -- see the
  // destructor, which hands the key back instead.
  sharedMeshKey = meshKey;
  vertices      = mesh->vertices;
  indices       = mesh->indices;
  numVertices   = mesh->numVertices;
  numIndices    = mesh->numIndices;
  radius        = mesh->radius;
  sphereCenter  = mesh->center;
  _initVertexArray(mesh->vbo, mesh->ebo);
}

void OkItem::addMesh(const float *vertexData, long vertexCount,
                     const unsigned int *indexData, long indexCount,
                     const std::string &texturePath, int vertexStride) {
  if (!sharedMeshKey.empty()) {
    // Shared geometry belongs to everybody drawing it, so growing it
    // here would grow it under them. Whoever wants a mesh of their own
    // has to build it as one.
    OkLogger::error("Item", "Cannot add a mesh to '" + name +
                                "': it draws the shared mesh '" +
                                sharedMeshKey + "'");
    return;
  }

  if (vertexData == nullptr || indexData == nullptr || vertexCount <= 0 ||
      indexCount <= 0) {
    return;
  }
  // The piece is expanded in memory, and nothing here touches the GPU.
  //
  // That is the rule this method exists under: a mesh may be assembled
  // from thousands of pieces, and creating a GPU object per piece would
  // have OpenGL recycling buffer names underneath whatever else is
  // uploading on the same thread. Geometry then draws from somebody
  // else's buffer -- not at once, but once enough has been created and
  // freed for the recycling to collide.
  std::vector<float> expanded;
  expandVertices(vertexData, vertexCount, indexData, indexCount, vertexStride,
                 &expanded);
  if (expanded.empty()) {
    return;
  }

  // Where the piece's vertices land, which is what its indices have to
  // be moved along by. Get this wrong and the second piece draws with
  // the first one's geometry -- silently, because the indices are still
  // in range.
  auto base = static_cast<unsigned int>(numVertices / VERTEX_STRIDE);

  auto  grownCount = numVertices + static_cast<long>(expanded.size());
  auto *grownV     = new float[grownCount];
  if (vertices != nullptr && numVertices > 0) {
    std::memcpy(grownV, vertices,
                static_cast<size_t>(numVertices) * sizeof(float));
  }
  std::memcpy(grownV + numVertices, expanded.data(),
              expanded.size() * sizeof(float));
  delete[] vertices;
  vertices    = grownV;
  numVertices = grownCount;

  auto *grownI = new unsigned int[numIndices + indexCount];
  if (indices != nullptr && numIndices > 0) {
    std::memcpy(grownI, indices,
                static_cast<size_t>(numIndices) * sizeof(unsigned int));
  }
  for (long i = 0; i < indexCount; i++) {
    grownI[numIndices + i] = indexData[i] + base;
  }
  delete[] indices;
  indices    = grownI;
  long first = numIndices;
  numIndices += indexCount;

  addMaterialFromFile(first, indexCount, texturePath);
}

void OkItem::upload() {
  if (vertices == nullptr || numVertices <= 0) {
    return;
  }
  _calculateRadius();
  _initBuffers();
}

/**
 * @brief Store vertex data with the internal stride-8 layout
 *        (x,y,z,u,v,nx,ny,nz). Stride-5 input (the historical layout
 *        every caller uses) is expanded here: normals are computed by
 *        accumulating the face normal of every triangle onto its three
 *        vertices. De-indexed meshes (each face owns its vertices, the
 *        the usual loader convention) end up with exact flat face normals;
 *        indexed meshes with shared vertices (terrain grids) end up with
 *        area-weighted smooth normals. Non-triangle index lists (lines,
 *        points) produce garbage normals, which is fine: the shader only
 *        lights the textured branch, and debug lines are never textured.
 */
/**
 * @brief Expand a piece of mesh into the internal stride-8 layout.
 *
 * Stride-5 input (x,y,z,u,v -- the layout every caller writes) gets its
 * normals computed here by accumulating the face normal of every
 * triangle onto its three vertices. De-indexed meshes, where each face
 * owns its vertices, end up with exact flat face normals; indexed meshes
 * with shared vertices (terrain grids) end up with area-weighted smooth
 * ones. Non-triangle index lists (lines, points) produce garbage
 * normals, which is fine: the shader only lights the textured branch,
 * and debug lines are never textured.
 *
 * Pure arithmetic, and deliberately so: it touches no GPU state, which
 * is what lets a mesh be assembled from pieces without creating and
 * destroying buffers per piece.
 */
void OkItem::expandVertices(const float *vertexData, long vertexCount,
                            const unsigned int *indexData, long indexCount,
                            int vertexStride, std::vector<float> *out) {
  out->clear();
  if (vertexData == nullptr || vertexCount <= 0) {
    return;
  }
  if (vertexStride == VERTEX_STRIDE) {
    out->assign(vertexData, vertexData + vertexCount);
    return;
  }
  long vcount = vertexCount / VERTEX_STRIDE_IN;
  if (vcount <= 0) {
    return;
  }
  out->assign(static_cast<size_t>(vcount * VERTEX_STRIDE), 0.0f);
  std::vector<float> &v = *out;
  for (long i = 0; i < vcount; i++) {
    long src = i * VERTEX_STRIDE_IN;
    long dst = i * VERTEX_STRIDE;
    for (int k = 0; k < VERTEX_STRIDE_IN; k++) {
      v[static_cast<size_t>(dst + k)] = vertexData[src + k];
    }
  }
  for (long f = 0; f + 2 < indexCount; f += 3) {
    long ia = static_cast<long>(indexData[f]);
    long ib = static_cast<long>(indexData[f + 1]);
    long ic = static_cast<long>(indexData[f + 2]);
    if (ia >= vcount || ib >= vcount || ic >= vcount) {
      continue;
    }
    float ax = vertexData[ia * VERTEX_STRIDE_IN];
    float ay = vertexData[ia * VERTEX_STRIDE_IN + 1];
    float az = vertexData[ia * VERTEX_STRIDE_IN + 2];
    float ux = vertexData[ib * VERTEX_STRIDE_IN] - ax;
    float uy = vertexData[ib * VERTEX_STRIDE_IN + 1] - ay;
    float uz = vertexData[ib * VERTEX_STRIDE_IN + 2] - az;
    float wx = vertexData[ic * VERTEX_STRIDE_IN] - ax;
    float wy = vertexData[ic * VERTEX_STRIDE_IN + 1] - ay;
    float wz = vertexData[ic * VERTEX_STRIDE_IN + 2] - az;
    // Area-weighted face normal (unnormalized cross product).
    float               nx  = uy * wz - uz * wy;
    float               ny  = uz * wx - ux * wz;
    float               nz  = ux * wy - uy * wx;
    std::array<long, 3> tri = {ia, ib, ic};
    for (int k = 0; k < 3; k++) {
      v[static_cast<size_t>(tri[k] * VERTEX_STRIDE + VERTEX_NORMAL + 0)] += nx;
      v[static_cast<size_t>(tri[k] * VERTEX_STRIDE + VERTEX_NORMAL + 1)] += ny;
      v[static_cast<size_t>(tri[k] * VERTEX_STRIDE + VERTEX_NORMAL + 2)] += nz;
    }
  }
  for (long i = 0; i < vcount; i++) {
    long  n   = i * VERTEX_STRIDE + VERTEX_NORMAL;
    float nx  = v[static_cast<size_t>(n)];
    float ny  = v[static_cast<size_t>(n + 1)];
    float nz  = v[static_cast<size_t>(n + 2)];
    float len = std::sqrt(nx * nx + ny * ny + nz * nz);
    if (len > 1e-8f) {
      v[static_cast<size_t>(n)]     = nx / len;
      v[static_cast<size_t>(n + 1)] = ny / len;
      v[static_cast<size_t>(n + 2)] = nz / len;
    } else {
      v[static_cast<size_t>(n)]     = 0.0f;
      v[static_cast<size_t>(n + 1)] = 1.0f;
      v[static_cast<size_t>(n + 2)] = 0.0f;
    }
  }
}

/**
 * @brief Store vertex data in the internal layout, expanding it first.
 */
void OkItem::_adoptVertexData(float *vertexData, long vertexCount,
                              const unsigned int *indexData, long indexCount,
                              int vertexStride) {
  std::vector<float> expanded;
  expandVertices(vertexData, vertexCount, indexData, indexCount, vertexStride,
                 &expanded);
  if (expanded.empty()) {
    vertices    = nullptr;
    numVertices = 0;
    return;
  }
  vertices = new float[expanded.size()];
  std::memcpy(vertices, expanded.data(), expanded.size() * sizeof(float));
  numVertices = static_cast<long>(expanded.size());
}

/**
 * @brief Add a material slot over a range of the index buffer.
 */
void OkItem::addMaterialFromFile(long firstIndex, long indexCount,
                                 const std::string &path) {
  if (indexCount <= 0 || firstIndex < 0 ||
      firstIndex + indexCount > numIndices) {
    OkLogger::error("Item", "Material range out of bounds for item: " + name);
    return;
  }
  MaterialRange mr;
  mr.first       = firstIndex;
  mr.count       = indexCount;
  mr.texture     = nullptr;
  mr.ownMaterial = false;
  mr.centreKnown = false;
  mr.centre[0]   = 0.0f;
  mr.centre[1]   = 0.0f;
  mr.centre[2]   = 0.0f;
  if (!path.empty()) {
    // Same contract as loadTextureFromFile: the slot holds its own
    // reference, so the texture outlives whatever else drops it.
    mr.texture = OkTextureHandler::getInstance()->createTextureFromFile(path);
    if (mr.texture) {
      mr.textureName = path;
    }
  }
  materials.push_back(mr);
}

/**
 * @brief Drop every material slot (and its texture reference).
 */
void OkItem::clearMaterials() {
  for (size_t i = 0; i < materials.size(); i++) {
    _releaseMask(&materials[i].material);
    if (materials[i].texture && !materials[i].textureName.empty()) {
      OkTextureHandler::getInstance()->removeReference(
          materials[i].textureName);
    }
  }
  materials.clear();
}

/**
 * @brief Initialize OpenGL buffers for the item.
 */
void OkItem::_initBuffers() {
  // Delete existing OpenGL objects if they exist (safe for updates)
  if (VBO != 0) {
    glDeleteBuffers(1, &VBO);
    VBO = 0;
  }
  if (EBO != 0) {
    glDeleteBuffers(1, &EBO);
    EBO = 0;
  }

  // The vertex array FIRST, and bound while the buffers are filled.
  //
  // Which element buffer is bound is part of a vertex array's state, not
  // of the context's, so binding one while somebody else's array is
  // bound replaces THEIRS. Built the other way round -- buffers first,
  // array after -- an item created while the console was drawing took
  // the console's element buffer away, and its text came out as a row
  // of wrong glyphs.
  _initVertexArray(0, 0);
  glBindVertexArray(VAO);

  glGenBuffers(1, &VBO);
  glBindBuffer(GL_ARRAY_BUFFER, VBO);
  glBufferData(GL_ARRAY_BUFFER,
               static_cast<GLsizeiptr>(numVertices * sizeof(float)), vertices,
               GL_STATIC_DRAW);
  _pointAttributes();

  glGenBuffers(1, &EBO);
  glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, EBO);
  glBufferData(GL_ELEMENT_ARRAY_BUFFER,
               static_cast<GLsizeiptr>(numIndices * sizeof(unsigned int)),
               indices, GL_STATIC_DRAW);

  glBindVertexArray(0);
  glBindBuffer(GL_ARRAY_BUFFER, 0);
}

/**
 * @brief Where each attribute lives inside a vertex of the bound buffer.
 *
 * Called with this item's vertex array bound and the vertex buffer it
 * reads from bound too: an attribute pointer remembers which buffer it
 * was taken from, which is the whole reason the two have to be bound
 * together.
 */
void OkItem::_pointAttributes() {
  // Position attribute (3 floats)
  glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, VERTEX_STRIDE * sizeof(float),
                        nullptr);
  glEnableVertexAttribArray(0);

  // Texture coords attribute (2 floats)
  glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, VERTEX_STRIDE * sizeof(float),
                        reinterpret_cast<GLvoid *>(3 * sizeof(float)));
  glEnableVertexAttribArray(1);

  // Normal attribute (3 floats)
  glVertexAttribPointer(
      2, 3, GL_FLOAT, GL_FALSE, VERTEX_STRIDE * sizeof(float),
      reinterpret_cast<GLvoid *>(VERTEX_NORMAL * sizeof(float)));
  glEnableVertexAttribArray(2);
}

/**
 * @brief The vertex array: what to read, and where each attribute is.
 *
 * Its own, always, even when the buffers under it are somebody else's.
 * A vertex array remembers which buffer each attribute came from, and an
 * instanced item adds two attributes of its own to it -- where each copy
 * stands and which way it faces -- so one shared between items would
 * hand every item the last one's instances.
 */
void OkItem::_initVertexArray(GLuint useVbo, GLuint useEbo) {
  if (VAO != 0) {
    glDeleteVertexArrays(1, &VAO);
    VAO = 0;
  }
  glGenVertexArrays(1, &VAO);
  // From a constructor this reaches OkItem's own (empty) hook, on purpose:
  // the array made there is empty, and a subclass points its attributes
  // when it uploads geometry.
  // NOLINTNEXTLINE(clang-analyzer-optin.cplusplus.VirtualCall)
  _onVertexArrayCreated();
  if (useVbo == 0) {
    return;  // an empty array, to be filled by the caller that owns it
  }
  glBindVertexArray(VAO);
  glBindBuffer(GL_ARRAY_BUFFER, useVbo);
  _pointAttributes();
  // The element buffer is part of the vertex array's own state, so it is
  // bound while the array is, and left bound: unbinding it here would
  // unbind it from the array as well.
  glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, useEbo);
  glBindVertexArray(0);
  glBindBuffer(GL_ARRAY_BUFFER, 0);
}

/**
 * @brief Calculate the radius of the item based on its vertices.
 * @note  The radius is calculated as the maximum distance from the center of
 *        the item to any vertex.
 */
OkItem::~OkItem() {
  // The vertex array is this item's whatever else is. The buffers and
  // the arrays behind them are only this item's when it owns its mesh:
  // sharing one, it hands the key back and the store frees the geometry
  // when the last drawer of it is gone.
  glDeleteVertexArrays(1, &VAO);
  if (sharedMeshKey.empty()) {
    glDeleteBuffers(1, &VBO);
    glDeleteBuffers(1, &EBO);
    delete[] vertices;
    delete[] indices;
  } else {
    OkMeshHandler::getInstance()->removeReference(sharedMeshKey);
  }

  // Remove texture reference
  if (texture && !textureName.empty()) {
    OkTextureHandler::getInstance()->removeReference(textureName);
  }
  _releaseMask(&material);
  for (size_t i = 0; i < materials.size(); i++) {
    _releaseMask(&materials[i].material);
    if (materials[i].texture && !materials[i].textureName.empty()) {
      OkTextureHandler::getInstance()->removeReference(
          materials[i].textureName);
    }
  }
}

void OkItem::_calculateRadius() {

  // numVertices counts floats, not vertices: fewer than one whole
  // vertex means there is no x, y, z to seed the bounds with, and
  // reading them would walk off the buffer.
  if (numVertices < VERTEX_STRIDE || vertices == nullptr) {
    radius = 0.0f;
    OkLogger::warning("Item", "No vertices to calculate radius");
    return;
  }

  float minX = vertices[0];
  float maxX = vertices[0];
  float minY = vertices[1];
  float maxY = vertices[1];
  float minZ = vertices[2];
  float maxZ = vertices[2];

  const long actualVertexCount = numVertices / VERTEX_STRIDE;

  // Iterate through actual vertices
  for (long i = 0; i < actualVertexCount; i++) {
    long  offset = i * VERTEX_STRIDE;
    float x      = vertices[offset];      // Position X
    float y      = vertices[offset + 1];  // Position Y
    float z      = vertices[offset + 2];  // Position Z
    // vertices[offset + 3] and [offset + 4] are UV coordinates

    minX = std::min(minX, x);
    maxX = std::max(maxX, x);
    minY = std::min(minY, y);
    maxY = std::max(maxY, y);
    minZ = std::min(minZ, z);
    maxZ = std::max(maxZ, z);
  }

  float width  = maxX - minX;
  float height = maxY - minY;
  float depth  = maxZ - minZ;
  // Calculate radius as half the diagonal of the bounding box
  radius = sqrt(width * width + height * height + depth * depth) * HALF;
  // Bounding-sphere centre in local coords: baked meshes keep their
  // vertices in chunk-local space with the item origin at the chunk
  // corner, so the sphere must be centred on the bbox, not the origin.
  sphereCenter[0] = (minX + maxX) * HALF;
  sphereCenter[1] = (minY + maxY) * HALF;
  sphereCenter[2] = (minZ + maxZ) * HALF;

  OkLogger::info("Item",
                 "Bounds: (" + std::to_string(minX) + ", " +
                     std::to_string(minY) + ", " + std::to_string(minZ) +
                     ") to (" + std::to_string(maxX) + ", " +
                     std::to_string(maxY) + ", " + std::to_string(maxZ) + ")");
  OkLogger::info("Item", "Calculated radius: " + std::to_string(radius));
}

/**
 * @brief Set the texture for the item.
 * @param texturePath The path to the texture file.
 */
void OkItem::loadTextureFromFile(const std::string &texturePath) {
  if (texturePath.empty()) {
    OkLogger::error("Item", "Invalid texture path");
    return;
  }

  // Remove old texture reference if any
  if (texture && !textureName.empty()) {
    OkTextureHandler::getInstance()->removeReference(textureName);
    texture     = nullptr;
    textureName = "";
  }

  // Create texture through handler
  texture = OkTextureHandler::getInstance()->createTextureFromFile(texturePath);
  if (texture) {
    textureName = texturePath;
  }
}

/**
 * @brief Update the item state.
 *        This method is called every frame to update the item.
 * @param dt The delta time since the last update.
 */
static bool g_shadowPass = false;
void        OkItem::setShadowPass(bool on) {
  g_shadowPass = on;
}
bool OkItem::inShadowPass() {
  return g_shadowPass;
}

static bool g_opaquePass = false;
void        OkItem::setOpaquePass(bool on) {
  g_opaquePass = on;
}
bool OkItem::inOpaquePass() {
  return g_opaquePass;
}

static unsigned int g_passWhiteTexture = 0;
void                OkItem::setPassWhiteTexture(unsigned int textureId) {
  g_passWhiteTexture = textureId;
}
unsigned int OkItem::getPassWhiteTexture() {
  return g_passWhiteTexture;
}

// The view of the pass being drawn, column-major; the identity until a
// pass says otherwise.
static std::array<float, 16> g_passView = {
    1.0f, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f,
    0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f,
};
void OkItem::setPassView(const float *viewMatrix) {
  if (viewMatrix != nullptr) {
    std::memcpy(g_passView.data(), viewMatrix,
                sizeof(float) * g_passView.size());
  }
}
const float *OkItem::getPassView() {
  return g_passView.data();
}

void OkItem::stepSelf(float dt) {
  // Call parent class step function first
  // OkObject::step(dt);
}

/**
 * @brief Update the transform matrix of the item.
 */
void OkItem::updateTransformSelf() {
  // Log transform update for debugging
  // OkLogger::info("Item", "Updating transform for " + name + " at position ("
  // +
  //                std::to_string(position.x()) + ", " +
  //                std::to_string(position.y()) + ", " +
  //                std::to_string(position.z()) + ")");
}

/**
 * @brief Load the weights of the material slots from a second texture.
 *
 * Goes through the texture handler like any other texture, so a mask
 * shared by many items is loaded once and freed with the last of them.
 */
void OkItem::setTintMask(const std::string &path) {
  _holdMask(&material, path);
}

void OkItem::_releaseMask(OkMaterial *mat) {
  if (mat->tintMask != nullptr && !mat->tintMaskName.empty()) {
    OkTextureHandler::getInstance()->removeReference(mat->tintMaskName);
  }
  mat->tintMask     = nullptr;
  mat->tintMaskName = "";
}

void OkItem::_holdMask(OkMaterial *mat, const std::string &path) const {
  _releaseMask(mat);
  if (path.empty()) {
    return;
  }
  mat->tintMask = OkTextureHandler::getInstance()->createTextureFromFile(path);
  if (mat->tintMask != nullptr) {
    mat->tintMaskName = path;
  } else {
    OkLogger::error("Item",
                    "Could not load tint mask '" + path + "' for item " + name);
  }
}

const OkMaterial &OkItem::_materialOf(size_t range) const {
  if (range < materials.size() && materials[range].ownMaterial) {
    return materials[range].material;
  }
  return material;
}

bool OkItem::setRangeMaterial(size_t range, const OkMaterial &mat) {
  if (range >= materials.size()) {
    OkLogger::error("Item", "No material range " + std::to_string(range) +
                                " in item: " + name);
    return false;
  }
  MaterialRange &mr = materials[range];
  // The mask is taken by name: the copy handed in holds no reference,
  // and the pointer in it may be anybody's.
  std::string mask = mat.tintMaskName;
  _releaseMask(&mr.material);
  mr.material              = mat;
  mr.material.tintMask     = nullptr;
  mr.material.tintMaskName = "";
  _holdMask(&mr.material, mask);
  mr.ownMaterial = true;
  return true;
}

const OkMaterial *OkItem::getRangeMaterial(size_t range) const {
  if (range >= materials.size()) {
    return nullptr;
  }
  return &_materialOf(range);
}

void OkItem::clearRangeMaterial(size_t range) {
  if (range >= materials.size()) {
    return;
  }
  _releaseMask(&materials[range].material);
  materials[range].material    = OkMaterial();
  materials[range].ownMaterial = false;
}

void OkItem::_sortRangesFarFirst(const glm::mat4     &model,
                                 std::vector<size_t> *order) {
  glm::mat4 toEye = glm::make_mat4(getPassView()) * model;

  std::vector<std::pair<float, size_t>> byDepth;
  for (size_t k = 0; k < order->size(); k++) {
    MaterialRange &mr = materials[(*order)[k]];
    if (!mr.centreKnown) {
      // The middle of the range's vertices, once: a range is added and
      // not changed.
      std::array<double, 3> sum = {0.0, 0.0, 0.0};
      for (long i = 0; i < mr.count; i++) {
        const float *v = vertices + (static_cast<long>(indices[mr.first + i]) *
                                     VERTEX_STRIDE);
        sum[0] += v[0];
        sum[1] += v[1];
        sum[2] += v[2];
      }
      double n       = mr.count > 0 ? static_cast<double>(mr.count) : 1.0;
      mr.centre[0]   = static_cast<float>(sum[0] / n);
      mr.centre[1]   = static_cast<float>(sum[1] / n);
      mr.centre[2]   = static_cast<float>(sum[2] / n);
      mr.centreKnown = true;
    }
    glm::vec4 eye =
        toEye * glm::vec4(mr.centre[0], mr.centre[1], mr.centre[2], 1.0f);
    // In eye space the view looks down -z: the most negative is furthest.
    byDepth.emplace_back(eye.z, (*order)[k]);
  }
  std::stable_sort(byDepth.begin(), byDepth.end(), _nearerLast);
  for (size_t k = 0; k < byDepth.size(); k++) {
    (*order)[k] = byDepth[k].second;
  }
}

bool OkItem::_nearerLast(const std::pair<float, size_t> &a,
                         const std::pair<float, size_t> &b) {
  return a.first < b.first;
}

bool OkItem::drawsInPass(bool blendedPass) const {
  // Into a shadow map go the solid ranges, once.
  bool want = inShadowPass() ? false : blendedPass;
  if (inShadowPass() && blendedPass) {
    return false;
  }
  // Everything at once, solid, when a pass asks for it.
  if (inOpaquePass()) {
    return !blendedPass;
  }
  if (materials.empty()) {
    return material.isBlended() == want;
  }
  for (size_t i = 0; i < materials.size(); i++) {
    if (_materialOf(i).isBlended() == want) {
      return true;
    }
  }
  return false;
}

namespace {

  /**
   * @brief Where the material uniforms sit in one program.
   *
   * Locations are fixed for the life of a program, and this is sent for
   * every item drawn: asking for eight names by string per item per
   * frame is a measurable slice of the frame on its own.
   */
  struct MaterialLocations {
    GLuint                               program;
    GLint                                cutout;
    GLint                                hasMask;
    GLint                                maskSampler;
    std::array<GLint, OkItem::MAT_SLOTS> tints;
    GLint                                luminance;
    GLint                                tint;
    GLint                                lit;
    GLint                                sceneTint;
  };

  const MaterialLocations &materialLocations(GLuint program) {
    static MaterialLocations cache;
    static bool              filled     = false;
    static unsigned long     generation = 0;
    // By the program's name and by how many have been linked: a name is
    // handed out again once its program is gone, and the locations kept
    // under it are then another program's.
    if (filled && cache.program == program &&
        generation == OkShader::generation()) {
      return cache;
    }
    generation = OkShader::generation();
    const std::array<const char *, OkItem::MAT_SLOTS> names = {
        "matTintA",
        "matTintB",
        "matTintC",
    };
    cache.program     = program;
    cache.cutout      = glGetUniformLocation(program, "alphaCutout");
    cache.hasMask     = glGetUniformLocation(program, "hasTintMask");
    cache.maskSampler = glGetUniformLocation(program, "tintMask");
    for (int i = 0; i < OkItem::MAT_SLOTS; i++) {
      cache.tints[static_cast<size_t>(i)] =
          glGetUniformLocation(program, names[static_cast<size_t>(i)]);
    }
    cache.luminance = glGetUniformLocation(program, "matLuminance");
    cache.tint      = glGetUniformLocation(program, "tintColor");
    cache.lit       = glGetUniformLocation(program, "lightingOn");
    cache.sceneTint = glGetUniformLocation(program, "sceneTint");
    filled          = true;
    return cache;
  }

}  // namespace

void OkItem::applyMaterialUniforms(unsigned int program) const {
  _beginMaterial(program, material);
}

void OkItem::_beginMaterial(unsigned int program, const OkMaterial &mat) {
  const MaterialLocations &loc =
      materialLocations(static_cast<GLuint>(program));
  // Every flag is written on every draw, set or not: they are program
  // state, and one left alone is whatever the item drawn before this
  // one happened to leave there.
  if (loc.cutout != -1) {
    glUniform1f(loc.cutout, mat.blend == OK_BLEND_CUTOUT ? 1.0f : 0.0f);
  }
  if (loc.tint != -1) {
    glUniform4f(loc.tint, mat.tint[0], mat.tint[1], mat.tint[2], mat.tint[3]);
  }
  bool useTintMask = mat.tintMask != nullptr && mat.tintMask->isLoaded();
  if (loc.hasMask != -1) {
    glUniform1f(loc.hasMask, useTintMask ? 1.0f : 0.0f);
  }
  if (useTintMask) {
    glActiveTexture(static_cast<GLenum>(GL_TEXTURE0 + TINT_MASK_UNIT));
    mat.tintMask->bind();
    glActiveTexture(GL_TEXTURE0);
    if (loc.maskSampler != -1) {
      glUniform1i(loc.maskSampler, TINT_MASK_UNIT);
    }
    for (int i = 0; i < MAT_SLOTS; i++) {
      GLint tintLoc = loc.tints[static_cast<size_t>(i)];
      if (tintLoc != -1) {
        const std::array<float, 3> &t = mat.slotTint[static_cast<size_t>(i)];
        glUniform4f(tintLoc, t[0], t[1], t[2], 1.0f);
      }
    }
    if (loc.luminance != -1) {
      glUniform3f(loc.luminance, mat.slotLuminance[0], mat.slotLuminance[1],
                  mat.slotLuminance[2]);
    }
  }
  // Unlit materials (halos, emissive glows) skip the light and the
  // atmosphere's tint for this draw; the world's values go back after.
  if (mat.unlit) {
    if (loc.lit != -1) {
      glUniform1f(loc.lit, 0.0f);
    }
    if (loc.sceneTint != -1) {
      glUniform3f(loc.sceneTint, 1.0f, 1.0f, 1.0f);
    }
  }
  // The two blended modes mix with what is behind them and leave the
  // depth buffer alone: a surface seen through must not hide what is
  // drawn behind it later in the same pass. The solid modes touch no
  // blending state at all -- an interface pass runs with blending on,
  // and its items are solid ones.
  //
  // Alpha is blended apart from the colour: what a target keeps in its
  // alpha is how much of each pixel is covered, for whoever composites
  // it later, and with the colour's factors a pane of one half over
  // nothing leaves a quarter (its alpha squared), over a solid wall
  // three quarters. Coverage adds as "over" does whatever the colour
  // does, so the additive mode covers the same way.
  if (mat.isBlended() && !inShadowPass() && !inOpaquePass()) {
    glEnable(GL_BLEND);
    glBlendFuncSeparate(GL_SRC_ALPHA,
                        mat.blend == OK_BLEND_ADDITIVE ? GL_ONE
                                                       : GL_ONE_MINUS_SRC_ALPHA,
                        GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
    glDepthMask(GL_FALSE);
  }
}

void OkItem::_endMaterial(unsigned int program, const OkMaterial &mat) {
  const MaterialLocations &loc =
      materialLocations(static_cast<GLuint>(program));
  if (mat.isBlended() && !inShadowPass() && !inOpaquePass()) {
    glDepthMask(GL_TRUE);
    glBlendFuncSeparate(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_ONE,
                        GL_ONE_MINUS_SRC_ALPHA);
    glDisable(GL_BLEND);
  }
  if (mat.unlit) {
    const float *wt = OkLighting::getSceneTint();
    if (loc.lit != -1) {
      glUniform1f(loc.lit, 1.0f);
    }
    if (loc.sceneTint != -1) {
      glUniform3f(loc.sceneTint, wt[0], wt[1], wt[2]);
    }
  }
}

/**
 * @brief Draw the item and its children.
 * @note  This method handles the rendering of the item and its children.
 */
void OkItem::drawSelf() {
  if (!this->visible) {
    // If the item is not visible, skip rendering
    return;
  }
  if (g_shadowPass && !castsShadow) {
    // Light, not matter: it has geometry, but recording it as an
    // occluder would have a glow cast a shadow.
    return;
  }

  // World-space bounding-sphere centre: used by the frustum test and by
  // the point-light selection below.
  glm::mat4 tm = getTransformMatrix();
  glm::vec4 wc =
      tm * glm::vec4(sphereCenter[0], sphereCenter[1], sphereCenter[2], 1.0f);

  // Frustum culling: skip the draw when the item's bounding sphere is
  // fully outside the frame's view frustum (world pass only; the GUI and
  // camera-attached passes run with no active frustum). The radius is
  // scaled by the largest axis scale of the transform.
  const OkFrustum *frustum = OkFrustum::getActive();
  if (frustum != nullptr) {
    // Draw distance first: it is a single comparison and rejects far
    // more than the frustum test in an open world.
    float sx0 = std::sqrt(tm[0][0] * tm[0][0] + tm[0][1] * tm[0][1] +
                          tm[0][2] * tm[0][2]);
    if (OkFrustum::isBeyondDrawDistance(wc.x, wc.y, wc.z, radius * sx0)) {
      OkFrustum::addCulled();
      return;
    }
  }
  if (frustum != nullptr) {
    float sx = std::sqrt(tm[0][0] * tm[0][0] + tm[0][1] * tm[0][1] +
                         tm[0][2] * tm[0][2]);
    float sy = std::sqrt(tm[1][0] * tm[1][0] + tm[1][1] * tm[1][1] +
                         tm[1][2] * tm[1][2]);
    float sz = std::sqrt(tm[2][0] * tm[2][0] + tm[2][1] * tm[2][1] +
                         tm[2][2] * tm[2][2]);
    float s  = std::max({sx, sy, sz});
    if (!frustum->containsSphere(wc.x, wc.y, wc.z, radius * s)) {
      OkFrustum::addCulled();
      return;
    }
  }

  bool drawWireframe =
      (this->wireframeGlobal && OkConfig::getBool("graphics.wireframe")) ||
      this->drawWireframe;
  // Verify we have a valid shader program
  GLint current_program;
  glGetIntegerv(GL_CURRENT_PROGRAM, &current_program);
  if (current_program == 0) {
    OkLogger::error("Item", "No shader program in use");
    return;
  }

  // Clear any previous errors
  while (glGetError() != GL_NO_ERROR)
    ;

  // Get model matrix from base class
  glm::mat4 model = getTransformMatrix();

  // Set the model matrix uniform in shader
  GLint modelLoc = glGetUniformLocation(current_program, "model");
  if (modelLoc == -1) {
    OkLogger::error("Item", "Cannot find model uniform in shader");
    return;
  }
  glUniformMatrix4fv(modelLoc, 1, GL_FALSE, glm::value_ptr(model));

  // Point lights (L4): refresh the cached nearest set when the registry
  // changed, then pass up to MAX_LIGHTS_PER_ITEM lights (position +
  // radius, colour) to the Gouraud stage. World pass only (the GUI pass
  // runs with lightingOn 0, where the shader ignores them).
  {
    if (nearLightGen != OkLighting::getLightGeneration()) {
      nearLightCount = OkLighting::getNearestLights(
          wc.x, wc.y, wc.z, nearLights.data(), OkLighting::MAX_LIGHTS_PER_ITEM);
      nearLightGen = OkLighting::getLightGeneration();
    }
    GLint cntLoc = glGetUniformLocation(current_program, "pointLightCount");
    if (cntLoc != -1) {
      glUniform1i(cntLoc, nearLightCount);
      for (int i = 0; i < nearLightCount; i++) {
        const float *lp   = OkLighting::getLightPosition(nearLights[i]);
        const float *lc   = OkLighting::getLightColor(nearLights[i]);
        const float *ld   = OkLighting::getLightDirection(nearLights[i]);
        float        lr   = OkLighting::getLightRadius(nearLights[i]);
        float        cc   = OkLighting::getLightCosCone(nearLights[i]);
        float        li   = OkLighting::getLightIntensity(nearLights[i]);
        std::string  base = "pointLights[" + std::to_string(i) + "]";
        GLint        pLoc = glGetUniformLocation(current_program,
                                                 (base + ".posRadius").c_str());
        GLint        cLoc =
            glGetUniformLocation(current_program, (base + ".color").c_str());
        GLint sLoc =
            glGetUniformLocation(current_program, (base + ".spot").c_str());
        if (pLoc != -1) {
          glUniform4f(pLoc, lp[0], lp[1], lp[2], lr);
        }
        if (cLoc != -1) {
          glUniform4f(cLoc, lc[0], lc[1], lc[2], li);
        }
        if (sLoc != -1) {
          glUniform4f(sLoc, ld[0], ld[1], ld[2], cc);
        }
      }
    }
  }

  // Verify we have valid buffers
  if (VAO == 0) {
    OkLogger::error("Item", "No VAO for item: " + name);
    return;
  }

  // Bind VAO and draw
  glBindVertexArray(VAO);
  if (glGetError() != GL_NO_ERROR) {
    OkLogger::error("Item", "Error binding VAO for item: " + name);
    return;
  }

  // Fill pass: textured if we have a texture, otherwise a flat fill colour.
  // Always runs, so an item can show a flat fill and a wireframe overlay.
  bool drewAny = false;
  {
    glPolygonMode(GL_FRONT_AND_BACK, GL_FILL);
    GLint hasTexLoc = glGetUniformLocation(current_program, "hasTexture");
    // Uniform locations are fixed for the life of a program, so they are
    // looked up once per program rather than once per draw: with a few
    // thousand objects on screen, a name lookup per object per frame is
    // a measurable slice of the frame on its own.
    {
      static GLuint        cachedProgram    = 0;
      static unsigned long cachedGeneration = 0;
      static GLint         cachedFade       = -1;
      static GLint         cachedInvert     = -1;
      // By the program's name and by how many have been linked: a name
      // is handed out again once its program is gone.
      if (cachedProgram != current_program ||
          cachedGeneration != OkShader::generation()) {
        cachedProgram    = current_program;
        cachedGeneration = OkShader::generation();
        cachedFade       = glGetUniformLocation(current_program, "itemFade");
        cachedInvert = glGetUniformLocation(current_program, "itemFadeInvert");
      }
      if (cachedFade != -1) {
        glUniform1f(cachedFade, fade);
      }
      if (cachedInvert != -1) {
        glUniform1f(cachedInvert, fadeInverted ? 1.0f : 0.0f);
      }
    }
    GLint texLoc     = glGetUniformLocation(current_program, "texture0");
    GLint colorLoc   = glGetUniformLocation(current_program, "wireframeColor");
    bool  texturesOn = OkConfig::getBool("graphics.textures");

    // One pass per material slot, over the same buffers: the transform,
    // the culling and every uniform above are done once for the whole
    // item, and only the texture changes between ranges. An item with
    // no slots draws its whole index buffer with its own texture, which
    // is the common case.
    //
    // Each range is drawn with its material, in the pass that material
    // belongs to: the solid ones now, the ones seen through when the
    // scene comes back for them.
    bool   blendedPass = !g_shadowPass && inBlendedPass();
    size_t passes      = materials.empty() ? 1 : materials.size();
    // Which ranges this pass draws, and in what order. Solid ones in the
    // order they were added: the depth buffer sorts them. Blended ones
    // furthest first, since they write no depth and each is mixed with
    // what is already behind it -- a near pane drawn before a far one
    // would be painted over by it.
    std::vector<size_t> order;
    for (size_t mi = 0; mi < passes; mi++) {
      bool inThisPass = g_opaquePass
                            ? !blendedPass
                            : _materialOf(mi).isBlended() == blendedPass;
      if (inThisPass) {
        order.push_back(mi);
      }
    }
    if (blendedPass && order.size() > 1) {
      _sortRangesFarFirst(model, &order);
    }
    for (size_t oi = 0; oi < order.size(); oi++) {
      size_t            mi  = order[oi];
      const OkMaterial &mat = _materialOf(mi);
      drewAny               = true;
      _beginMaterial(static_cast<unsigned int>(current_program), mat);
      OkTexture *tex    = materials.empty() ? texture : materials[mi].texture;
      long       first  = materials.empty() ? 0 : materials[mi].first;
      long       count  = materials.empty() ? numIndices : materials[mi].count;
      bool       useTex = texturesOn && tex && tex->isLoaded();
      if (useTex) {
        glActiveTexture(GL_TEXTURE0);
        tex->bind();
        if (texLoc != -1) {
          glUniform1i(texLoc, 0);
        }
        if (hasTexLoc != -1) {
          glUniform1i(hasTexLoc, 1);
        }
      } else {
        if (hasTexLoc != -1) {
          glUniform1i(hasTexLoc, 0);
        }
        // A pass that owns a white texture has it read here, not what the
        // last textured item left on unit 0 (texture 0, once it is done).
        if (inOpaquePass() && g_passWhiteTexture != 0) {
          glActiveTexture(GL_TEXTURE0);
          glBindTexture(GL_TEXTURE_2D, g_passWhiteTexture);
        }
        if (colorLoc != -1) {
          glUniform4f(colorLoc, fillColor[0], fillColor[1], fillColor[2],
                      fillColor[3]);
        }
      }
      glDrawElements(drawMode, static_cast<GLsizei>(count), GL_UNSIGNED_INT,
                     reinterpret_cast<const void *>(
                         first * static_cast<long>(sizeof(unsigned int))));
      OkFrustum::addDraw(count / 3);
      _endMaterial(static_cast<unsigned int>(current_program), mat);
    }
  }

  // Wireframe overlay pass (in the wireframe colour, on top of the fill).
  // Always unlit: the overlay is a drawing aid, not a surface.
  // Once: with the solid ranges, or in the late pass for an item that
  // has none. An item drawn in both would otherwise wear it twice.
  drawWireframe =
      drawWireframe && drewAny && (!inBlendedPass() || !drawsInPass(false));
  if (drawWireframe) {
    glPolygonMode(GL_FRONT_AND_BACK, GL_LINE);
    GLint wLitLoc = glGetUniformLocation(current_program, "lightingOn");
    if (wLitLoc != -1) {
      glUniform1f(wLitLoc, 0.0f);
    }

    GLint hasTexLoc = glGetUniformLocation(current_program, "hasTexture");
    if (hasTexLoc != -1) {
      glUniform1i(hasTexLoc, 0);
    }

    GLint colorLoc = glGetUniformLocation(current_program, "wireframeColor");
    if (colorLoc != -1) {
      glUniform4f(colorLoc, wireframeColor[0], wireframeColor[1],
                  wireframeColor[2], 1.0f);
    }
    // The lines in their own colour: the tint of the last range drawn is
    // still in the program, and it multiplies whatever is drawn next.
    GLint overlayTint = glGetUniformLocation(current_program, "tintColor");
    if (overlayTint != -1) {
      glUniform4f(overlayTint, 1.0f, 1.0f, 1.0f, 1.0f);
    }

    glDrawElements(drawMode, static_cast<GLsizei>(numIndices), GL_UNSIGNED_INT,
                   nullptr);
  }

  // Reset polygon mode and the lighting flag after the overlay.
  if (drawWireframe) {
    glPolygonMode(GL_FRONT_AND_BACK, GL_FILL);
    GLint wLitLoc = glGetUniformLocation(current_program, "lightingOn");
    if (wLitLoc != -1) {
      glUniform1f(wLitLoc, 1.0f);
    }
  }

  if (texture) {
    // static call to unbind texture, opengl does not need to know which
    // texture was bound before, it will just unbind the currently bound
    // texture with
    // glBindTexture(GL_TEXTURE_2D, 0);
    OkTexture::unbind();
  }
}

bool OkItem::intersectRay(const OkRay &ray, float *outDistance) const {
  // Lines and points have no surface to cross, and a triangle test over
  // an index list that is not triangles reads three unrelated vertices as
  // a face and reports hits on shapes that were never drawn.
  if (drawMode != GL_TRIANGLES) {
    return false;
  }
  if (vertices == nullptr || indices == nullptr || numIndices < 3) {
    return false;
  }

  // Into the item's own space, where its vertices already are. The
  // direction is left unnormalized by the transform, which is what
  // carries the local distances back to world ones under a scaling.
  OkRay local = ray.transformed(glm::inverse(getTransformMatrix()));

  // The same sphere the frustum culls with. Most items fail here for the
  // cost of one quadratic, and never have a triangle read.
  if (!local.intersectsSphere(
          OkPoint(sphereCenter[0], sphereCenter[1], sphereCenter[2]), radius,
          nullptr)) {
    return false;
  }

  bool  found   = false;
  float nearest = 0.0f;
  for (long i = 0; i + 2 < numIndices; i += 3) {
    long first  = static_cast<long>(indices[i]) * VERTEX_STRIDE;
    long second = static_cast<long>(indices[i + 1]) * VERTEX_STRIDE;
    long third  = static_cast<long>(indices[i + 2]) * VERTEX_STRIDE;
    if (first + 2 >= numVertices || second + 2 >= numVertices ||
        third + 2 >= numVertices) {
      continue;  // an index past the end of the buffer: not a triangle
    }

    float distance = 0.0f;
    if (!local.intersectsTriangle(
            OkPoint(vertices[first], vertices[first + 1], vertices[first + 2]),
            OkPoint(vertices[second], vertices[second + 1],
                    vertices[second + 2]),
            OkPoint(vertices[third], vertices[third + 1], vertices[third + 2]),
            &distance)) {
      continue;
    }
    if (!found || distance < nearest) {
      found   = true;
      nearest = distance;
    }
  }

  if (found && outDistance != nullptr) {
    *outDistance = nearest;
  }
  return found;
}

/**
 * @brief Update the vertex data of an existing item safely.
 * @param newVertexData The new vertex data.
 * @param newVertexCount The number of new vertices.
 * @note This method updates the OpenGL buffers without recreating the item.
 */
void OkItem::drawDebugHelpers() const {
  OkObject::drawDebugHelpers();

  bool sphere = debugHelperOn(DEBUG_SPHERE);
  bool box    = debugHelperOn(DEBUG_BOX);
  bool centre = debugHelperOn(DEBUG_CENTRE);
  if (!sphere && !box && !centre) {
    return;
  }
  // The sphere as the item states it, in the world: the centre through
  // the item's own transform, and the radius as it reports it -- which
  // an item drawing its mesh many times reports for all of them, not
  // for one.
  const std::array<float, RGB> &local = getSphereCenter();
  glm::mat4                     model = getTransformMatrix();
  glm::vec4 at = model * glm::vec4(local[0], local[1], local[2], 1.0f);
  OkPoint   middle(at.x, at.y, at.z);
  float     reach = getRadius();
  if (reach <= 0.0f) {
    return;  // nothing to say about how far it reaches
  }

  // How many segments a circle is drawn with: twelve reads as a circle
  // at any distance worth looking at one from, and three of them --
  // one per plane -- read as a sphere.
  const int   STEPS = 12;
  const float TAU   = 6.28318f;
  if (sphere) {
    for (int plane = 0; plane < 3; plane++) {
      for (int i = 0; i < STEPS; i++) {
        float a0 = TAU * static_cast<float>(i) / static_cast<float>(STEPS);
        float a1 = TAU * static_cast<float>(i + 1) / static_cast<float>(STEPS);
        std::array<float, RGB> p0  = {0.0f, 0.0f, 0.0f};
        std::array<float, RGB> p1  = {0.0f, 0.0f, 0.0f};
        int                    u   = (plane + 1) % 3;
        int                    v   = (plane + 2) % 3;
        p0[static_cast<size_t>(u)] = std::cos(a0) * reach;
        p0[static_cast<size_t>(v)] = std::sin(a0) * reach;
        p1[static_cast<size_t>(u)] = std::cos(a1) * reach;
        p1[static_cast<size_t>(v)] = std::sin(a1) * reach;
        addDebugLine(
            OkPoint(middle.x() + p0[0], middle.y() + p0[1], middle.z() + p0[2]),
            OkPoint(middle.x() + p1[0], middle.y() + p1[1], middle.z() + p1[2]),
            1.0f, 0.85f, 0.2f);
      }
    }
  }
  if (box) {
    // The box AROUND that sphere, which is what a broad-phase test
    // actually uses. Drawn from the same numbers, so a box that does
    // not contain its sphere is a fault you can see.
    for (int axis = 0; axis < 3; axis++) {
      for (int corner = 0; corner < 4; corner++) {
        std::array<float, RGB> from     = {0.0f, 0.0f, 0.0f};
        std::array<float, RGB> to       = {0.0f, 0.0f, 0.0f};
        int                    u        = (axis + 1) % 3;
        int                    v        = (axis + 2) % 3;
        float                  su       = corner % 2 != 0 ? reach : -reach;
        float                  sv       = corner / 2 != 0 ? reach : -reach;
        from[static_cast<size_t>(u)]    = su;
        from[static_cast<size_t>(v)]    = sv;
        to[static_cast<size_t>(u)]      = su;
        to[static_cast<size_t>(v)]      = sv;
        from[static_cast<size_t>(axis)] = -reach;
        to[static_cast<size_t>(axis)]   = reach;
        addDebugLine(
            OkPoint(middle.x() + from[0], middle.y() + from[1],
                    middle.z() + from[2]),
            OkPoint(middle.x() + to[0], middle.y() + to[1], middle.z() + to[2]),
            0.2f, 0.9f, 1.0f);
      }
    }
  }
  if (centre) {
    // A small cross where the sphere is centred. Small on purpose: it
    // is a point, and a point drawn as long lines is mistaken for the
    // axes it is standing next to.
    float arm = std::max(reach * 0.1f, 0.1f);
    for (int axis = 0; axis < 3; axis++) {
      std::array<float, RGB> from     = {0.0f, 0.0f, 0.0f};
      std::array<float, RGB> to       = {0.0f, 0.0f, 0.0f};
      from[static_cast<size_t>(axis)] = -arm;
      to[static_cast<size_t>(axis)]   = arm;
      addDebugLine(
          OkPoint(middle.x() + from[0], middle.y() + from[1],
                  middle.z() + from[2]),
          OkPoint(middle.x() + to[0], middle.y() + to[1], middle.z() + to[2]),
          1.0f, 0.2f, 0.9f);
    }
  }
}

void OkItem::updateVertexData(float *newVertexData, long newVertexCount) {
  if (!sharedMeshKey.empty()) {
    OkLogger::error("Item", "Cannot replace the vertices of '" + name +
                                "': it draws the shared mesh '" +
                                sharedMeshKey + "'");
    return;
  }

  if (!newVertexData || newVertexCount <= 0) {
    OkLogger::error("Item", "Invalid vertex data for update");
    return;
  }

  OkLogger::info("Item", "Updating vertex data for " + name + " from " +
                             std::to_string(numVertices) + " to " +
                             std::to_string(newVertexCount) + " vertices");

  // Free old vertex data
  delete[] vertices;

  // Same stride-5 contract as the constructor: normals recomputed
  // against the item's existing indices.
  _adoptVertexData(newVertexData, newVertexCount, indices, numIndices,
                   VERTEX_STRIDE_IN);

  // Recalculate radius with new geometry
  _calculateRadius();

  // Re-initialize OpenGL buffers with new data
  _initBuffers();

  OkLogger::info("Item", "Vertex data and OpenGL buffers updated successfully");
}
