/**
 * PANDA 3D SOFTWARE
 * Copyright (c) Carnegie Mellon University.  All rights reserved.
 *
 * All use of this software is subject to the terms of the revised BSD
 * license.  You should have received a copy of this license along
 * with this source code in a file named "LICENSE."
 *
 * @file vulkanAccelerationStructure.I
 * @author mghost99
 * @date 2026-12-08
 */

/**
 *
 */
INLINE VulkanAccelerationStructure::
VulkanAccelerationStructure(VkAccelerationStructureKHR handle) :
  _handle(handle) {
}

/**
 * Replaces the wrapped acceleration structure handle.
 */
INLINE void VulkanAccelerationStructure::
set_handle(VkAccelerationStructureKHR handle) {
  _handle = handle;
}

/**
 * Returns the wrapped acceleration structure handle.
 */
INLINE VkAccelerationStructureKHR VulkanAccelerationStructure::
get_handle() const {
  return _handle;
}
