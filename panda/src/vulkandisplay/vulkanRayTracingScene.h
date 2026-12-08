/**
 * PANDA 3D SOFTWARE
 * Copyright (c) Carnegie Mellon University.  All rights reserved.
 *
 * All use of this software is subject to the terms of the revised BSD
 * license.  You should have received a copy of this license along
 * with this source code in a file named "LICENSE."
 *
 * @file vulkanRayTracingScene.h
 * @author mghost99
 * @date 2026-12-08
 */

#ifndef VULKANRAYTRACINGSCENE_H
#define VULKANRAYTRACINGSCENE_H

#include "config_vulkandisplay.h"
#include "rayTracingScene.h"
#include "weakPointerTo.h"
#include "pmap.h"
#include "pvector.h"

#include <initializer_list>

class VulkanGraphicsStateGuardian;

/**
 * Holds the acceleration structures of a RayTracingScene: a bottom-level
 * acceleration structure for each geometry, which is only rebuilt when the
 * geometry changes, or refitted in place when only its animated vertices
 * moved, and a top-level acceleration structure over the instances, which is
 * rebuilt in place when the instances change.  The builds
 * are recorded into the GSG's transfer command buffer, which is executed
 * before the frame's rendering commands, so that any shader stage can trace
 * rays against the scene.  These objects are owned by the GSG.
 */
class VulkanRayTracingSceneData {
public:
  struct Buffer {
    VkBuffer _buffer = VK_NULL_HANDLE;
    VkDeviceMemory _memory = VK_NULL_HANDLE;
    VkDeviceAddress _address = 0;
    VkDeviceSize _size = 0;
    void *_map = nullptr;
  };
  struct Blas {
    unsigned int _version = 0;
    unsigned int _vertex_version = 0;
    // The number of refits since the last full build, for an animated
    // geometry; zero if the structure cannot be refitted.
    unsigned int _num_refits = 0;
    bool _animated = false;
    VkDeviceSize _build_scratch_size = 0;
    VkDeviceSize _update_scratch_size = 0;
    VkAccelerationStructureKHR _as = VK_NULL_HANDLE;
    VkDeviceAddress _address = 0;
    Buffer _positions, _storage;
  };
  // Objects that were replaced, to be destroyed once the frame that last
  // used them has finished.
  struct Garbage {
    uint64_t _frame;
    VkAccelerationStructureKHR _as;
    pvector<Buffer> _buffers;
  };

  VulkanRayTracingSceneData(VulkanGraphicsStateGuardian *gsg, RayTracingScene *scene);
  ~VulkanRayTracingSceneData();

  VkAccelerationStructureKHR update(RayTracingScene *scene, int clock_frame);
  void destroy();

  INLINE bool is_scene(const RayTracingScene *scene) const;
  INLINE bool is_orphaned() const;
  INLINE uint64_t get_last_use_frame() const;

private:
  bool make_buffer(VkDeviceSize size, VkBufferUsageFlags usage, bool host, Buffer &b);
  void free_buffer(Buffer &b);
  void retire(VkAccelerationStructureKHR as, std::initializer_list<Buffer> buffers);
  void collect(bool all);
  void upload(VkCommandBuffer cmd, const Buffer &b, const void *data, VkDeviceSize size);
  bool ensure_scratch(VkDeviceSize size);
  void barrier(VkCommandBuffer cmd, VkPipelineStageFlags2 src_stage, VkAccessFlags2 src_access,
               VkPipelineStageFlags2 dst_stage, VkAccessFlags2 dst_access);

  VulkanGraphicsStateGuardian *_gsg;
  WPT(RayTracingScene) _scene;
  VkDevice _device;
  VkPhysicalDeviceMemoryProperties _mem_props;
  VkDeviceSize _scratch_align;
  PFN_vkGetAccelerationStructureBuildSizesKHR _get_build_sizes;
  PFN_vkCreateAccelerationStructureKHR _create_as;
  PFN_vkDestroyAccelerationStructureKHR _destroy_as;
  PFN_vkCmdBuildAccelerationStructuresKHR _cmd_build_as;
  PFN_vkGetAccelerationStructureDeviceAddressKHR _get_as_address;

  pmap<unsigned int, Blas> _blas;
  Buffer _scratch;
  Buffer _instances;
  size_t _instance_capacity = 0;
  Buffer _tlas_storage;
  VkAccelerationStructureKHR _tlas = VK_NULL_HANDLE;
  UpdateSeq _built_geometry_seq, _built_instance_seq, _built_vertex_seq;
  int _last_clock_frame = -1;
  uint64_t _last_use_frame = 0;
  pvector<Garbage> _garbage;
  bool _ok;
};

#include "vulkanRayTracingScene.I"

#endif
