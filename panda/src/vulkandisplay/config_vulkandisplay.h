/**
 * PANDA 3D SOFTWARE
 * Copyright (c) Carnegie Mellon University.  All rights reserved.
 *
 * All use of this software is subject to the terms of the revised BSD
 * license.  You should have received a copy of this license along
 * with this source code in a file named "LICENSE."
 *
 * @file config_vulkandisplay.h
 * @author rdb
 * @date 2016-02-16
 */

#ifndef CONFIG_VULKANDISPLAY_H
#define CONFIG_VULKANDISPLAY_H

#include "pandabase.h"
#include "notifyCategoryProxy.h"
#include "configVariableBool.h"
#include "configVariableInt64.h"
#include "configVariableFilename.h"
#include "configVariableString.h"
#include "configVariableInt.h"

#include <algorithm>

NotifyCategoryDecl(vulkandisplay, EXPCL_VULKANDISPLAY, EXPTP_VULKANDISPLAY);

extern ConfigVariableInt64 vulkan_memory_page_size;
extern ConfigVariableInt64 vulkan_global_uniform_buffer_size;
extern ConfigVariableInt64 vulkan_staging_buffer_size;
extern ConfigVariableBool vulkan_support_custom_border_color;
extern ConfigVariableFilename vulkan_pipeline_cache_file;
extern ConfigVariableBool vulkan_persist_pipeline_cache;
extern ConfigVariableBool vulkan_validation;
extern ConfigVariableString vulkan_present_mode;
extern ConfigVariableInt vulkan_swapchain_images;
extern ConfigVariableInt vulkan_frame_stats;
extern ConfigVariableBool vulkan_recycle_semaphores;
extern ConfigVariableBool vulkan_keep_last_frame;
extern ConfigVariableString vulkan_instance_extensions;
extern ConfigVariableString vulkan_device_extensions;
extern ConfigVariableString vulkan_ray_tracing;
extern ConfigVariableBool vulkan_dlss;
extern ConfigVariableString dlss_runtime_dir;
extern ConfigVariableString dlss_data_dir;
extern ConfigVariableString dlss_project_id;

enum VulkanFeatureMode {
  VFM_off,
  VFM_on,
  VFM_auto,
};
VulkanFeatureMode get_ray_tracing_mode();
bool want_dlss_extensions();

/**
 * Counters that are reported every vulkan-frame-stats frames.
 */
struct VulkanFrameStats {
  INLINE void add_acquire_time(double ms) {
    acquire_ms += ms;
    acquire_max = std::max(acquire_max, ms);
    if (ms > 4.0) {
      ++acquire_slow;
    }
  }
  INLINE void add_present_time(double ms) {
    present_ms += ms;
    present_max = std::max(present_max, ms);
    if (ms > 4.0) {
      ++present_slow;
    }
  }

  uint64_t vb_prepare = 0, vb_update = 0, vb_inuse = 0, vb_bytes = 0;
  uint64_t ib_prepare = 0, ib_update = 0;
  uint64_t alloc_mem = 0, new_page = 0, create_buffer = 0, dset_alloc = 0;
  double wait_ms = 0, wait_max = 0;
  double acquire_ms = 0, acquire_max = 0;
  double present_ms = 0, present_max = 0;
  uint64_t acquire_slow = 0, present_slow = 0;
  uint64_t sem_create = 0; double sem_ms = 0, sem_max = 0;
  uint64_t frames = 0;
};
extern VulkanFrameStats vulkan_stats;

extern EXPCL_VULKANDISPLAY void init_libvulkandisplay();
extern "C" EXPCL_VULKANDISPLAY int get_pipe_type_p3vulkandisplay();

#ifdef _WIN32
#define VK_USE_PLATFORM_WIN32_KHR

#elif defined(HAVE_COCOA)
#define VK_USE_PLATFORM_METAL_EXT

#elif defined(HAVE_X11)
// Make sure Eigen is included first to avoid conflict
#include "lsimpleMatrix.h"
#include "pre_x11_include.h"
#define VK_USE_PLATFORM_XLIB_KHR
#endif

// Necessary for VK_KHR_portability_subset (MoltenVK)
#define VK_ENABLE_BETA_EXTENSIONS

#include <vulkan/vulkan.h>

#ifdef HAVE_X11
#include "post_x11_include.h"
#endif

void vulkan_error(VkResult result, const char *message);

/**
 * Determines how memory for an allocation is chosen.  This is not a hint:
 * every policy defines both an algorithm for selecting a memory type and a
 * binding contract about what the caller may assume and must do.
 */
enum VulkanMemoryPolicy {
  /**
   * Retained on the GPU and read there.  Guaranteed device-local, not
   * guaranteed to be host-visible (but may be so, especially in UMA).
   * Safe for data that is rewritten from time to time; it only forgoes
   * claiming scarce BAR memory, which is reserved for data that is rewritten
   * (nearly) every frame.
   */
  MP_retained,

  /**
   * Same contract as MP_retained, but for data rewritten by the CPU (nearly)
   * every frame: may claim host-visible (BAR) memory even if this is scarce.
   */
  MP_stream_retained,

  /**
   * Rewritten continuously by the CPU while the GPU reads it in place.
   * Guaranteed writable by the CPU (host-visible and host-coherent), with a
   * strong preference for placement in device-local BAR if possible.
   */
  MP_stream,

  /**
   * CPU-written transfer source, guaranteed host-visible and host-coherent,
   * preferably *not* device-local.
   */
  MP_upload_staging,

  /**
   * GPU-written, CPU-readable transfer destination, guaranteed host-visible,
   * with a preference for host-cached and a mild preference for host-coherent.
   */
  MP_readback_staging,
};

#endif
