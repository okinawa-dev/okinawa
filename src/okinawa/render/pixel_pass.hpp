// src/okinawa/render/pixel_pass.hpp
#ifndef OK_PIXEL_PASS_HPP
#define OK_PIXEL_PASS_HPP

#include "../core/gl_config.hpp"
#include "palette.hpp"
#include <array>
#include <cstddef>

class OkObject;
class OkRenderTarget;

/**
 * @brief Draw objects into a render target as pixel art: one key light
 *        cut into bands plus ambient, a 1 px outline, a limited palette,
 *        and no antialiasing.
 *
 * Made for sprites: the target is the sprite's size and every pixel of it
 * is fully covered or transparent. Objects go through the engine's own
 * world vertex stage, so what is drawn -- skinned, instanced, placed by
 * its parents -- is what a frame would draw; what changes is how a
 * pixel is coloured. The surface colour is the item's own: texture
 * (sampled at its base level), fill colour and material tint. Tint
 * masks, fog, shadows and point lights belong to a world and are not
 * used.
 *
 * Owns GL objects: make and use it on the loop thread. Its buffers
 * follow the size of whatever target it last drew into.
 */
class OkPixelPass {
public:
  /// Colours a palette extracted for a sprite starts with.
  static const int DEFAULT_PALETTE_SIZE = 16;
  /// Light bands by default.
  static const int DEFAULT_BANDS = 3;
  /// Objects one render can tell apart for outlines (ids 1..255).
  static const int MAX_OBJECTS = 255;

  /// How far the pass goes: the smooth light alone (no bands, palette or
  /// outline), then the light cut into bands, then snapped to the palette
  /// (the outline's reserved colour still kept out of the fill), then
  /// everything with the outline (the default). To show how a sprite is
  /// made stage by stage. The values are the resolve shader's `stage`
  /// uniform: they must stay as they are.
  enum class Stage {
    LIT     = 0,
    BANDS   = 1,
    PALETTE = 2,
    FULL    = 3
  };

  struct Settings {
    /// The way the key light travels (from the light), any length, in
    /// WORLD space -- the space the objects stand in, not the camera's.
    /// Rendering one pose from several view cameras keeps the light
    /// fixed on the body; to keep it fixed on the screen instead, turn
    /// this with the camera.
    std::array<float, 3> keyDirection;
    std::array<float, 3> keyColor;
    /// How bright the darkest band is, 0..1.
    float ambient;
    /// How many steps the light is cut into; 1 is flat.
    int bands;
    /// Draw the outline.
    bool outline;
    /// Outline the edges inside the silhouette too: a fold of one object
    /// (depthEdge) and where two objects meet. Off draws the silhouette
    /// alone, so a thin limb in front of the body is not swallowed by
    /// its own line.
    bool interiorEdges;
    /// Outline in the palette's darkest colour when there is a palette.
    bool outlineFromPalette;
    /// Keep that darkest colour for the outline alone: the fill snaps to
    /// the nearest of the others, so a dark model does not merge with
    /// its line. Only with outline and outlineFromPalette, and a palette
    /// of two colours or more.
    bool reserveOutline;
    /// A pixel with nothing on both sides of it, left and right or above
    /// and below (a cape seen edge on), is lit like the inside instead of
    /// drawn as outline, so thin features do not turn into dark streaks.
    bool thinKeepsColor;
    /// The outline colour otherwise; with a palette it is snapped to
    /// the nearest palette colour like every other pixel.
    std::array<float, 3> outlineColor;
    /// A step in depth (world units) beyond which one object's pixels
    /// are an edge: about 5 % of the model's height is a good start.
    float depthEdge;
    /// Colours allowed; empty keeps every colour.
    OkPalette palette;
    /// Where the pass stops; FULL by default.
    Stage stage;
    /// 0 (the default) keeps every object. Otherwise only the pixels of
    /// object `onlyObject` (its index + 1, as in render()) and the other
    /// objects' pixels next to them are kept, as the full render colours
    /// them, and every other pixel is empty: the other objects are still
    /// drawn, so whatever of them is in front hides it, and the fringe
    /// carries the line where they meet. One layer of a sprite made of
    /// several (a weapon over a body) is drawn this way: laid over the
    /// rest drawn without it, it gives the full render.
    int onlyObject;

    Settings();
  };

  OkPixelPass();
  ~OkPixelPass();
  OkPixelPass(const OkPixelPass &)            = delete;
  OkPixelPass &operator=(const OkPixelPass &) = delete;

  /**
   * @brief Draw the objects into the target with these matrices.
   *
   * The target is overwritten entirely, whatever scissor is set. Puts
   * back the framebuffer, viewport, program, vertex array, textures and
   * sampler on units 0 to 2, frustum and switches it found, so it can be
   * called from inside another pass. Nothing is culled. A key direction
   * of zero length, or one that is not a number, lights from the default
   * direction.
   *
   * @param objects may contain nulls. The i-th object (and its
   *        children) is object i + 1 for the outline between objects.
   * @return false when the target is not valid or the shaders did not
   *         build.
   */
  bool render(OkRenderTarget &target, const float *viewMatrix,
              const float *projMatrix, OkObject *const *objects, size_t count,
              const Settings &settings);

  /** @brief The colour the outline will be drawn in. */
  static std::array<float, 3> outlineColorFor(const Settings &settings);

private:
  bool ensurePrograms();
  bool ensureBuffers(int width, int height);
  void releaseBuffers();

  GLuint surfaceProgram;
  GLuint resolveProgram;
  GLuint quadVao;
  GLuint nearestSampler;
  // On unit 0 while the surfaces are drawn, rebound before each object
  // and by every untextured item (OkItem::getPassWhiteTexture): the
  // program's sampler would read texture 0 otherwise.
  GLuint whiteTex;
  GLuint framebuffer;
  GLuint albedoTex;
  GLuint normalIdTex;
  GLuint depthTex;
  GLuint depthBuffer;
  int    width;
  int    height;
};

#endif
