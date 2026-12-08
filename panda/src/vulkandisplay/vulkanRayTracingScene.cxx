/**
 * PANDA 3D SOFTWARE
 * Copyright (c) Carnegie Mellon University.  All rights reserved.
 *
 * All use of this software is subject to the terms of the revised BSD
 * license.  You should have received a copy of this license along
 * with this source code in a file named "LICENSE."
 *
 * @file vulkanRayTracingScene.cxx
 * @author mghost99
 * @date 2026-12-08
 */

#include "vulkanRayTracingScene.h"
#include "vulkanGraphicsStateGuardian.h"
#include "vulkanGraphicsPipe.h"

#include <algorithm>
#include <cstring>

/**
 * Rounds the given address up to a multiple of the given alignment.
 */
static VkDeviceAddress
align_up(VkDeviceAddress address, VkDeviceSize alignment) {
  return (address + alignment - 1) / alignment * alignment;
}

/**
 *
 */
VulkanRayTracingSceneData::
VulkanRayTracingSceneData(VulkanGraphicsStateGuardian *gsg, RayTracingScene *scene) :
  _gsg(gsg),
  _scene(scene),
  _device(gsg->_device),
  _scratch_align(256),
  _ok(false)
{
  VkPhysicalDevice gpu = gsg->get_vk_physical_device();
  vkGetPhysicalDeviceMemoryProperties(gpu, &_mem_props);
  VkPhysicalDeviceAccelerationStructurePropertiesKHR asp = {
    VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ACCELERATION_STRUCTURE_PROPERTIES_KHR};
  VkPhysicalDeviceProperties2 p2 = {VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2, &asp};
  vkGetPhysicalDeviceProperties2(gpu, &p2);
  _scratch_align = std::max<VkDeviceSize>(asp.minAccelerationStructureScratchOffsetAlignment, 1);

  auto load = [&](const char *name) { return vkGetDeviceProcAddr(_device, name); };
  _get_build_sizes = (PFN_vkGetAccelerationStructureBuildSizesKHR)load("vkGetAccelerationStructureBuildSizesKHR");
  _create_as = (PFN_vkCreateAccelerationStructureKHR)load("vkCreateAccelerationStructureKHR");
  _destroy_as = (PFN_vkDestroyAccelerationStructureKHR)load("vkDestroyAccelerationStructureKHR");
  _cmd_build_as = (PFN_vkCmdBuildAccelerationStructuresKHR)load("vkCmdBuildAccelerationStructuresKHR");
  _get_as_address = (PFN_vkGetAccelerationStructureDeviceAddressKHR)load("vkGetAccelerationStructureDeviceAddressKHR");
  _ok = gsg->supports_ray_query() && _get_build_sizes && _create_as && _destroy_as && _cmd_build_as && _get_as_address;
  if (!_ok) {
    vulkandisplay_cat.error()
      << "Using a RayTracingScene requires vulkan-ray-tracing to be enabled on "
         "a device that supports ray queries.\n";
  }
}

/**
 *
 */
VulkanRayTracingSceneData::
~VulkanRayTracingSceneData() {
  destroy();
}

/**
 * Destroys all the acceleration structures and buffers.  The device must not
 * be using them any more.
 */
void VulkanRayTracingSceneData::
destroy() {
  if (_device == VK_NULL_HANDLE) {
    return;
  }
  collect(true);
  for (auto &it : _blas) {
    if (it.second._as != VK_NULL_HANDLE) {
      _destroy_as(_device, it.second._as, nullptr);
    }
    free_buffer(it.second._positions);
    free_buffer(it.second._storage);
  }
  _blas.clear();
  if (_tlas != VK_NULL_HANDLE) {
    _destroy_as(_device, _tlas, nullptr);
    _tlas = VK_NULL_HANDLE;
  }
  free_buffer(_tlas_storage);
  free_buffer(_instances);
  free_buffer(_scratch);
  _device = VK_NULL_HANDLE;
}

/**
 * Creates a buffer with a device address, in host-visible memory that stays
 * mapped if host is true, or in device-local memory otherwise.
 */
bool VulkanRayTracingSceneData::
make_buffer(VkDeviceSize size, VkBufferUsageFlags usage, bool host, Buffer &b) {
  VkBufferCreateInfo bi = {VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
  bi.size = std::max<VkDeviceSize>(size, 16);
  bi.usage = usage | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT;
  bi.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
  if (vkCreateBuffer(_device, &bi, nullptr, &b._buffer) != VK_SUCCESS) {
    return false;
  }
  VkMemoryRequirements req;
  vkGetBufferMemoryRequirements(_device, b._buffer, &req);
  VkMemoryPropertyFlags want = host
    ? (VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT)
    : VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT;
  uint32_t type = UINT32_MAX;
  for (uint32_t i = 0; i < _mem_props.memoryTypeCount && type == UINT32_MAX; ++i) {
    if ((req.memoryTypeBits & (1u << i)) && (_mem_props.memoryTypes[i].propertyFlags & want) == want) {
      type = i;
    }
  }
  if (type == UINT32_MAX) {
    vkDestroyBuffer(_device, b._buffer, nullptr);
    b = Buffer();
    return false;
  }
  VkMemoryAllocateFlagsInfo fi = {VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_FLAGS_INFO};
  fi.flags = VK_MEMORY_ALLOCATE_DEVICE_ADDRESS_BIT;
  VkMemoryAllocateInfo ai = {VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
  ai.pNext = &fi;
  ai.allocationSize = req.size;
  ai.memoryTypeIndex = type;
  if (vkAllocateMemory(_device, &ai, nullptr, &b._memory) != VK_SUCCESS) {
    vkDestroyBuffer(_device, b._buffer, nullptr);
    b = Buffer();
    return false;
  }
  vkBindBufferMemory(_device, b._buffer, b._memory, 0);
  if (host) {
    vkMapMemory(_device, b._memory, 0, VK_WHOLE_SIZE, 0, &b._map);
  }
  VkBufferDeviceAddressInfo ad = {VK_STRUCTURE_TYPE_BUFFER_DEVICE_ADDRESS_INFO};
  ad.buffer = b._buffer;
  b._address = vkGetBufferDeviceAddress(_device, &ad);
  b._size = bi.size;
  return true;
}

/**
 * Destroys a buffer created by make_buffer().
 */
void VulkanRayTracingSceneData::
free_buffer(Buffer &b) {
  if (b._buffer != VK_NULL_HANDLE) {
    vkDestroyBuffer(_device, b._buffer, nullptr);
  }
  if (b._memory != VK_NULL_HANDLE) {
    vkFreeMemory(_device, b._memory, nullptr);
  }
  b = Buffer();
}

/**
 * Schedules the given acceleration structure and buffers for destruction once
 * the current frame has finished.
 */
void VulkanRayTracingSceneData::
retire(VkAccelerationStructureKHR as, std::initializer_list<Buffer> buffers) {
  _garbage.push_back({_gsg->_frame_counter, as, pvector<Buffer>(buffers)});
}

/**
 * Destroys the objects passed to retire() whose frame has finished, or all of
 * them if all is true.
 */
void VulkanRayTracingSceneData::
collect(bool all) {
  auto it = _garbage.begin();
  while (it != _garbage.end()) {
    if (all || it->_frame <= _gsg->_last_finished_frame) {
      if (it->_as != VK_NULL_HANDLE) {
        _destroy_as(_device, it->_as, nullptr);
      }
      for (Buffer &b : it->_buffers) {
        free_buffer(b);
      }
      it = _garbage.erase(it);
    } else {
      ++it;
    }
  }
}

/**
 * Records commands that copy the given data into the given buffer, so that the
 * copy is ordered with respect to the other commands.  vkCmdUpdateBuffer is
 * limited to 64 KiB at a time.
 */
void VulkanRayTracingSceneData::
upload(VkCommandBuffer cmd, const Buffer &b, const void *data, VkDeviceSize size) {
  const unsigned char *src = (const unsigned char *)data;
  for (VkDeviceSize first = 0; first < size; first += 65536) {
    VkDeviceSize n = std::min<VkDeviceSize>(size - first, 65536);
    vkCmdUpdateBuffer(cmd, b._buffer, first, n, src + first);
  }
}

/**
 * Makes sure that the scratch buffer has room for a build with the given
 * scratch size.  Returns false if it could not be allocated.
 */
bool VulkanRayTracingSceneData::
ensure_scratch(VkDeviceSize size) {
  if (_scratch._size >= size + _scratch_align) {
    return true;
  }
  if (_scratch._buffer != VK_NULL_HANDLE) {
    retire(VK_NULL_HANDLE, {_scratch});
    _scratch = Buffer();
  }
  return make_buffer(std::max<VkDeviceSize>(size + _scratch_align, 1 << 20),
                     VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, false, _scratch);
}

/**
 * Records a global memory barrier.
 */
void VulkanRayTracingSceneData::
barrier(VkCommandBuffer cmd, VkPipelineStageFlags2 src_stage, VkAccessFlags2 src_access,
        VkPipelineStageFlags2 dst_stage, VkAccessFlags2 dst_access) {
  VkMemoryBarrier2 mb = {VK_STRUCTURE_TYPE_MEMORY_BARRIER_2};
  mb.srcStageMask = src_stage;
  mb.srcAccessMask = src_access;
  mb.dstStageMask = dst_stage;
  mb.dstAccessMask = dst_access;
  VkDependencyInfo di = {VK_STRUCTURE_TYPE_DEPENDENCY_INFO};
  di.memoryBarrierCount = 1;
  di.pMemoryBarriers = &mb;
  vkCmdPipelineBarrier2(cmd, &di);
}

/**
 * Brings the acceleration structures up to date with the scene, the first
 * time this is called in a frame, and returns the top-level acceleration
 * structure.  The builds are recorded into the GSG's transfer command buffer.
 */
VkAccelerationStructureKHR VulkanRayTracingSceneData::
update(RayTracingScene *scene, int clock_frame) {
  if (!_ok) {
    return VK_NULL_HANDLE;
  }
  _last_use_frame = _gsg->_frame_counter;
  if (clock_frame == _last_clock_frame && _tlas != VK_NULL_HANDLE) {
    return _tlas;
  }
  _last_clock_frame = clock_frame;
  collect(false);
  if (scene->get_last_update_frame() != clock_frame) {
    scene->update();
  }

  const bool geometry_changed = scene->get_geometry_seq() != _built_geometry_seq || _tlas == VK_NULL_HANDLE;
  const bool vertices_changed = scene->get_vertex_seq() != _built_vertex_seq;
  const bool instances_changed = scene->get_instance_seq() != _built_instance_seq ||
                                 geometry_changed || vertices_changed;
  if (!instances_changed) {
    return _tlas;
  }

  VulkanCommandBuffer &vcmd = _gsg->_transfer_cmd;
  vcmd.flush_barriers();
  VkCommandBuffer cmd = vcmd;
  const VkPipelineStageFlags2 build = VK_PIPELINE_STAGE_2_ACCELERATION_STRUCTURE_BUILD_BIT_KHR;
  const VkAccessFlags2 as_read = VK_ACCESS_2_ACCELERATION_STRUCTURE_READ_BIT_KHR;
  const VkAccessFlags2 as_write = VK_ACCESS_2_ACCELERATION_STRUCTURE_WRITE_BIT_KHR;
  // Make sure that earlier traces and builds are done with the buffers that
  // are about to be rewritten.
  barrier(cmd, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, as_read | as_write | VK_ACCESS_2_SHADER_READ_BIT,
          VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT | build, VK_ACCESS_2_TRANSFER_WRITE_BIT | as_read | as_write);

  const pvector<RayTracingScene::Geometry> &geoms = scene->get_geometries();
  int blas_builds = 0;
  int blas_updates = 0;
  if (geometry_changed || vertices_changed) {
    // Retire the BLASes of the geometries that were removed.
    for (auto it = _blas.begin(); geometry_changed && it != _blas.end();) {
      bool alive = std::any_of(geoms.begin(), geoms.end(),
                               [&](const RayTracingScene::Geometry &g) { return g._id == it->first; });
      if (!alive) {
        retire(it->second._as, {it->second._positions, it->second._storage});
        it = _blas.erase(it);
      } else {
        ++it;
      }
    }
    for (const RayTracingScene::Geometry &g : geoms) {
      if (g._positions.empty()) {
        continue;
      }
      Blas &b = _blas[g._id];
      if (b._as != VK_NULL_HANDLE && b._version == g._version) {
        if (!b._animated || b._vertex_version == g._vertex_version) {
          continue;
        }
        // Only the animated vertices moved.  Refit the structure in place,
        // which is much faster than building it, but every so often build it
        // again, since the quality of a refitted structure degrades as the
        // vertices move further from where they were at the last build.
        VkDeviceSize bytes = g._positions.size() * sizeof(LVecBase3f);
        upload(cmd, b._positions, g._positions.data(), bytes);
        barrier(cmd, VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT,
                build, VK_ACCESS_2_SHADER_READ_BIT | as_read);

        const bool refit = b._num_refits < 120;
        VkAccelerationStructureGeometryKHR geom = {VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_KHR};
        geom.geometryType = VK_GEOMETRY_TYPE_TRIANGLES_KHR;
        geom.flags = VK_GEOMETRY_OPAQUE_BIT_KHR;
        VkAccelerationStructureGeometryTrianglesDataKHR &tri = geom.geometry.triangles;
        tri.sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_TRIANGLES_DATA_KHR;
        tri.vertexFormat = VK_FORMAT_R32G32B32_SFLOAT;
        tri.vertexData.deviceAddress = b._positions._address;
        tri.vertexStride = sizeof(LVecBase3f);
        tri.maxVertex = (uint32_t)g._positions.size() - 1;
        tri.indexType = VK_INDEX_TYPE_NONE_KHR;
        uint32_t count = (uint32_t)g._positions.size() / 3;

        VkAccelerationStructureBuildGeometryInfoKHR bi = {VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_BUILD_GEOMETRY_INFO_KHR};
        bi.type = VK_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL_KHR;
        bi.flags = VK_BUILD_ACCELERATION_STRUCTURE_PREFER_FAST_TRACE_BIT_KHR |
                   VK_BUILD_ACCELERATION_STRUCTURE_ALLOW_UPDATE_BIT_KHR;
        bi.mode = refit ? VK_BUILD_ACCELERATION_STRUCTURE_MODE_UPDATE_KHR
                        : VK_BUILD_ACCELERATION_STRUCTURE_MODE_BUILD_KHR;
        bi.srcAccelerationStructure = refit ? b._as : VK_NULL_HANDLE;
        bi.dstAccelerationStructure = b._as;
        bi.geometryCount = 1;
        bi.pGeometries = &geom;
        if (!ensure_scratch(refit ? b._update_scratch_size : b._build_scratch_size)) {
          continue;
        }
        bi.scratchData.deviceAddress = align_up(_scratch._address, _scratch_align);
        VkAccelerationStructureBuildRangeInfoKHR range = {count, 0, 0, 0};
        const VkAccelerationStructureBuildRangeInfoKHR *ranges = &range;
        _cmd_build_as(cmd, 1, &bi, &ranges);
        barrier(cmd, build, as_write | as_read, build, as_write | as_read);
        b._vertex_version = g._vertex_version;
        b._num_refits = refit ? b._num_refits + 1 : 0;
        ++blas_updates;
        continue;
      }
      if (b._as != VK_NULL_HANDLE) {
        retire(b._as, {b._positions, b._storage});
        b = Blas();
      }
      b._version = g._version;
      b._vertex_version = g._vertex_version;
      b._animated = g._animated;
      VkDeviceSize bytes = g._positions.size() * sizeof(LVecBase3f);
      // The positions of animated geometry are rewritten while earlier frames
      // may still be using them, so they are copied in the command buffer
      // rather than through a mapping.
      if (!make_buffer(bytes, VK_BUFFER_USAGE_ACCELERATION_STRUCTURE_BUILD_INPUT_READ_ONLY_BIT_KHR |
                       (g._animated ? VK_BUFFER_USAGE_TRANSFER_DST_BIT : 0), !g._animated, b._positions)) {
        vulkandisplay_cat.error()
          << "Failed to allocate vertex buffer for acceleration structure.\n";
        _blas.erase(g._id);
        continue;
      }
      if (g._animated) {
        upload(cmd, b._positions, g._positions.data(), bytes);
        barrier(cmd, VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT,
                build, VK_ACCESS_2_SHADER_READ_BIT | as_read);
      } else {
        memcpy(b._positions._map, g._positions.data(), bytes);
      }

      VkAccelerationStructureGeometryKHR geom = {VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_KHR};
      geom.geometryType = VK_GEOMETRY_TYPE_TRIANGLES_KHR;
      geom.flags = VK_GEOMETRY_OPAQUE_BIT_KHR;
      VkAccelerationStructureGeometryTrianglesDataKHR &tri = geom.geometry.triangles;
      tri.sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_TRIANGLES_DATA_KHR;
      tri.vertexFormat = VK_FORMAT_R32G32B32_SFLOAT;
      tri.vertexData.deviceAddress = b._positions._address;
      tri.vertexStride = sizeof(LVecBase3f);
      tri.maxVertex = (uint32_t)g._positions.size() - 1;
      tri.indexType = VK_INDEX_TYPE_NONE_KHR;
      uint32_t count = (uint32_t)g._positions.size() / 3;

      VkAccelerationStructureBuildGeometryInfoKHR bi = {VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_BUILD_GEOMETRY_INFO_KHR};
      bi.type = VK_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL_KHR;
      bi.flags = VK_BUILD_ACCELERATION_STRUCTURE_PREFER_FAST_TRACE_BIT_KHR;
      if (g._animated) {
        bi.flags |= VK_BUILD_ACCELERATION_STRUCTURE_ALLOW_UPDATE_BIT_KHR;
      }
      bi.mode = VK_BUILD_ACCELERATION_STRUCTURE_MODE_BUILD_KHR;
      bi.geometryCount = 1;
      bi.pGeometries = &geom;
      VkAccelerationStructureBuildSizesInfoKHR sz = {VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_BUILD_SIZES_INFO_KHR};
      _get_build_sizes(_device, VK_ACCELERATION_STRUCTURE_BUILD_TYPE_DEVICE_KHR, &bi, &count, &sz);
      if (!make_buffer(sz.accelerationStructureSize, VK_BUFFER_USAGE_ACCELERATION_STRUCTURE_STORAGE_BIT_KHR, false, b._storage)) {
        vulkandisplay_cat.error()
          << "Failed to allocate bottom-level acceleration structure.\n";
        free_buffer(b._positions);
        _blas.erase(g._id);
        continue;
      }
      VkAccelerationStructureCreateInfoKHR ci = {VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_CREATE_INFO_KHR};
      ci.buffer = b._storage._buffer;
      ci.size = sz.accelerationStructureSize;
      ci.type = VK_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL_KHR;
      _create_as(_device, &ci, nullptr, &b._as);
      VkAccelerationStructureDeviceAddressInfoKHR ai = {VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_DEVICE_ADDRESS_INFO_KHR};
      ai.accelerationStructure = b._as;
      b._address = _get_as_address(_device, &ai);
      b._build_scratch_size = sz.buildScratchSize;
      b._update_scratch_size = sz.updateScratchSize;
      b._num_refits = 0;

      ensure_scratch(std::max(sz.buildScratchSize, g._animated ? sz.updateScratchSize : 0));
      bi.dstAccelerationStructure = b._as;
      bi.scratchData.deviceAddress = align_up(_scratch._address, _scratch_align);
      VkAccelerationStructureBuildRangeInfoKHR range = {count, 0, 0, 0};
      const VkAccelerationStructureBuildRangeInfoKHR *ranges = &range;
      _cmd_build_as(cmd, 1, &bi, &ranges);
      // The next build reuses the scratch buffer.
      barrier(cmd, build, as_write | as_read, build, as_write | as_read);
      ++blas_builds;
    }
    _built_geometry_seq = scene->get_geometry_seq();
    _built_vertex_seq = scene->get_vertex_seq();
  }

  // Fill in the instances, converting Panda's row-major matrices with row
  // vectors to Vulkan's 3x4 matrices with column vectors.
  const pvector<RayTracingScene::Instance> &insts = scene->get_instances();
  pvector<VkAccelerationStructureInstanceKHR> data;
  data.reserve(insts.size());
  for (size_t i = 0; i < insts.size(); ++i) {
    const RayTracingScene::Instance &inst = insts[i];
    auto it = _blas.find(geoms[inst._geometry]._id);
    if (it == _blas.end()) {
      continue;
    }
    VkAccelerationStructureInstanceKHR vi = {};
    for (int r = 0; r < 3; ++r) {
      for (int c = 0; c < 3; ++c) {
        vi.transform.matrix[r][c] = (float)inst._transform(c, r);
      }
      vi.transform.matrix[r][3] = (float)inst._transform(3, r);
    }
    vi.instanceCustomIndex = (uint32_t)i;
    vi.mask = 0xFF;
    vi.flags = VK_GEOMETRY_INSTANCE_TRIANGLE_FACING_CULL_DISABLE_BIT_KHR;
    vi.accelerationStructureReference = it->second._address;
    data.push_back(vi);
  }

  // The TLAS is rebuilt in place, so it is allocated for a capacity that
  // leaves room for more instances.
  if (_tlas == VK_NULL_HANDLE || data.size() > _instance_capacity) {
    if (_tlas != VK_NULL_HANDLE) {
      retire(_tlas, {_tlas_storage, _instances});
      _tlas = VK_NULL_HANDLE;
      _tlas_storage = Buffer();
      _instances = Buffer();
    }
    _instance_capacity = std::max<size_t>(16, data.size() * 2);
    make_buffer(_instance_capacity * sizeof(VkAccelerationStructureInstanceKHR),
                VK_BUFFER_USAGE_ACCELERATION_STRUCTURE_BUILD_INPUT_READ_ONLY_BIT_KHR | VK_BUFFER_USAGE_TRANSFER_DST_BIT,
                false, _instances);
  }
  VkAccelerationStructureGeometryKHR tgeom = {VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_KHR};
  tgeom.geometryType = VK_GEOMETRY_TYPE_INSTANCES_KHR;
  tgeom.flags = VK_GEOMETRY_OPAQUE_BIT_KHR;
  tgeom.geometry.instances.sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_INSTANCES_DATA_KHR;
  tgeom.geometry.instances.arrayOfPointers = VK_FALSE;
  tgeom.geometry.instances.data.deviceAddress = _instances._address;
  VkAccelerationStructureBuildGeometryInfoKHR tbi = {VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_BUILD_GEOMETRY_INFO_KHR};
  tbi.type = VK_ACCELERATION_STRUCTURE_TYPE_TOP_LEVEL_KHR;
  tbi.flags = VK_BUILD_ACCELERATION_STRUCTURE_PREFER_FAST_BUILD_BIT_KHR;
  tbi.mode = VK_BUILD_ACCELERATION_STRUCTURE_MODE_BUILD_KHR;
  tbi.geometryCount = 1;
  tbi.pGeometries = &tgeom;
  VkAccelerationStructureBuildSizesInfoKHR tsz = {VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_BUILD_SIZES_INFO_KHR};
  uint32_t cap = (uint32_t)_instance_capacity;
  _get_build_sizes(_device, VK_ACCELERATION_STRUCTURE_BUILD_TYPE_DEVICE_KHR, &tbi, &cap, &tsz);
  if (_tlas == VK_NULL_HANDLE) {
    if (!make_buffer(tsz.accelerationStructureSize, VK_BUFFER_USAGE_ACCELERATION_STRUCTURE_STORAGE_BIT_KHR, false, _tlas_storage)) {
      vulkandisplay_cat.error()
        << "Failed to allocate top-level acceleration structure.\n";
      return VK_NULL_HANDLE;
    }
    VkAccelerationStructureCreateInfoKHR ci = {VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_CREATE_INFO_KHR};
    ci.buffer = _tlas_storage._buffer;
    ci.size = tsz.accelerationStructureSize;
    ci.type = VK_ACCELERATION_STRUCTURE_TYPE_TOP_LEVEL_KHR;
    _create_as(_device, &ci, nullptr, &_tlas);
  }
  ensure_scratch(tsz.buildScratchSize);

  // Write the instances into the command buffer, so that the update is
  // ordered with respect to the build.  vkCmdUpdateBuffer is limited to 64 KiB
  // at a time.
  const size_t isize = sizeof(VkAccelerationStructureInstanceKHR);
  for (size_t first = 0; first < data.size(); first += 65536 / isize) {
    size_t n = std::min(data.size() - first, 65536 / isize);
    vkCmdUpdateBuffer(cmd, _instances._buffer, first * isize, n * isize, data.data() + first);
  }
  barrier(cmd, VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT | build, VK_ACCESS_2_TRANSFER_WRITE_BIT | as_write, build,
          as_read | as_write | VK_ACCESS_2_SHADER_READ_BIT);
  tbi.dstAccelerationStructure = _tlas;
  tbi.scratchData.deviceAddress = align_up(_scratch._address, _scratch_align);
  VkAccelerationStructureBuildRangeInfoKHR trange = {(uint32_t)data.size(), 0, 0, 0};
  const VkAccelerationStructureBuildRangeInfoKHR *tranges = &trange;
  _cmd_build_as(cmd, 1, &tbi, &tranges);
  // Any later stage in the frame may trace rays against it.
  barrier(cmd, build, as_write, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, as_read);

  _built_instance_seq = scene->get_instance_seq();
  scene->count_builds(blas_builds, 1, blas_updates);
  if (blas_builds > 0 && vulkandisplay_cat.is_debug()) {
    vulkandisplay_cat.debug()
      << *scene << ": built " << blas_builds << " BLAS, TLAS of " << data.size() << " instances\n";
  }
  return _tlas;
}

/**
 * Returns the top-level acceleration structure of the given scene, after
 * bringing it up to date the first time this is called in a frame.  This is
 * used to bind an accelerationStructureEXT shader input.
 */
VkAccelerationStructureKHR VulkanGraphicsStateGuardian::
update_ray_tracing_scene(RayTracingScene *scene) {
  // Clean up the structures of scenes that have been deleted, once the GPU
  // is no longer using them.
  RayTracingScenes::iterator it = _rt_scenes.begin();
  while (it != _rt_scenes.end()) {
    VulkanRayTracingSceneData *data = (*it).second;
    if (data->is_orphaned() && data->get_last_use_frame() <= _last_finished_frame) {
      delete data;
      it = _rt_scenes.erase(it);
    } else {
      ++it;
    }
  }

  VulkanRayTracingSceneData *data;
  it = _rt_scenes.find(scene);
  if (it != _rt_scenes.end() && (*it).second->is_scene(scene)) {
    data = (*it).second;
  } else {
    if (it != _rt_scenes.end()) {
      // This entry belongs to a deleted scene that was allocated at the same
      // address, which may still be in use by a frame in flight.
      vkQueueWaitIdle(_queue);
      delete (*it).second;
      _rt_scenes.erase(it);
    }
    data = new VulkanRayTracingSceneData(this, scene);
    _rt_scenes[scene] = data;
  }
  return data->update(scene, _current_clock_frame_number);
}

/**
 * Destroys the acceleration structures of all ray tracing scenes.  The device
 * must be idle.
 */
void VulkanGraphicsStateGuardian::
release_ray_tracing_scenes() {
  for (auto &item : _rt_scenes) {
    delete item.second;
  }
  _rt_scenes.clear();
}
