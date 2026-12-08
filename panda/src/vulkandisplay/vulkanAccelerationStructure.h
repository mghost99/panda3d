/**
 * PANDA 3D SOFTWARE
 * Copyright (c) Carnegie Mellon University.  All rights reserved.
 *
 * All use of this software is subject to the terms of the revised BSD
 * license.  You should have received a copy of this license along
 * with this source code in a file named "LICENSE."
 *
 * @file vulkanAccelerationStructure.h
 * @author mghost99
 * @date 2026-12-08
 */

#ifndef VULKANACCELERATIONSTRUCTURE_H
#define VULKANACCELERATIONSTRUCTURE_H

#include "config_vulkandisplay.h"
#include "typedReferenceCount.h"

/**
 * Wraps an acceleration structure created by application code, so that it can
 * be passed to an accelerationStructureEXT shader parameter, using:
 *
 *   np.set_shader_input(name, new ParamTypedRefCount(as))
 *
 * The handle may be replaced at any time; the new handle is bound from the
 * next frame on.  The application remains responsible for destroying it.
 */
class EXPCL_VULKANDISPLAY VulkanAccelerationStructure : public TypedReferenceCount {
public:
  INLINE explicit VulkanAccelerationStructure(VkAccelerationStructureKHR handle = VK_NULL_HANDLE);

  INLINE void set_handle(VkAccelerationStructureKHR handle);
  INLINE VkAccelerationStructureKHR get_handle() const;

private:
  VkAccelerationStructureKHR _handle;

public:
  static TypeHandle get_class_type() {
    return _type_handle;
  }
  static void init_type() {
    TypedReferenceCount::init_type();
    register_type(_type_handle, "VulkanAccelerationStructure",
                  TypedReferenceCount::get_class_type());
  }
  virtual TypeHandle get_type() const override {
    return get_class_type();
  }
  virtual TypeHandle force_init_type() override {init_type(); return get_class_type();}

private:
  static TypeHandle _type_handle;
};

#include "vulkanAccelerationStructure.I"

#endif
