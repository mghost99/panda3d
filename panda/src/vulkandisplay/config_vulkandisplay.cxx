/**
 * PANDA 3D SOFTWARE
 * Copyright (c) Carnegie Mellon University.  All rights reserved.
 *
 * All use of this software is subject to the terms of the revised BSD
 * license.  You should have received a copy of this license along
 * with this source code in a file named "LICENSE."
 *
 * @file config_vulkandisplay.cxx
 * @author rdb
 * @date 2016-02-16
 */

#include "config_vulkandisplay.h"
#include "vulkanAccelerationStructure.h"
#include "vulkanDlssUpscaler.h"
#include "vulkanGeomMunger.h"
#include "vulkanGraphicsBuffer.h"
#include "vulkanGraphicsPipe.h"
#include "vulkanGraphicsStateGuardian.h"
#include "vulkanGraphicsWindow.h"
#include "vulkanIndexBufferContext.h"
#include "vulkanSamplerContext.h"
#include "vulkanShaderContext.h"
#include "vulkanTextureContext.h"
#include "vulkanVertexBufferContext.h"
#include "graphicsPipeSelection.h"
#include "dconfig.h"
#include "pandaSystem.h"
#include "config_display.h"
#include "string_utils.h"

Configure(config_vulkandisplay);
NotifyCategoryDef(vulkandisplay, "display");

ConfigureFn(config_vulkandisplay) {
  init_libvulkandisplay();
}

ConfigVariableInt64 vulkan_memory_page_size
("vulkan-memory-page-size", 32 * 1024 * 1024,
 PRC_DESC("This value indicates how many bytes of device memory should be "
          "allocated per allocation.  Resources that are larger than this "
          "will receive a dedicated allocation.  It is recommended to make "
          "this sufficiently large since the maximum number of allocated pages "
          "is limited by the driver.  However, this sets a lower bound on the "
          "amount of graphics memory consumed by the application, noting that "
          "several pages will be allocated at application start due to the "
          "need for pages with varying memory types."));

ConfigVariableInt64 vulkan_global_uniform_buffer_size
("vulkan-global-uniform-buffer-size", 16 * 1024,
 PRC_DESC("This value indicates how large the uniform buffer should be that is "
          "allocated to contain all of the global uniforms values used by all "
          "shaders in a given frame.  To optimize this value, enable "
          "\"notify-level-vulkandisplay debug\" and look for the highest value "
          "in the message \"Used at most # bytes of global uniform buffer.\" "
          "in the most complex scene, then add a generous safety margin."));

ConfigVariableInt64 vulkan_staging_buffer_size
("vulkan-staging-buffer-size", 16 * 1024 * 1024,
 PRC_DESC("This value indicates how large the staging buffer should be that is "
          "allocated to upload all of the textures and vertex buffers to the "
          "GPU.  This allows one staging buffer to be used for many uploads.  "
          "Any uploads approaching this size will receive a dedicated staging "
          "buffer instead.  Set this to 0 to create separate staging buffers "
          "for all uploads."));

ConfigVariableFilename vulkan_pipeline_cache_file
("vulkan-pipeline-cache-file", "",
 PRC_DESC("If set, the Vulkan pipeline cache is loaded from this file when the "
          "graphics device is created and written back when it is closed, so "
          "that pipelines do not need to be recompiled on the next run.  If "
          "this is left empty, a file named vulkan-pipeline-cache.bin inside "
          "model-cache-dir is used (when the model cache is active).  Set "
          "vulkan-persist-pipeline-cache to false to disable this."));

ConfigVariableBool vulkan_persist_pipeline_cache
("vulkan-persist-pipeline-cache", true,
 PRC_DESC("Set this false to disable saving the Vulkan pipeline cache to disk."));

ConfigVariableBool vulkan_validation
("vulkan-validation", false,
 PRC_DESC("Set this true to enable the Khronos validation layer, if it is "
          "installed.  This has a significant performance cost, so it "
          "should only be enabled for debugging."));

ConfigVariableString vulkan_present_mode
("vulkan-present-mode", "auto",
 PRC_DESC("The present mode of the swapchain: auto, fifo, fifo-relaxed, "
          "mailbox or immediate.  The default, auto, uses fifo if sync-video "
          "is enabled, and otherwise mailbox or immediate if available.  If "
          "the requested mode is not supported, fifo is used."));

ConfigVariableInt vulkan_swapchain_images
("vulkan-swapchain-images", 0,
 PRC_DESC("The number of swapchain images to request.  The default of 0 "
          "requests one more than the number of back buffers, or at least 4 "
          "when using the mailbox or immediate present mode, since with "
          "fewer images, acquiring an image periodically blocks on the "
          "presentation engine."));

ConfigVariableInt vulkan_frame_stats
("vulkan-frame-stats", 0,
 PRC_DESC("If this is nonzero, statistics such as the number of buffer "
          "uploads and allocations and the time spent waiting for fences "
          "and for the presentation engine are reported every this many "
          "frames."));

VulkanFrameStats vulkan_stats;

ConfigVariableBool vulkan_keep_last_frame
("vulkan-keep-last-frame", false,
 PRC_DESC("Set this true to keep a copy of the last frame rendered to each "
          "window, so that its contents can be read back after the frame "
          "has been presented.  This is done automatically if auto-flip is "
          "enabled, or after the first time the contents were requested too "
          "late."));

ConfigVariableString vulkan_instance_extensions
("vulkan-instance-extensions", "",
 PRC_DESC("A space-separated list of additional Vulkan instance extensions to "
          "enable, for application code that accesses the Vulkan instance "
          "directly.  Extensions that are not supported are skipped with a "
          "warning."));

ConfigVariableString vulkan_device_extensions
("vulkan-device-extensions", "",
 PRC_DESC("A space-separated list of additional Vulkan device extensions to "
          "enable, for application code that records its own commands.  "
          "Extensions that are not supported are skipped with a warning."));

ConfigVariableString vulkan_ray_tracing
("vulkan-ray-tracing", "false",
 PRC_DESC("Set this true to enable hardware ray tracing, which enables the "
          "acceleration structure and ray query extensions that are needed to "
          "use a RayTracingScene.  A warning is printed if the device does not "
          "support them.  Set this to \"auto\" to enable it only if the device "
          "supports it, without a warning otherwise.  Use "
          "GraphicsStateGuardian::get_supports_ray_tracing() to find out "
          "whether it was enabled."));

ConfigVariableBool vulkan_dlss
("vulkan-dlss", false,
 PRC_DESC("Set this true to enable the Vulkan extensions required by NVIDIA "
          "DLSS when the instance and device are created, which is required "
          "for using Upscaler::make(\"dlss\").  This is implied when the "
          "upscaler variable is set to \"dlss\" or \"auto\".  Has no effect if "
          "Panda was built without the DLSS SDK, or on other GPUs."));

ConfigVariableString dlss_runtime_dir
("dlss-runtime-dir", "",
 PRC_DESC("An additional directory to search for the DLSS runtime library "
          "(nvngx_dlss.dll on Windows, libnvidia-ngx-dlss.so elsewhere), "
          "besides the driver's directory and the application's directory."));

ConfigVariableString dlss_data_dir
#if defined(_WIN32)
("dlss-data-dir", "$LOCAL_APPDATA/panda3d-dlss",
#elif defined(__APPLE__)
("dlss-data-dir", "$HOME/Library/Caches/panda3d-dlss",
#else
("dlss-data-dir", "$XDG_CACHE_HOME/panda3d-dlss",
#endif
 PRC_DESC("A writable directory in which DLSS stores its logs and "
          "per-application data."));

ConfigVariableString dlss_project_id
("dlss-project-id", "5d1c3a8e-7b2f-4e61-9a0c-2f6b8d4e1a73",
 PRC_DESC("The project identifier (a GUID) with which DLSS is initialized.  "
          "Applications should set this to their own identifier."));

ConfigVariableBool vulkan_recycle_semaphores
("vulkan-recycle-semaphores", true,
 PRC_DESC("Set this true to reuse the semaphores used for acquiring swapchain "
          "images once the frame that waited on them has finished, rather "
          "than creating a new semaphore for every frame."));

ConfigVariableBool vulkan_support_custom_border_color
("vulkan-support-custom-border-color", true,
 PRC_DESC("If this is set to true, and this is supported by the video card, "
          "any value for the texture border color is supported.  If false, "
          "only opaque white or black, and transparent black are supported.  "
          "If you do not need to use a different border color than these, it "
          "is strongly recommended to set this to false."));

#define VK_ERROR_INVALID_SHADER_NV -1000012000

/**
 * Returns whether hardware ray tracing was requested with vulkan-ray-tracing:
 * VFM_on if it was requested, VFM_auto if it should be enabled only if it is
 * supported, or VFM_off.
 */
VulkanFeatureMode
get_ray_tracing_mode() {
  std::string value = downcase(vulkan_ray_tracing.get_value());
  if (value == "auto") {
    return VFM_auto;
  }
  if (value == "1" || value == "#t" || value == "t" || value == "true") {
    return VFM_on;
  }
  if (!value.empty() && value != "0" && value != "#f" && value != "f" && value != "false") {
    vulkandisplay_cat.error()
      << "Invalid value for vulkan-ray-tracing: " << vulkan_ray_tracing.get_value() << "\n";
  }
  return VFM_off;
}

/**
 * Returns true if the Vulkan extensions required by DLSS should be enabled,
 * either because vulkan-dlss is set, or because the upscaler variable asks for
 * DLSS or for automatic selection.
 */
bool
want_dlss_extensions() {
#ifdef HAVE_DLSS
  std::string name = default_upscaler.get_value();
  return vulkan_dlss || name == "dlss" || name == "auto";
#else
  return false;
#endif
}

/**
 * Initializes the library.  This must be called at least once before any of
 * the functions or classes in this library can be used.  Normally it will be
 * called by the static initializers and need not be called explicitly, but
 * special cases exist.
 */
void
init_libvulkandisplay() {
  static bool initialized = false;
  if (initialized) {
    return;
  }
  initialized = true;

  VulkanAccelerationStructure::init_type();
  VulkanGeomMunger::init_type();
  VulkanGraphicsBuffer::init_type();
  VulkanGraphicsPipe::init_type();
  VulkanGraphicsStateGuardian::init_type();
  VulkanGraphicsWindow::init_type();
  VulkanIndexBufferContext::init_type();
  VulkanSamplerContext::init_type();
  VulkanShaderContext::init_type();
  VulkanTextureContext::init_type();
  VulkanVertexBufferContext::init_type();

#ifdef HAVE_DLSS
  VulkanDlssUpscaler::init_type();
  Upscaler::register_factory("dlss", &VulkanDlssUpscaler::make_dlss, 100,
                             &VulkanDlssUpscaler::is_supported);
#endif

  GraphicsPipeSelection *selection = GraphicsPipeSelection::get_global_ptr();
  selection->add_pipe_type(VulkanGraphicsPipe::get_class_type(),
                           VulkanGraphicsPipe::pipe_constructor);

  PandaSystem *ps = PandaSystem::get_global_ptr();
  ps->set_system_tag("Vulkan", "native_window_system", "Win");
}

/**
 * Returns the TypeHandle index of the recommended graphics pipe type defined
 * by this module.  Which is VulkanGraphicsPipe of course, duh.
 */
int
get_pipe_type_p3vulkandisplay() {
  return VulkanGraphicsPipe::get_class_type().get_index();
}

/**
 * Returns a string describing a VkResult code, or NULL if it is unrecognized.
 */
static const char *string_result(VkResult result) {
  switch (result) {
  case VK_SUCCESS:
    return "Success.";
  case VK_NOT_READY:
    return "Fence or query has not yet completed.";
  case VK_TIMEOUT:
    return "Wait operation has not completed in the specified time.";
  case VK_EVENT_SET:
    return "Event is signalled.";
  case VK_EVENT_RESET:
    return "Event is unsignalled.";
  case VK_INCOMPLETE:
    return "Return array too small for result.";
  case VK_ERROR_OUT_OF_HOST_MEMORY:
    return "Out of host memory.";
  case VK_ERROR_OUT_OF_DEVICE_MEMORY:
    return "Out of device memory.";
  case VK_ERROR_INITIALIZATION_FAILED:
    return "Initialization failed.";
  case VK_ERROR_DEVICE_LOST:
    return "Device lost.";
  case VK_ERROR_MEMORY_MAP_FAILED:
    return "Mapping of a memory object has failed.";
  case VK_ERROR_LAYER_NOT_PRESENT:
    return "Specified layer does not exist.";
  case VK_ERROR_EXTENSION_NOT_PRESENT:
    return "Specified extension does not exist.";
  case VK_ERROR_FEATURE_NOT_PRESENT:
    return "Requested feature not available.";
  case VK_ERROR_INCOMPATIBLE_DRIVER:
    return "Incompatible Vulkan driver.";
  case VK_ERROR_TOO_MANY_OBJECTS:
    return "Exhausted object limit.";
  case VK_ERROR_FORMAT_NOT_SUPPORTED:
    return "Requested format is not supported.";
  case VK_ERROR_FRAGMENTED_POOL:
  case VK_ERROR_FRAGMENTATION:
    return "Pool allocation failed due to memory fragmentation.";
  case VK_ERROR_UNKNOWN:
    return "Unknown error.";
  case VK_ERROR_SURFACE_LOST_KHR:
    return "Surface lost.";
  case VK_ERROR_NATIVE_WINDOW_IN_USE_KHR:
    return "Native window is in use.";
  case VK_SUBOPTIMAL_KHR:
    return "Suboptimal.";
  case VK_ERROR_OUT_OF_DATE_KHR:
    return "Out of date.";
  case VK_ERROR_INCOMPATIBLE_DISPLAY_KHR:
    return "Incompatible display.";
  case VK_ERROR_VALIDATION_FAILED_EXT:
    return "Validation failed.";
  case VK_ERROR_INVALID_SHADER_NV:
    return "Shader(s) failed to compile or link.";
  case VK_ERROR_OUT_OF_POOL_MEMORY:
    return "Out of pool memory.";
  case VK_ERROR_INVALID_EXTERNAL_HANDLE:
    return "Invalid external handle.";
  default:
    break;
  }
  return nullptr;
}

/**
 * Formats a Vulkan error message.
 */
void vulkan_error(VkResult result, const char *message) {
  const char *const str = string_result(result);
  if (str == nullptr) {
    // Unrecognized code.  Display error number.
    if (result < 0) {
      vulkandisplay_cat.error()
        << message << ": Unknown error " << result << "\n";
    } else {
      vulkandisplay_cat.error()
        << message << ": Unknown result " << result << "\n";
    }
  } else {
    vulkandisplay_cat.error()
      << message << ": " << str << "\n";
  }
}
