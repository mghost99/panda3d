/**
 * PANDA 3D SOFTWARE
 * Copyright (c) Carnegie Mellon University.  All rights reserved.
 *
 * All use of this software is subject to the terms of the revised BSD
 * license.  You should have received a copy of this license along
 * with this source code in a file named "LICENSE."
 *
 * @file vulkanRayTracingScene.I
 * @author mghost99
 * @date 2026-12-08
 */

/**
 * Returns true if this object holds the acceleration structures of the given
 * scene.  This is false if the scene it was created for has been deleted, even
 * if a new scene was allocated at the same address.
 */
INLINE bool VulkanRayTracingSceneData::
is_scene(const RayTracingScene *scene) const {
  return !_scene.was_deleted() && _scene.p() == scene;
}

/**
 * Returns true if the scene this object was created for has been deleted.
 */
INLINE bool VulkanRayTracingSceneData::
is_orphaned() const {
  return _scene.was_deleted();
}

/**
 * Returns the GSG frame number in which the acceleration structures were last
 * used.
 */
INLINE uint64_t VulkanRayTracingSceneData::
get_last_use_frame() const {
  return _last_use_frame;
}
