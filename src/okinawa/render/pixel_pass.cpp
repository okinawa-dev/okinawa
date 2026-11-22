// src/okinawa/render/pixel_pass.cpp
#include "pixel_pass.hpp"

#include "../config/config.hpp"
#include "../core/object.hpp"
#include "../item/item.hpp"
#include "../math/frustum.hpp"
#include "../shaders/shaders.hpp"
#include "../utils/assets.hpp"
#include "../utils/logger.hpp"
#include "render_target.hpp"

#include <algorithm>
#include <array>
#include <cstring>
#include <string>
#include <vector>

namespace {

  // The key light over the left shoulder and from above, like a
  // preview's: a flat face reads as facing the viewer, a side as turning.
  const float DEFAULT_KEY_X   = -0.40f;
  const float DEFAULT_KEY_Y   = -0.82f;
  const float DEFAULT_KEY_Z   = -0.41f;
  const float DEFAULT_AMBIENT = 0.35f;
  const float DEFAULT_EDGE    = 0.1f;
  // Without a palette: a near black with a little violet in it.
  const float DEFAULT_OUTLINE_R = 0.08f;
  const float DEFAULT_OUTLINE_G = 0.06f;
  const float DEFAULT_OUTLINE_B = 0.10f;
  // What an empty pixel's distance is cleared to: farther than anything.
  const float FAR_DEPTH = 1.0e30f;
  // Below this a key direction has none.
  const float  NO_DIRECTION  = 1.0e-12f;
  const size_t MATRIX_FLOATS = 16;

  void setFloat(GLuint program, const char *name, float value) {
    GLint loc = glGetUniformLocation(program, name);
    if (loc != -1) {
      glUniform1f(loc, value);
    }
  }

  void setInt(GLuint program, const char *name, int value) {
    GLint loc = glGetUniformLocation(program, name);
    if (loc != -1) {
      glUniform1i(loc, value);
    }
  }

  void setVec3(GLuint program, const char *name,
               const std::array<float, 3> &v) {
    GLint loc = glGetUniformLocation(program, name);
    if (loc != -1) {
      glUniform3f(loc, v[0], v[1], v[2]);
    }
  }

  GLuint makeTexture(GLint internalFormat, GLenum format, GLenum type, int w,
                     int h) {
    GLuint texture = 0;
    glGenTextures(1, &texture);
    glBindTexture(GL_TEXTURE_2D, texture);
    glTexImage2D(GL_TEXTURE_2D, 0, internalFormat, w, h, 0, format, type,
                 nullptr);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    return texture;
  }

}  // namespace

const int OkPixelPass::DEFAULT_PALETTE_SIZE;
const int OkPixelPass::DEFAULT_BANDS;
const int OkPixelPass::MAX_OBJECTS;

OkPixelPass::Settings::Settings() {
  keyDirection[0] = DEFAULT_KEY_X;
  keyDirection[1] = DEFAULT_KEY_Y;
  keyDirection[2] = DEFAULT_KEY_Z;
  keyColor.fill(1.0f);
  ambient            = DEFAULT_AMBIENT;
  bands              = DEFAULT_BANDS;
  outline            = true;
  interiorEdges      = true;
  outlineFromPalette = true;
  reserveOutline     = false;
  thinKeepsColor     = false;
  outlineColor[0]    = DEFAULT_OUTLINE_R;
  outlineColor[1]    = DEFAULT_OUTLINE_G;
  outlineColor[2]    = DEFAULT_OUTLINE_B;
  depthEdge          = DEFAULT_EDGE;
  stage              = Stage::FULL;
  onlyObject         = 0;
}

OkPixelPass::OkPixelPass() {
  surfaceProgram = 0;
  resolveProgram = 0;
  quadVao        = 0;
  nearestSampler = 0;
  whiteTex       = 0;
  framebuffer    = 0;
  albedoTex      = 0;
  normalIdTex    = 0;
  depthTex       = 0;
  depthBuffer    = 0;
  width          = 0;
  height         = 0;
}

OkPixelPass::~OkPixelPass() {
  releaseBuffers();
  if (surfaceProgram != 0) {
    glDeleteProgram(surfaceProgram);
  }
  if (resolveProgram != 0) {
    glDeleteProgram(resolveProgram);
  }
  if (quadVao != 0) {
    glDeleteVertexArrays(1, &quadVao);
  }
  if (nearestSampler != 0) {
    glDeleteSamplers(1, &nearestSampler);
  }
  if (whiteTex != 0) {
    glDeleteTextures(1, &whiteTex);
  }
}

std::array<float, 3> OkPixelPass::outlineColorFor(const Settings &settings) {
  if (settings.outlineFromPalette && settings.palette.getSize() > 0) {
    return settings.palette.getColor(settings.palette.darkest());
  }
  return settings.outlineColor;
}

bool OkPixelPass::ensurePrograms() {
  if (surfaceProgram != 0 && resolveProgram != 0) {
    return true;
  }
  if (surfaceProgram == 0) {
    surfaceProgram = OkShader::createProgram(
        OkAssets::loadShaderSource("world.vert.glsl"),
        OkAssets::loadShaderSource("pixel_surface.frag.glsl"));
  }
  if (resolveProgram == 0) {
    resolveProgram = OkShader::createProgram(
        OkAssets::loadShaderSource("post.vert.glsl"),
        OkAssets::loadShaderSource("pixel_resolve.frag.glsl"));
  }
  if (quadVao == 0) {
    glGenVertexArrays(1, &quadVao);  // the full-screen triangle needs none
  }
  if (nearestSampler == 0) {
    // Over the texture's own filter while the surfaces are drawn: a
    // palette atlas read between two cells must give one of them, not
    // their mix. Wrapped as the engine's textures are.
    glGenSamplers(1, &nearestSampler);
    glSamplerParameteri(nearestSampler, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glSamplerParameteri(nearestSampler, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glSamplerParameteri(nearestSampler, GL_TEXTURE_WRAP_S, GL_REPEAT);
    glSamplerParameteri(nearestSampler, GL_TEXTURE_WRAP_T, GL_REPEAT);
  }
  if (whiteTex == 0) {
    // Texture 0 is no texture at all: sampled, the driver says it is
    // "unloadable" and reads zero. White is what an untextured material
    // multiplies by, so it changes nothing it is read for.
    GLint previous = 0;
    glGetIntegerv(GL_TEXTURE_BINDING_2D, &previous);
    whiteTex = makeTexture(GL_RGBA8, GL_RGBA, GL_UNSIGNED_BYTE, 1, 1);
    std::array<unsigned char, 4> white = {255, 255, 255, 255};
    glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE,
                    white.data());
    glBindTexture(GL_TEXTURE_2D, static_cast<GLuint>(previous));
  }
  if (surfaceProgram == 0 || resolveProgram == 0) {
    OkLogger::error("PixelPass", "The pixel pass shaders did not build");
    return false;
  }
  return true;
}

void OkPixelPass::releaseBuffers() {
  if (framebuffer != 0) {
    glDeleteFramebuffers(1, &framebuffer);
    framebuffer = 0;
  }
  std::array<GLuint, 3> textures = {albedoTex, normalIdTex, depthTex};
  for (size_t i = 0; i < textures.size(); i++) {
    if (textures[i] != 0) {
      glDeleteTextures(1, &textures[i]);
    }
  }
  albedoTex   = 0;
  normalIdTex = 0;
  depthTex    = 0;
  if (depthBuffer != 0) {
    glDeleteRenderbuffers(1, &depthBuffer);
    depthBuffer = 0;
  }
  width  = 0;
  height = 0;
}

bool OkPixelPass::ensureBuffers(int newWidth, int newHeight) {
  if (framebuffer != 0 && newWidth == width && newHeight == height) {
    return true;
  }
  releaseBuffers();
  GLint previous = 0;
  glGetIntegerv(GL_FRAMEBUFFER_BINDING, &previous);
  // Made on whichever unit is active: what the caller had there stays.
  GLint previousTexture = 0;
  glGetIntegerv(GL_TEXTURE_BINDING_2D, &previousTexture);
  albedoTex =
      makeTexture(GL_RGBA8, GL_RGBA, GL_UNSIGNED_BYTE, newWidth, newHeight);
  normalIdTex = makeTexture(GL_RGBA16F, GL_RGBA, GL_FLOAT, newWidth, newHeight);
  depthTex    = makeTexture(GL_R32F, GL_RED, GL_FLOAT, newWidth, newHeight);
  glBindTexture(GL_TEXTURE_2D, static_cast<GLuint>(previousTexture));
  glGenRenderbuffers(1, &depthBuffer);
  glBindRenderbuffer(GL_RENDERBUFFER, depthBuffer);
  glRenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH_COMPONENT24, newWidth,
                        newHeight);
  glBindRenderbuffer(GL_RENDERBUFFER, 0);
  glGenFramebuffers(1, &framebuffer);
  glBindFramebuffer(GL_FRAMEBUFFER, framebuffer);
  glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D,
                         albedoTex, 0);
  glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT1, GL_TEXTURE_2D,
                         normalIdTex, 0);
  glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT2, GL_TEXTURE_2D,
                         depthTex, 0);
  glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT,
                            GL_RENDERBUFFER, depthBuffer);
  std::array<GLenum, 3> drawBuffers = {
      GL_COLOR_ATTACHMENT0,
      GL_COLOR_ATTACHMENT1,
      GL_COLOR_ATTACHMENT2,
  };
  glDrawBuffers(static_cast<GLsizei>(drawBuffers.size()), drawBuffers.data());
  GLenum status = glCheckFramebufferStatus(GL_FRAMEBUFFER);
  glBindFramebuffer(GL_FRAMEBUFFER, static_cast<GLuint>(previous));
  if (status != GL_FRAMEBUFFER_COMPLETE) {
    OkLogger::error("PixelPass", "Incomplete framebuffer (status " +
                                     std::to_string(static_cast<int>(status)) +
                                     ")");
    releaseBuffers();
    return false;
  }
  width  = newWidth;
  height = newHeight;
  return true;
}

bool OkPixelPass::render(OkRenderTarget &target, const float *viewMatrix,
                         const float *projMatrix, OkObject *const *objects,
                         size_t count, const Settings &settings) {
  if (!target.isValid() || viewMatrix == nullptr || projMatrix == nullptr ||
      (objects == nullptr && count > 0)) {
    return false;
  }
  if (!ensurePrograms() ||
      !ensureBuffers(target.getWidth(), target.getHeight())) {
    return false;
  }

  // Everything touched is borrowed from whoever called, and goes back.
  const OkFrustum *previousFrustum = OkFrustum::getActive();
  GLint            previousProgram = 0;
  glGetIntegerv(GL_CURRENT_PROGRAM, &previousProgram);
  GLint previousFramebuffer = 0;
  glGetIntegerv(GL_FRAMEBUFFER_BINDING, &previousFramebuffer);
  std::array<GLint, 4> previousViewport;
  glGetIntegerv(GL_VIEWPORT, previousViewport.data());
  GLboolean previousDepthTest = glIsEnabled(GL_DEPTH_TEST);
  GLboolean previousCull      = glIsEnabled(GL_CULL_FACE);
  GLboolean previousBlend     = glIsEnabled(GL_BLEND);
  GLboolean previousScissor   = glIsEnabled(GL_SCISSOR_TEST);
  GLint     previousVao       = 0;
  glGetIntegerv(GL_VERTEX_ARRAY_BINDING, &previousVao);
  GLboolean previousDepthMask = GL_TRUE;
  glGetBooleanv(GL_DEPTH_WRITEMASK, &previousDepthMask);
  GLint previousDepthFunc = GL_LESS;
  glGetIntegerv(GL_DEPTH_FUNC, &previousDepthFunc);
  GLint previousActiveUnit = GL_TEXTURE0;
  glGetIntegerv(GL_ACTIVE_TEXTURE, &previousActiveUnit);
  // The textures on the three units the resolve stage binds, and the
  // sampler on the one the surfaces are read through.
  std::array<GLint, 3> previousTextures = {0, 0, 0};
  for (int unit = 0; unit < 3; unit++) {
    glActiveTexture(static_cast<GLenum>(GL_TEXTURE0 + unit));
    glGetIntegerv(GL_TEXTURE_BINDING_2D,
                  &previousTextures[static_cast<size_t>(unit)]);
  }
  glActiveTexture(GL_TEXTURE0);
  GLint previousSampler = 0;
  glGetIntegerv(GL_SAMPLER_BINDING, &previousSampler);
  std::array<float, MATRIX_FLOATS> previousView;
  std::memcpy(previousView.data(), OkItem::getPassView(),
              sizeof(float) * MATRIX_FLOATS);
  // A sprite is not a debugging view: no wireframe overlay in it.
  bool previousWireframe = OkConfig::getBool("graphics.wireframe");
  OkConfig::setBool("graphics.wireframe", false);
  OkFrustum::setActive(nullptr);
  // Every material solid: blending would mix the normal and id target
  // with its clear value, and a pane left out of the depth buffer would
  // have its pixels taken by whatever is behind it.
  bool previousOpaque = OkItem::inOpaquePass();
  OkItem::setOpaquePass(true);
  // What an untextured material binds while the surfaces are drawn.
  unsigned int previousWhite = OkItem::getPassWhiteTexture();
  OkItem::setPassWhiteTexture(whiteTex);

  // 1. What every pixel is.
  glBindFramebuffer(GL_FRAMEBUFFER, framebuffer);
  glViewport(0, 0, width, height);
  // The whole target, clears included, whatever the caller was cutting
  // to.
  glDisable(GL_SCISSOR_TEST);
  std::array<GLfloat, 4> empty  = {0.0f, 0.0f, 0.0f, 0.0f};
  std::array<GLfloat, 4> beyond = {FAR_DEPTH, 0.0f, 0.0f, 0.0f};
  glClearBufferfv(GL_COLOR, 0, empty.data());
  glClearBufferfv(GL_COLOR, 1, empty.data());
  glClearBufferfv(GL_COLOR, 2, beyond.data());
  glDepthMask(GL_TRUE);
  glClear(GL_DEPTH_BUFFER_BIT);
  glEnable(GL_DEPTH_TEST);
  glDepthFunc(GL_LESS);
  glDisable(GL_BLEND);
  // Both sides: one object, nothing to gain from culling, and a hole
  // wherever an exporter wound a face the other way round.
  glDisable(GL_CULL_FACE);
  glUseProgram(surfaceProgram);
  glUniformMatrix4fv(glGetUniformLocation(surfaceProgram, "view"), 1, GL_FALSE,
                     viewMatrix);
  glUniformMatrix4fv(glGetUniformLocation(surfaceProgram, "projection"), 1,
                     GL_FALSE, projMatrix);
  OkItem::setPassView(viewMatrix);
  setInt(surfaceProgram, "instanced", 0);
  setInt(surfaceProgram, "skinned", 0);
  setFloat(surfaceProgram, "lightingOn", 0.0f);
  setInt(surfaceProgram, "texture0", 0);
  glBindSampler(0, nearestSampler);
  glActiveTexture(GL_TEXTURE0);
  glBindTexture(GL_TEXTURE_2D, whiteTex);
  GLint idLoc = glGetUniformLocation(surfaceProgram, "pixelObjectId");
  int   limit = MAX_OBJECTS;
  for (size_t i = 0; i < count; i++) {
    if (objects[i] == nullptr) {
      continue;
    }
    int id = std::min(static_cast<int>(i) + 1, limit);
    if (idLoc != -1) {
      glUniform1f(idLoc, static_cast<float>(id));
    }
    // Again for every object: a textured item ends by binding texture 0.
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, whiteTex);
    objects[i]->draw();
  }
  OkItem::setOpaquePass(previousOpaque);
  OkItem::setPassWhiteTexture(previousWhite);
  glBindSampler(0, static_cast<GLuint>(previousSampler));

  // 2. How every pixel of the target is coloured.
  glBindFramebuffer(GL_FRAMEBUFFER, static_cast<GLuint>(previousFramebuffer));
  glViewport(previousViewport[0], previousViewport[1], previousViewport[2],
             previousViewport[3]);
  target.bind();
  glDisable(GL_DEPTH_TEST);
  glDisable(GL_BLEND);
  glUseProgram(resolveProgram);
  glActiveTexture(GL_TEXTURE0);
  glBindTexture(GL_TEXTURE_2D, albedoTex);
  glActiveTexture(GL_TEXTURE1);
  glBindTexture(GL_TEXTURE_2D, normalIdTex);
  glActiveTexture(GL_TEXTURE2);
  glBindTexture(GL_TEXTURE_2D, depthTex);
  setInt(resolveProgram, "albedoTex", 0);
  setInt(resolveProgram, "normalIdTex", 1);
  setInt(resolveProgram, "depthTex", 2);
  // A light that travels nowhere would light by a NaN: the default one.
  std::array<float, 3> key = settings.keyDirection;
  // Written as "not at least" so that a NaN, which compares false with
  // everything, falls back too.
  float keyLength2 = key[0] * key[0] + key[1] * key[1] + key[2] * key[2];
  if (!(keyLength2 >= NO_DIRECTION)) {
    key = Settings().keyDirection;
  }
  setVec3(resolveProgram, "keyDirection", key);
  setVec3(resolveProgram, "keyColor", settings.keyColor);
  setFloat(resolveProgram, "ambient",
           std::min(std::max(settings.ambient, 0.0f), 1.0f));
  setInt(resolveProgram, "bands", std::max(settings.bands, 1));
  setInt(resolveProgram, "outlineOn", settings.outline ? 1 : 0);
  setInt(resolveProgram, "interiorEdges", settings.interiorEdges ? 1 : 0);
  setVec3(resolveProgram, "outlineColor", outlineColorFor(settings));
  setFloat(resolveProgram, "depthEdge", settings.depthEdge);
  int                paletteSize = settings.palette.getSize();
  std::vector<float> colors;
  for (int i = 0; i < paletteSize; i++) {
    const std::array<float, 3> &c = settings.palette.getColor(i);
    colors.push_back(c[0]);
    colors.push_back(c[1]);
    colors.push_back(c[2]);
  }
  setInt(resolveProgram, "paletteSize", paletteSize);
  int outlineIndex = -1;
  if (settings.outline && settings.outlineFromPalette &&
      settings.reserveOutline && paletteSize > 1) {
    outlineIndex = settings.palette.darkest();
  }
  setInt(resolveProgram, "outlineIndex", outlineIndex);
  setInt(resolveProgram, "thinKeepsColor", settings.thinKeepsColor ? 1 : 0);
  setInt(resolveProgram, "stage", static_cast<int>(settings.stage));
  setInt(resolveProgram, "onlyObject",
         std::min(std::max(settings.onlyObject, 0), MAX_OBJECTS));
  GLint paletteLoc = glGetUniformLocation(resolveProgram, "palette");
  if (paletteLoc != -1 && paletteSize > 0) {
    glUniform3fv(paletteLoc, paletteSize, colors.data());
  }
  glBindVertexArray(quadVao);
  glDrawArrays(GL_TRIANGLES, 0, 3);
  glBindVertexArray(static_cast<GLuint>(previousVao));
  target.unbind();

  // Put it all back.
  for (int unit = 2; unit >= 0; unit--) {
    glActiveTexture(static_cast<GLenum>(GL_TEXTURE0 + unit));
    glBindTexture(
        GL_TEXTURE_2D,
        static_cast<GLuint>(previousTextures[static_cast<size_t>(unit)]));
  }
  glActiveTexture(static_cast<GLenum>(previousActiveUnit));
  glDepthFunc(static_cast<GLenum>(previousDepthFunc));
  OkConfig::setBool("graphics.wireframe", previousWireframe);
  OkFrustum::setActive(previousFrustum);
  OkItem::setPassView(previousView.data());
  glUseProgram(static_cast<GLuint>(previousProgram));
  glDepthMask(previousDepthMask);
  if (previousDepthTest == GL_TRUE) {
    glEnable(GL_DEPTH_TEST);
  } else {
    glDisable(GL_DEPTH_TEST);
  }
  if (previousCull == GL_TRUE) {
    glEnable(GL_CULL_FACE);
  }
  if (previousBlend == GL_TRUE) {
    glEnable(GL_BLEND);
  }
  if (previousScissor == GL_TRUE) {
    glEnable(GL_SCISSOR_TEST);
  }
  return true;
}
