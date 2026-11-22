#include "billboard.hpp"
#include <array>

#include "../core/core.hpp"
#include <algorithm>
#include <cmath>

// Quad geometry shared with the OkItem base constructor. OkItem copies
// the arrays, so returning pointers to these static scratch buffers is
// safe (the engine constructs items from the main thread only).
// Four corners, each x, y, z plus texture u, v, and the two triangles
// that span them.
static const long QUAD_FLOATS  = 20;
static const long QUAD_INDICES = 6;

static float *_quadVertexData(float width, float height) {
  static std::array<float, QUAD_FLOATS> verts;
  float                                 hw = width * 0.5f;
  float                                 hh = height * 0.5f;
  // x, y, z, u, v (stride 5); the visible face looks toward local +Z
  verts = {-hw, -hh, 0.0f, 0.0f, 0.0f,   //
           hw,  -hh, 0.0f, 1.0f, 0.0f,   //
           hw,  hh,  0.0f, 1.0f, 1.0f,   //
           -hw, hh,  0.0f, 0.0f, 1.0f};  //
  return verts.data();
}

static unsigned int *_quadIndexData() {
  static std::array<unsigned int, QUAD_INDICES> idx = {0, 1, 2, 0, 2, 3};
  return idx.data();
}

OkBillboard::OkBillboard(const std::string &name, float width, float height)
    : OkItem(name, _quadVertexData(width, height), QUAD_FLOATS,
             _quadIndexData(), QUAD_INDICES) {
  proximityFade = 0.0f;
  baseAlpha     = 1.0f;
  cameraOffset  = 0.0f;
  anchor[0]     = 0.0f;
  anchor[1]     = 0.0f;
  anchor[2]     = 0.0f;
  applied[0]    = 0.0f;
  applied[1]    = 0.0f;
  applied[2]    = 0.0f;
  anchorValid   = false;
}

/**
 * @brief Re-orient the quad toward the active camera.
 *
 * View-plane alignment: copying the camera's pitch and yaw points the
 * quad's +Z straight back at the camera plane (the +Z axis of a
 * rotation equals the negated forward vector of the same angles) and
 * keeps the content aligned with the screen at every angle.
 * Position-based facing turns degenerate right under a top-down
 * camera: the horizontal component vanishes and the roll of the label
 * becomes arbitrary. Runs every frame; the camera has already been
 * stepped for this frame when the scene steps its objects.
 */
void OkBillboard::stepSelf(float dt) {
  (void)dt;
  OkCamera *cam = OkCore::getCamera();
  if (cam == nullptr) {
    return;
  }
  // The camera's rotation is a world one, and so is the facing it gives:
  // under a turned parent a local one would be turned twice.
  const OkRotation &cr = cam->getRotation();
  setWorldRotation(OkRotation(cr.getPitch(), cr.getYaw(), 0.0f));

  // Camera offset (see setCameraOffset): pull the quad toward the
  // camera along the view ray. The anchor is captured the first time,
  // so the offset is recomputed from it every frame instead of
  // accumulating (which would send the quad flying at the lens).
  //
  // The anchor and the position last written are LOCAL, what the
  // caller's setPosition sets, and compared as such: a parent that
  // moves carries the anchor along and is not taken for the caller
  // moving the billboard. The offset itself is worked in the world,
  // where the camera is.
  if (cameraOffset > 0.0f) {
    // Re-anchor whenever the caller moved us (the current position is
    // not the one we wrote last frame), so setPosition keeps meaning
    // "the anchor" for the owner of the billboard.
    if (!anchorValid || std::fabs(position.x() - applied[0]) > 1e-4f ||
        std::fabs(position.y() - applied[1]) > 1e-4f ||
        std::fabs(position.z() - applied[2]) > 1e-4f) {
      anchor[0]   = position.x();
      anchor[1]   = position.y();
      anchor[2]   = position.z();
      anchorValid = true;
    }
    OkPoint a  = anchorInWorld();
    OkPoint c  = cam->getPosition();
    float   dx = c.x() - a.x();
    float   dy = c.y() - a.y();
    float   dz = c.z() - a.z();
    float   d  = std::sqrt(dx * dx + dy * dy + dz * dz);
    if (d > 1e-4f) {
      float k = cameraOffset / d;
      setWorldPosition(OkPoint(a.x() + dx * k, a.y() + dy * k, a.z() + dz * k));
      applied[0] = position.x();
      applied[1] = position.y();
      applied[2] = position.z();
    }
  }

  // Proximity fade (see setProximityFade): modulate the tint alpha by
  // the camera distance so a quad near the lens vanishes instead of
  // filling the screen.
  if (proximityFade > 0.0f) {
    OkPoint p  = anchorValid ? anchorInWorld() : getPosition();
    OkPoint c  = cam->getPosition();
    float   dx = p.x() - c.x();
    float   dy = p.y() - c.y();
    float   dz = p.z() - c.z();
    float   d  = std::sqrt(dx * dx + dy * dy + dz * dz);
    float   f  = (d - proximityFade) / proximityFade;  // 0 at near, 1 at 2x
    f          = std::max(f, 0.0f);
    f          = std::min(f, 1.0f);
    material.tint[3] = baseAlpha * f;
  }
}

/**
 * @brief Where the anchor (a local position) is in the world.
 *
 * Unparented the anchor itself, exactly.
 */
OkPoint OkBillboard::anchorInWorld() const {
  OkPoint local(anchor[0], anchor[1], anchor[2]);
  if (getParent() == nullptr) {
    return local;
  }
  glm::vec4 world =
      getParent()->getTransformMatrix() * glm::vec4(local.toVec3(), 1.0f);
  return OkPoint(world.x, world.y, world.z);
}

/**
 * @brief Rotation that points a +Z-facing quad at `from` toward `to`.
 *
 * The local +Z axis of a rotated object is
 * (sin(yaw)cos(pitch), -sin(pitch), cos(yaw)cos(pitch))
 * (third column of OkRotation::_updateMatrix), so solving
 * +Z = normalize(to - from) gives pitch and yaw directly. Roll is 0.
 */
OkRotation OkBillboard::facingRotation(const OkPoint &from, const OkPoint &to) {
  float dx = to.x() - from.x();
  float dy = to.y() - from.y();
  float dz = to.z() - from.z();
  float dl = std::sqrt(dx * dx + dy * dy + dz * dz);
  if (dl < 1e-6f) {
    return OkRotation();
  }
  float pitch = std::asin(-dy / dl);
  float yaw   = std::atan2(dx, dz);
  return OkRotation(pitch, yaw, 0.0f);
}
