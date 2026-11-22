#ifndef OK_ITEM_HPP
#define OK_ITEM_HPP

#include "../core/gl_config.hpp"
#include "../core/object.hpp"
#include "../handlers/textures.hpp"
#include "../item/material.hpp"
#include "../item/texture.hpp"
#include "../math/ray.hpp"
#include <algorithm>
#include <array>
#include <glm/mat4x4.hpp>
#include <string>
#include <utility>
#include <vector>

class OkItem : public OkObject {
public:
  // A vertex as a caller hands it over, and as the item stores it.
  //
  // Input carries a position and a texture coordinate; the item keeps
  // those plus a normal, which it works out from the triangle list when
  // the caller does not supply one. Every index into the vertex array is
  // a multiple of one of these, which is why they have names instead of
  // being written as 5 and 8 in forty places.
  static const int VERTEX_STRIDE_IN = 5;
  static const int VERTEX_STRIDE    = 8;
  // Where the normal begins inside a stored vertex.
  static const int VERTEX_NORMAL = 5;
  // A colour, with and without its alpha, and how many material slots an
  // item can tint independently.
  static const int RGB       = 3;
  static const int RGBA      = 4;
  static const int MAT_SLOTS = 3;
  /**
   * @brief The texture unit a tint mask is bound to in the world pass.
   *
   * Unit 0 holds the item's own texture, unit 3 the shadow cascades and
   * units 4 to 6 the light clusters; the world program samples all of
   * them in one draw, so the mask needs a unit none of those use. A
   * unit shared by two samplers of different types fails the draw.
   */
  static const int TINT_MASK_UNIT = 1;

private:
  void _initBuffers();
  void _initDefaults();
  // The vertex array object and where its attributes point. Split out
  // because an item drawing a SHARED mesh needs one of its own -- it is
  // where an instanced item hangs the buffer of where its copies stand
  // -- while the buffers it points at belong to everybody.
  void _initVertexArray(GLuint useVbo, GLuint useEbo);
  // Where each attribute sits in a vertex, pointed at whatever buffer is
  // bound when it is called. Static because the layout is the item
  // class's and not any one item's -- every item reads a vertex the
  // same way.
  static void _pointAttributes();

protected:
  /**
   * @brief Called every time the item makes itself a new vertex array:
   *        upload(), updateVertexData(), the constructors.
   *
   * For a subclass that points attributes of its own in the array
   * (OkSkinnedItem): they belong to the array that is gone, and GL often
   * hands the new one the same name, so comparing names cannot tell.
   * Called from constructors too, where it reaches only this empty one.
   */
  virtual void _onVertexArrayCreated() {}

  // Mesh, material and GL state. Protected rather than private because
  // subclasses issue their own draws with the same state: OkBillboard
  // modulates the tint per frame, OkInstancedItem replaces the draw call
  // with an instanced one.
  bool visible;
  bool drawWireframe;  // Flag to control wireframe rendering
  // Whether the global `graphics.wireframe` switch reaches this item.
  // It is a way of looking at the scene, so the interface drawn over
  // the scene stays out of it: a wireframed font atlas is a screenful
  // of empty boxes, and the console that turns the switch back off is
  // the first thing to become unreadable.
  bool wireframeGlobal;
  // Whether this item is drawn into the shadow maps. Most things are;
  // the ones that are not are the ones that are light rather than
  // matter -- a lamp's corona, an emissive pane, the sky itself. They
  // have geometry, so without this they are recorded as occluders and
  // a glow ends up casting a shadow.
  bool   castsShadow;
  GLenum drawMode;  // GL_TRIANGLES, GL_LINES, etc.

  // Flat fill colour when untextured, and wireframe line colour (RGB, white).
  std::array<float, RGBA>
      fillColor;  // RGBA: alpha honoured by blended passes (GUI)
  std::array<float, RGB> wireframeColor;

  // Geometry
  // The geometry, which the item may not own: see the shared-mesh
  // constructor. When it does not, these point into the shared mesh and
  // the buffers below are its buffers, so neither is freed here.
  float                 *vertices;
  unsigned int          *indices;
  std::string            sharedMeshKey;
  long                   numVertices;
  long                   numIndices;
  float                  radius;  // bounding-sphere radius (half bbox diagonal)
  std::array<float, RGB> sphereCenter;  // bounding-sphere centre, local coords
  // How many point lights an item keeps track of. Beyond this the
  // nearest ones win and the rest are ignored for that item.
  static const int                 MAX_NEAR_LIGHTS = 8;
  std::array<int, MAX_NEAR_LIGHTS> nearLights;  // nearest point lights
  int                              nearLightCount;
  long nearLightGen;  // registry generation of the cache

  // OpenGL objects
  GLuint VAO, VBO, EBO;

  // Texture
  std::string textureName;  // Name/path of the texture for reference counting

  // Material slots. A mesh often wants more than one material -- a crate
  // with a metal lid, a wall and its roof, a body and its glass -- and
  // splitting it into separate items to get them is the wrong trade:
  // it doubles
  // the objects, the transforms and the culling tests for what is one
  // surface. Instead the index buffer is carved into ranges, each with
  // its own texture, drawn back to back from the same buffers. This is
  // the usual arrangement (submeshes, material slots, glTF primitives).
  //
  // Empty means the whole mesh wears `texture`, which is the common
  // case and costs nothing.
  struct MaterialRange {
    long        first;    // first index into the element buffer
    long        count;    // how many indices
    OkTexture  *texture;  // null draws the range in the fill colour
    std::string textureName;
    // How the range is drawn, when it has been given a material of its
    // own; otherwise it is drawn with the item's.
    OkMaterial material;
    bool       ownMaterial;
    // The middle of the range, in the item's own coordinates: what the
    // blended ranges of an item are ordered by. Worked out when asked.
    std::array<float, RGB> centre;
    bool                   centreKnown;
  };
  std::vector<MaterialRange> materials;
  OkTexture                 *texture;

  // How the item is drawn: blending, lighting, tints, tint mask. Every
  // range without a material of its own wears this one.
  OkMaterial material;
  float      fade;          // 1 = solid; below that, dithered away
  bool       fadeInverted;  // use the opposite half of the pattern

  // The material a range is drawn with: its own, or the item's.
  const OkMaterial &_materialOf(size_t range) const;
  // Put a material's state into the program and the pipeline before its
  // range is drawn, and take back what has to be taken back after.
  static void _beginMaterial(unsigned int program, const OkMaterial &mat);
  static void _endMaterial(unsigned int program, const OkMaterial &mat);
  // Put the blended ranges of this pass furthest first, as seen with the
  // view the program holds.
  void _sortRangesFarFirst(const glm::mat4 &model, std::vector<size_t> *order);
  static bool _nearerLast(const std::pair<float, size_t> &a,
                          const std::pair<float, size_t> &b);
  // Take or give back a reference to a material's tint mask.
  void        _holdMask(OkMaterial *mat, const std::string &path) const;
  static void _releaseMask(OkMaterial *mat);

  // Geometry
  void _calculateRadius();

  // Store vertex data with the internal stride-8 layout; stride-5 input
  // gets normals computed from the triangle list (see item.cpp).
  void _adoptVertexData(float *vertexData, long vertexCount,
                        const unsigned int *indexData, long indexCount,
                        int vertexStride);

  // Override OkObject's transform update
  void updateTransformSelf() override;

public:
  // Constructors.
  // vertexStride selects the input layout: 5 = x,y,z,u,v (normals are
  // computed here by accumulating face normals per vertex -- de-indexed
  // meshes get exact flat face normals, indexed meshes get smoothed
  // ones); 8 = x,y,z,u,v,nx,ny,nz (caller-provided normals, verbatim).
  // Internally vertices are always stored with stride 8.
  OkItem(const std::string &name, float *vertexData, long vertexCount,
         unsigned int *indexData, long indexCount,
         int vertexStride = VERTEX_STRIDE_IN);

  /**
   * @brief An item drawing a mesh it does not own.
   *
   * For the drawing that stands in a thousand places: a window, a
   * doorway, a street lamp. The geometry is uploaded once under
   * `meshKey` and every item naming that key draws the same buffers --
   * so what a group costs is its transform and its own vertex array,
   * not another copy of the mesh in memory and another on the card.
   *
   * The key must name the DRAWING and not the drawer: two items asking
   * for "single_door" mean the same triangles, and an item that put its
   * own name in would share nothing with anybody.
   *
   * The vertices are read only on the first call for a key; later ones
   * get what is already there, so the caller may hand over a temporary.
   */
  OkItem(const std::string &name, const std::string &meshKey,
         const float *vertexData, long vertexCount,
         const unsigned int *indexData, long indexCount,
         int vertexStride = VERTEX_STRIDE_IN);

  /**
   * @brief The caller's layout in, the item's layout out.
   *
   * Public and static because the shared-mesh store expands geometry
   * the same way before uploading it once, and two copies of this
   * arithmetic would be two answers to what a vertex is.
   */
  static void expandVertices(const float *vertexData, long vertexCount,
                             const unsigned int *indexData, long indexCount,
                             int vertexStride, std::vector<float> *out);

  /**
   * @brief An item with no geometry yet, filled by addMesh().
   *
   * For a mesh made of pieces that wear different textures. Nothing is
   * drawn until upload() has been called.
   */
  explicit OkItem(const std::string &name);

  /**
   * @brief Appends a piece of mesh wearing one texture.
   *
   * The piece keeps its own texture as a material range, so a single
   * item can carry as many as it is given: one transform, one bounding
   * sphere, one culling test, one draw per texture. Built as an item
   * per texture instead, a mesh of eight materials is eight objects.
   *
   * The indices are the piece's own, counted from its first vertex; they
   * are moved along by what is already in the item. That arithmetic is
   * the reason this exists -- every caller that merged meshes by hand
   * wrote it out again, and an index that is wrong but still in range
   * draws the wrong geometry without failing.
   *
   * @param vertexData   The piece's vertices, `vertexStride` floats each.
   * @param vertexCount  How many floats, not how many vertices.
   * @param indexData    Its indices, from zero.
   * @param indexCount   How many of them.
   * @param texturePath  The texture this piece wears.
   * @param vertexStride 5 for x,y,z,u,v (normals computed here), 8 for
   *                     caller-provided normals.
   */
  void addMesh(const float *vertexData, long vertexCount,
               const unsigned int *indexData, long indexCount,
               const std::string &texturePath,
               int                vertexStride = VERTEX_STRIDE_IN);

  /** @brief Hands the assembled mesh to the GPU. Call once, at the end. */
  void upload();
  ~OkItem() override;

  // Delete copy constructor and assignment
  OkItem(const OkItem &)            = delete;
  OkItem &operator=(const OkItem &) = delete;

  // Geometry
  /**
   * @brief The bounding sphere of what this item actually draws.
   *
   * Virtual because an item that draws its mesh MANY times covers far
   * more ground than the mesh does, and anything measuring how far an
   * item reaches -- a parent working out whether its subtree is worth
   * drawing -- has to be told the truth. Asked of the mesh alone, a
   * district holding thousands of windows reported the size of one
   * window and was skipped whenever that one window fell out of view.
   */
  float getRadius() const override {
    return radius;
  }
  /**
   * @brief The centre of that sphere, in the item's own coordinates.
   *
   * Not the item's origin: a baked mesh keeps its vertices in the
   * coordinates of the region it came from, with the origin at that
   * region's corner, so the sphere is centred on the geometry and can
   * be a long way from (0, 0, 0). Anything measuring where an item
   * really is -- a parent working out how far its children reach --
   * needs the centre and not the origin.
   */
  virtual const std::array<float, RGB> &getSphereCenter() const {
    return sphereCenter;
  }
  // How many indices the mesh has, which is three per triangle. Reported
  // rather than kept to itself because a count is not the geometry: it
  // is what a caption, a budget or a test says about it, and working it
  // out again from the file the mesh came from is a second answer to a
  // question the item already knows.
  long getIndexCount() const {
    return numIndices;
  }
  /**
   * @brief The vertices as the item stores them: eight floats each,
   *        x, y, z, u, v, nx, ny, nz (null before any geometry).
   *
   * For whoever measures or reads the mesh without keeping a second
   * copy of it: an importer's tests, a tool computing bounds, a CPU
   * reference for skinning. Read-only; updateVertexData() changes them.
   */
  const float *getVertexData() const {
    return vertices;
  }
  /**
   * @brief The indices as the item stores them, three per triangle in
   *        drawing order (getIndexCount() of them; null before any
   *        geometry). Read-only, like getVertexData().
   */
  const unsigned int *getIndexData() const {
    return indices;
  }
  /** @brief How many floats getVertexData() holds (eight a vertex). */
  long getVertexFloatCount() const {
    return numVertices;
  }
  void updateVertexData(float *newVertexData, long newVertexCount);

  /**
   * @brief The base's axes, and what only an item can add: its extent.
   *
   * The sphere it claims to fit in, the box around that sphere and the
   * point the sphere is centred on -- which is not its origin, and the
   * two being drawn together is the whole point: a mesh baked in the
   * coordinates of the region it came from sits a long way from the
   * origin it is placed by, and that is invisible until it is drawn.
   */
  void drawDebugHelpers() const override;

  /**
   * @brief Where a ray crosses this item's own triangles, or false if it
   *        misses.
   *
   *        The item is the only one that can answer this: it owns its
   *        vertex and index buffers and its place in the world, and hands
   *        neither back. Anything outside would have to keep a second
   *        copy of the mesh to ask the question, which is tens of
   *        megabytes for a city and a copy that can fall out of step with
   *        what is drawn.
   *
   *        Two tests, in the order that makes the second one cheap: the
   *        bounding sphere the frustum already culls with, and only then
   *        the triangles. Both run in the item's local space, reached by
   *        transforming the ray rather than the mesh -- one matrix
   *        against one ray instead of one matrix against every vertex.
   *
   *        It answers about geometry and nothing else. Whether the item
   *        is visible, whether it is the sort of thing this application
   *        lets a user choose, and which of several hits wins are all
   *        decisions for the caller; an engine that made them here would
   *        be making them for every application at once.
   *
   *        Items drawn as lines or points are never hit: there is no
   *        surface to cross. A subclass that draws its mesh more than
   *        once (instanced items) is answered for the base copy only.
   *
   * @param ray         In world space. A unit direction makes the
   *                    distance a world distance; see OkRay.
   * @param outDistance If non-null, the distance to the nearest crossing.
   */
  bool intersectRay(const OkRay &ray, float *outDistance) const;

  // Texture methods
  void loadTextureFromFile(const std::string &texturePath);
  // Adopt a texture the caller already has a pointer to. The item takes
  // its own reference: the destructor releases one, so an item that only
  // borrowed the pointer would push the count below what the sharers
  // actually hold and free a texture still in use.
  void setTexture(const std::string &name, OkTexture *tex) {
    if (texture && !textureName.empty()) {
      OkTextureHandler::getInstance()->removeReference(textureName);
    }
    texture     = tex;
    textureName = name;
    if (texture && !textureName.empty()) {
      OkTextureHandler::getInstance()->addReference(textureName);
    }
  }

  // Flags
  // Add a material slot covering [firstIndex, firstIndex + indexCount)
  // of the index buffer, textured from `path`. Ranges are drawn in the
  // order added and should cover the buffer without overlapping; adding
  // none leaves the item single-material.
  void   addMaterialFromFile(long firstIndex, long indexCount,
                             const std::string &path);
  void   clearMaterials();
  size_t getMaterialCount() const {
    return materials.size();
  }
  /**
   * @brief The texture-cache name a range is drawn from; empty when the
   *        range has no texture or there is no such range.
   */
  std::string getRangeTextureName(size_t range) const {
    if (range >= materials.size() || materials[range].texture == nullptr) {
      return "";
    }
    return materials[range].textureName;
  }

  void setWireframe(bool wireframe) {
    drawWireframe = wireframe;
  }
  bool getWireframe() const {
    return drawWireframe;
  }
  // Opt this item out of (or back into) the global wireframe switch.
  // Its own setWireframe still applies either way.
  void setWireframeGlobal(bool on) {
    wireframeGlobal = on;
  }
  // Take this item out of (or back into) the shadow maps. Light does
  // not cast shadows; matter does.
  void setCastsShadow(bool on) {
    castsShadow = on;
  }
  bool getCastsShadow() const {
    return castsShadow;
  }
  // Set by the shadow map around its own pass, so an item can tell
  // which pass is drawing it.
  static void setShadowPass(bool on);
  /**
   * @brief Tell the items which view the pass about to be drawn uses.
   *
   * Whoever sends a view matrix to the program says so here too, with
   * the same sixteen floats: a frame, an interface pass, a preview. It
   * is what an item's ranges seen through are ordered by, furthest
   * first. Kept beside the uniform rather than read back from it: asking
   * the driver for a uniform it was just given is not answered alike
   * everywhere, and an order that depends on the driver is no order.
   */
  static void         setPassView(const float *viewMatrix);
  static const float *getPassView();
  static bool         inShadowPass();
  /**
   * @brief Draw every material solid, set by a pass around its draws.
   *
   * While on, a blended material draws in the solid pass with blending
   * off and depth writes on, like any other (a cutout still cuts): a
   * pass that writes more than a colour -- the pixel pass's normals and
   * ids -- must not have them mixed with what was there.
   *
   * In the pixel pass a pixel is covered or it is not, at half alpha: a
   * blended material whose opacity (times its texture's alpha) is below
   * 0.5 is not drawn there at all, a glass pane or a ghost included.
   */
  static void setOpaquePass(bool on);
  static bool inOpaquePass();
  /**
   * @brief The texture an untextured material binds on unit 0 while the
   *        opaque pass is on; 0 (the default) binds nothing.
   *
   * Set by the pass that owns it (the pixel pass's 1 x 1 white one)
   * around its draws, and put back after. A program whose sampler reads
   * texture 0 is an incomplete texture to the driver, even where the
   * shader does not use the sample, and a textured item leaves texture 0
   * bound when it is done: the next untextured one would read it.
   */
  static void         setPassWhiteTexture(unsigned int textureId);
  static unsigned int getPassWhiteTexture();

  bool getWireframeGlobal() const {
    return wireframeGlobal;
  }
  void setWireframeColor(float r, float g, float b) {
    wireframeColor[0] = r;
    wireframeColor[1] = g;
    wireframeColor[2] = b;
  }
  void setFillColor(float r, float g, float b) {
    setFillColor(r, g, b, 1.0f);
  }
  void setFillColor(float r, float g, float b, float a) {
    fillColor[0] = r;
    fillColor[1] = g;
    fillColor[2] = b;
    fillColor[3] = a;
  }
  /**
   * @brief How the item's pixels meet what is behind them.
   *
   * Opaque by default. The two blended modes are drawn after everything
   * solid, do not write depth and cast no shadow. See OkBlendMode.
   */
  void setBlendMode(OkBlendMode mode) {
    material.blend = mode;
  }
  OkBlendMode getBlendMode() const {
    return material.blend;
  }
  /**
   * @brief How much of the item shows, 0 to 1: the alpha of its tint.
   *
   * It counts in the blended modes (OK_BLEND_ALPHA, OK_BLEND_ADDITIVE);
   * a solid item is solid whatever this says.
   */
  void setOpacity(float a) {
    material.tint[3] = std::min(std::max(a, 0.0f), 1.0f);
  }
  float getOpacity() const {
    return material.tint[3];
  }
  /**
   * @brief Additive blending, as a switch: setBlendMode(OK_BLEND_ADDITIVE)
   *        and back to opaque.
   */
  void setAdditive(bool on) {
    if (on) {
      material.blend = OK_BLEND_ADDITIVE;
    } else if (material.blend == OK_BLEND_ADDITIVE) {
      material.blend = OK_BLEND_OPAQUE;
    }
  }
  /** @brief Whether the item as a whole belongs to the late pass. */
  bool isBlended() const override {
    return material.isBlended();
  }
  /**
   * @brief Yes to each pass some range of the item belongs to.
   *
   * An item whose ranges differ -- a solid frame, a pane seen through --
   * is drawn in both, each time only the ranges of that pass. Into a
   * shadow map go the solid ranges alone: what is seen through or adds
   * light is not matter.
   */
  bool drawsInPass(bool blendedPass) const override;
  // Unlit: this item ignores the Gouraud sun/point lights and the scene
  // tint (light sources must not be tinted by the atmosphere). World
  // pass only -- the flag restores world-pass uniforms after drawing.
  void setUnlit(bool on) {
    material.unlit = on;
  }

  /**
   * @brief The item's material, to read.
   *
   * What every range without one of its own is drawn with. Changed
   * through the item's setters, which is how the tint mask's reference
   * stays counted.
   */
  const OkMaterial &getMaterial() const {
    return material;
  }
  /**
   * @brief Give one range of faces a material of its own.
   *
   * The range is one of those added with addMesh or addMaterialFromFile,
   * in the order they were added. From then on it ignores the item's
   * material and is drawn with this one: its own blend mode, opacity,
   * tints and tint mask. The mask is named by `tintMaskName`; the item
   * loads it and holds its reference.
   *
   * @return false when there is no such range.
   */
  bool setRangeMaterial(size_t range, const OkMaterial &mat);
  /** @brief The material a range is drawn with; null when out of range. */
  const OkMaterial *getRangeMaterial(size_t range) const;
  /** @brief Put a range back on the item's material. */
  void clearRangeMaterial(size_t range);

  /**
   * @brief Recolour zones of the texture by weight, read from a second
   *        texture.
   *
   * The mask is an image laid over the same texture coordinates as the
   * item's own texture. Its red, green and blue are how much of each
   * pixel belongs to material slots 0, 1 and 2, and each zone takes
   * that slot's tint (setMaterialTint) and luminance mode
   * (setMaterialLuminance). Where the three add up to less than one,
   * the rest of the pixel keeps the texture's own colour; above one
   * they are scaled back to one.
   *
   * Weights rather than codes because a texture unit filters: halfway
   * between a pixel that is all slot 0 and one that is all slot 1 is
   * half of each, which is also the colour the eye expects there. The
   * mask is loaded like any texture, mipmapped and linearly filtered,
   * and shares the texture cache with everything else.
   *
   * @param path The mask image; empty removes the mask.
   */
  void setTintMask(const std::string &path);
  /** @brief Path of the tint mask, empty when the item has none. */
  const std::string &getTintMaskName() const {
    return material.tintMaskName;
  }
  /** @brief Whether a tint mask is loaded and will be drawn. */
  bool hasTintMask() const {
    return material.tintMask != nullptr;
  }
  /**
   * @brief Read the texture's alpha as coverage, and drop what is not
   *        covered.
   *
   * On, a pixel whose filtered alpha is under one half is not drawn,
   * which is how a grille, a leaf or a railing is cut out of a quad
   * without blending or sorting. Off, which is the default, the alpha
   * takes no part in whether a pixel is drawn.
   */
  void setAlphaCutout(bool on) {
    if (on) {
      material.blend = OK_BLEND_CUTOUT;
    } else if (material.blend == OK_BLEND_CUTOUT) {
      material.blend = OK_BLEND_OPAQUE;
    }
  }
  /** @brief Whether the texture's alpha is read as a cutout. */
  bool getAlphaCutout() const {
    return material.blend == OK_BLEND_CUTOUT;
  }
  /**
   * @brief How a slot's tint is applied to its zone.
   *
   * False multiplies the tint over the texture, keeping its hue. True
   * keeps only the texture's luminance so the tint sets the hue --
   * what an emissive surface wants, where the artwork gives the shading
   * and the tint gives the colour of the light.
   */
  void setMaterialLuminance(int slot, bool on) {
    if (slot >= 0 && slot <= 2) {
      material.slotLuminance[static_cast<size_t>(slot)] = on ? 1.0f : 0.0f;
    }
  }
  /** @brief Whether a slot's tint is applied in luminance mode. */
  bool getMaterialLuminance(int slot) const {
    if (slot < 0 || slot > 2) {
      return false;
    }
    return material.slotLuminance[static_cast<size_t>(slot)] > 0.5f;
  }
  /**
   * @brief The colour a material slot's zone is tinted with.
   *
   * Applies to the zones of a tint mask (setTintMask); an item with no
   * mask ignores it.
   */
  void setMaterialTint(int slot, float r, float g, float b) {
    if (slot < 0 || slot > 2) {
      return;
    }
    material.slotTint[static_cast<size_t>(slot)][0] = r;
    material.slotTint[static_cast<size_t>(slot)][1] = g;
    material.slotTint[static_cast<size_t>(slot)][2] = b;
  }

  /**
   * @brief The colour multiplied over the texture (white leaves it as it
   *        is). Its alpha is the opacity: see setOpacity.
   */
  void setTintColor(float r, float g, float b, float a) {
    material.tint[0] = r;
    material.tint[1] = g;
    material.tint[2] = b;
    material.tint[3] = a;
  }
  // Cross-fade for level-of-detail handovers: 1 draws the item whole,
  // 0 drops it entirely, and values between drop that share of its
  // pixels on an ordered pattern. Two versions of the same object can
  // therefore trade places gradually while both stay in the opaque
  // pass -- no blending, no sorting, depth buffer intact.
  void setFade(float f) {
    fade = std::min(std::max(f, 0.0f), 1.0f);
  }
  float getFade() const {
    return fade;
  }
  // The two sides of a handover must drop opposite pixels, or each
  // keeps the same half and the rest shows through to the background.
  // Set this on one of the pair, not on both.
  void setFadeInverted(bool on) {
    fadeInverted = on;
  }
  void setDrawMode(GLenum mode) {
    drawMode = mode;
  }
  GLenum getDrawMode() const {
    return drawMode;
  }
  void setVisible(bool visible) {
    this->visible = visible;
  }
  bool getVisible() const {
    return visible;
  }

  // Update and render
  void stepSelf(float dt) override;
  /**
   * @brief Send the item's own material state to the program in use.
   *
   * The mask flags, the tint mask and the three material tints.
   * Shared because an
   * instanced draw needs exactly the same thing an ordinary one does,
   * and for a while it did not send them at all: whatever the last
   * item drawn had left in those uniforms is what the instances came
   * out wearing. It looked almost right, which is the worst way for it
   * to be wrong -- the glass of a hundred thousand windows took its
   * colour from whichever building happened to be drawn before them.
   */
  void applyMaterialUniforms(unsigned int program) const;

  void drawSelf() override;
};

#endif
