/**
 * PANDA 3D SOFTWARE
 * Copyright (c) Carnegie Mellon University.  All rights reserved.
 *
 * All use of this software is subject to the terms of the revised BSD
 * license.  You should have received a copy of this license along
 * with this source code in a file named "LICENSE."
 *
 * @file vulkanDlssUpscaler.cxx
 * @author mghost99
 * @date 2026-12-08
 */

#include "vulkanDlssUpscaler.h"

#include <algorithm>

#ifdef HAVE_DLSS

#include "vulkanGraphicsStateGuardian.h"
#include "vulkanTextureContext.h"
#include "executionEnvironment.h"

#include <nvsdk_ngx_helpers.h>
#include <nvsdk_ngx_helpers_vk.h>
#include <nvsdk_ngx_vk.h>

TypeHandle VulkanDlssUpscaler::_type_handle;

/**
 * Returns the NGX performance/quality value for the given quality mode.
 */
static NVSDK_NGX_PerfQuality_Value
perf_value(Upscaler::Quality quality) {
  switch (quality) {
  case Upscaler::Q_ultra_performance: return NVSDK_NGX_PerfQuality_Value_UltraPerformance;
  case Upscaler::Q_performance: return NVSDK_NGX_PerfQuality_Value_MaxPerf;
  case Upscaler::Q_balanced: return NVSDK_NGX_PerfQuality_Value_Balanced;
  case Upscaler::Q_native: return NVSDK_NGX_PerfQuality_Value_DLAA;
  default: return NVSDK_NGX_PerfQuality_Value_MaxQuality;
  }
}

/**
 * Receives the log messages of NGX, which are passed on to the vulkandisplay
 * notify category at the debug level.
 */
static void NVSDK_CONV
ngx_log(const char *message, NVSDK_NGX_Logging_Level level, NVSDK_NGX_Feature feature) {
  if (vulkandisplay_cat.is_debug()) {
    vulkandisplay_cat.debug() << "DLSS: " << message;
  }
}

/**
 * Returns an NGX resource description of the given texture's image.
 */
static NVSDK_NGX_Resource_VK
ngx_resource(VulkanTextureContext *tc, Texture *tex, bool depth, bool write) {
  VkImageSubresourceRange range = {};
  range.aspectMask = depth ? VK_IMAGE_ASPECT_DEPTH_BIT : VK_IMAGE_ASPECT_COLOR_BIT;
  range.levelCount = 1;
  range.layerCount = 1;
  return NVSDK_NGX_Create_ImageView_Resource_VK(tc->get_image_view(0), tc->_image, range, tc->_format,
                                                (unsigned)tex->get_x_size(), (unsigned)tex->get_y_size(), write);
}

/**
 *
 */
VulkanDlssUpscaler::
VulkanDlssUpscaler(Quality quality) :
  Upscaler(quality),
  _gsg(nullptr),
  _params(nullptr),
  _feature(nullptr),
  _feature_out_width(0),
  _feature_out_height(0),
  _feature_quality(Q_quality),
  _ready(false),
  _initialized(false),
  _probe(false)
{
}

/**
 *
 */
VulkanDlssUpscaler::
~VulkanDlssUpscaler() {
  release_backend();
}

/**
 * Creates a new DLSS upscaler.  This is registered with Upscaler as the
 * factory function for "dlss".
 */
PT(Upscaler) VulkanDlssUpscaler::
make_dlss(Quality quality) {
  return new VulkanDlssUpscaler(quality);
}

/**
 * Returns true if DLSS can be used with the given GSG: it must be a Vulkan GSG
 * on an NVIDIA GPU that was created with the extensions DLSS needs, and DLSS
 * must report that it supports super resolution on it.  This is registered
 * with Upscaler for the automatic selection.  The result is cached in the GSG.
 */
bool VulkanDlssUpscaler::
is_supported(GraphicsStateGuardian *gsg) {
  if (gsg == nullptr || !gsg->is_of_type(VulkanGraphicsStateGuardian::get_class_type())) {
    return false;
  }
  VulkanGraphicsStateGuardian *vkgsg = DCAST(VulkanGraphicsStateGuardian, gsg);
  if (vkgsg->_dlss_supported < 0) {
    VkPhysicalDeviceProperties props;
    vkGetPhysicalDeviceProperties(vkgsg->get_vk_physical_device(), &props);
    if (props.vendorID != 0x10de || !want_dlss_extensions()) {
      vkgsg->_dlss_supported = 0;
    }
    else if (vkgsg->_num_dlss_active > 0) {
      // NGX is already initialized on this device by another upscaler.
      vkgsg->_dlss_supported = 1;
    }
    else {
      PT(VulkanDlssUpscaler) probe = new VulkanDlssUpscaler(Q_quality);
      probe->_probe = true;
      vkgsg->_dlss_supported = probe->init_backend(gsg, 0, 0) ? 1 : 0;
      probe->release_backend();
    }
  }
  return vkgsg->_dlss_supported > 0;
}

/**
 * Adds the names of the Vulkan instance and device extensions that DLSS
 * requires to the given lists.  These are enabled when vulkan-dlss is set, or
 * when the upscaler variable is set to dlss or auto.
 */
void VulkanDlssUpscaler::
get_extensions(pvector<std::string> &instance, pvector<std::string> &device) {
  unsigned int ni = 0, nd = 0;
  const char **inst = nullptr;
  const char **dev = nullptr;
  NVSDK_NGX_Result r = NVSDK_NGX_VULKAN_RequiredExtensions(&ni, &inst, &nd, &dev);
  if (NVSDK_NGX_FAILED(r)) {
    vulkandisplay_cat.warning()
      << "Failed to query the Vulkan extensions required by DLSS.\n";
    return;
  }
  for (unsigned int i = 0; i < ni; ++i) {
    instance.push_back(inst[i]);
  }
  for (unsigned int i = 0; i < nd; ++i) {
    device.push_back(dev[i]);
  }
}

/**
 * Returns the name of this back-end, "dlss".
 */
std::string VulkanDlssUpscaler::
get_name() const {
  return "dlss";
}

/**
 * Initializes NGX on the device of the given GSG.
 */
bool VulkanDlssUpscaler::
init_backend(GraphicsStateGuardian *gsg, int out_width, int out_height) {
  _gsg = DCAST(VulkanGraphicsStateGuardian, gsg);
  if (_gsg == nullptr) {
    return false;
  }
  if (!want_dlss_extensions()) {
    vulkandisplay_cat.error()
      << "vulkan-dlss must be enabled before opening the window to use DLSS.\n";
    _gsg = nullptr;
    return false;
  }

  // Besides the driver's directory and the application's directory, NGX
  // looks for the DLSS runtime in dlss-runtime-dir and in the directory of
  // the Panda3D libraries, into which the build copies it.  NGX keeps a
  // pointer to the search paths, so these must stay alive.
  static std::wstring dirs[2];
  static const wchar_t *paths[2];
  unsigned int num_paths = 0;
  std::string runtime_dir = ExecutionEnvironment::expand_string(dlss_runtime_dir.get_value());
  if (!runtime_dir.empty()) {
    dirs[num_paths++] = Filename::from_os_specific(runtime_dir).to_os_specific_w();
  }
  std::string dtool_name = ExecutionEnvironment::get_dtool_name();
  if (!dtool_name.empty()) {
    Filename lib_dir = Filename::from_os_specific(dtool_name).get_dirname();
    if (!lib_dir.empty()) {
      dirs[num_paths++] = lib_dir.to_os_specific_w();
    }
  }
  for (unsigned int i = 0; i < num_paths; ++i) {
    paths[i] = dirs[i].c_str();
  }

  NVSDK_NGX_FeatureCommonInfo info = {};
  info.PathListInfo.Path = paths;
  info.PathListInfo.Length = num_paths;
  info.LoggingInfo.LoggingCallback = ngx_log;
  info.LoggingInfo.MinimumLoggingLevel = vulkandisplay_cat.is_debug()
    ? NVSDK_NGX_LOGGING_LEVEL_ON : NVSDK_NGX_LOGGING_LEVEL_OFF;
  info.LoggingInfo.DisableOtherLoggingSinks = true;

  Filename data_dir = Filename::expand_from(dlss_data_dir.get_value());
  if (!data_dir.is_directory()) {
    // With a trailing slash, make_dir() creates the directory itself too.
    Filename(data_dir.get_fullpath() + "/").make_dir();
    if (!data_dir.is_directory()) {
      vulkandisplay_cat.warning()
        << "Could not create dlss-data-dir " << data_dir << "\n";
    }
  }
  std::wstring wdata_dir = data_dir.to_os_specific_w();
  NVSDK_NGX_Result r = NVSDK_NGX_VULKAN_Init_with_ProjectID(
    dlss_project_id.get_value().c_str(), NVSDK_NGX_ENGINE_TYPE_CUSTOM, "1.0", wdata_dir.c_str(),
    _gsg->get_vk_instance(), _gsg->get_vk_physical_device(), _gsg->get_vk_device(),
    vkGetInstanceProcAddr, vkGetDeviceProcAddr, &info);
  if (NVSDK_NGX_FAILED(r)) {
    (_probe ? vulkandisplay_cat.debug() : vulkandisplay_cat.error())
      << "Failed to initialize DLSS (error 0x" << std::hex << (unsigned)r
      << std::dec << ").\n";
    _gsg = nullptr;
    return false;
  }
  _initialized = true;
  ++_gsg->_num_dlss_active;
  _gsg->_upscaler_backends.insert(this);
  r = NVSDK_NGX_VULKAN_GetCapabilityParameters(&_params);
  if (NVSDK_NGX_FAILED(r) || _params == nullptr) {
    (_probe ? vulkandisplay_cat.debug() : vulkandisplay_cat.error())
      << "Failed to get DLSS capability parameters.\n";
    release_backend();
    return false;
  }
  int available = 0;
  NVSDK_NGX_Parameter_GetI(_params, NVSDK_NGX_Parameter_SuperSampling_Available, &available);
  if (!available) {
    int needs_driver = 0;
    NVSDK_NGX_Parameter_GetI(_params, NVSDK_NGX_Parameter_SuperSampling_NeedsUpdatedDriver, &needs_driver);
    (_probe ? vulkandisplay_cat.debug() : vulkandisplay_cat.error())
      << "DLSS super resolution is not available on this device"
      << (needs_driver ? " (the driver needs to be updated)" : "") << ".\n";
    release_backend();
    return false;
  }
  _ready = true;
  return true;
}

/**
 * Determines the optimal render size for the given output size in the
 * selected quality mode.  If the output size or the quality mode changed, the
 * DLSS feature is released, to be recreated by the next call to evaluate().
 */
bool VulkanDlssUpscaler::
choose_render_size(int out_width, int out_height, int &width, int &height) {
  if (_params == nullptr) {
    return false;
  }
  unsigned rw = 0, rh = 0, maxw = 0, maxh = 0, minw = 0, minh = 0;
  float sharp = 0;
  NVSDK_NGX_Result r = NGX_DLSS_GET_OPTIMAL_SETTINGS(_params, (unsigned)out_width, (unsigned)out_height,
                                                     perf_value(get_quality()), &rw, &rh, &maxw, &maxh,
                                                     &minw, &minh, &sharp);
  if (NVSDK_NGX_FAILED(r) || rw == 0 || rh == 0) {
    vulkandisplay_cat.error()
      << "DLSS does not support an output size of " << out_width << "x"
      << out_height << ".\n";
    return false;
  }
  width = (int)rw;
  height = (int)rh;
  if (_feature != nullptr && (out_width != _feature_out_width || out_height != _feature_out_height ||
                              get_quality() != _feature_quality)) {
    // The feature may still be in use by frames in flight.
    vkDeviceWaitIdle(_gsg->get_vk_device());
    NVSDK_NGX_VULKAN_ReleaseFeature(_feature);
    _feature = nullptr;
  }
  return true;
}

/**
 * Returns true, since DLSS needs a camera jitter and motion vectors.
 */
bool VulkanDlssUpscaler::
wants_jitter() const {
  return true;
}

/**
 * Returns true, since DLSS writes the upscaled image to an output texture.
 */
bool VulkanDlssUpscaler::
has_output_texture() const {
  return true;
}

/**
 * Releases the DLSS feature and shuts down NGX.
 */
void VulkanDlssUpscaler::
release_backend() {
  if (_gsg == nullptr) {
    return;
  }
  vkDeviceWaitIdle(_gsg->get_vk_device());
  if (_feature != nullptr) {
    NVSDK_NGX_VULKAN_ReleaseFeature(_feature);
  }
  if (_params != nullptr) {
    NVSDK_NGX_VULKAN_DestroyParameters(_params);
  }
  // NGX is shared by all upscalers on the device, so it is only shut down
  // when the last one is released.
  if (_initialized) {
    _initialized = false;
    _gsg->_upscaler_backends.erase(this);
    if (--_gsg->_num_dlss_active == 0) {
      NVSDK_NGX_VULKAN_Shutdown1(_gsg->get_vk_device());
    }
  }
  _feature = nullptr;
  _params = nullptr;
  _ready = false;
  _gsg = nullptr;
}

/**
 * Records the commands to upscale the color source into the output texture,
 * using the depth and motion vectors, and leaves the output texture ready to
 * be sampled by the fragment shader.
 */
void VulkanDlssUpscaler::
evaluate(GraphicsStateGuardian *gsg) {
  VulkanGraphicsStateGuardian *vkgsg = (VulkanGraphicsStateGuardian *)gsg;
  if (!_ready || vkgsg != _gsg) {
    return;
  }
  Texture *color = get_color_source(), *depth = get_depth_texture(), *motion = get_motion_texture();
  Texture *output = get_output_texture();
  const VkPipelineStageFlags2 stage = VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT;
  VulkanTextureContext *c = vkgsg->use_texture(color, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, stage,
                                               VK_ACCESS_2_SHADER_READ_BIT, false);
  VulkanTextureContext *d = vkgsg->use_texture(depth, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, stage,
                                               VK_ACCESS_2_SHADER_READ_BIT, false);
  VulkanTextureContext *m = vkgsg->use_texture(motion, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, stage,
                                               VK_ACCESS_2_SHADER_READ_BIT, false);
  if (!c || !d || !m || c->_image == VK_NULL_HANDLE || d->_image == VK_NULL_HANDLE ||
      m->_image == VK_NULL_HANDLE) {
    // The inputs have not been rendered yet.  The output texture keeps its
    // clear color.
    return;
  }
  int rw = get_render_width(), rh = get_render_height();
  if (color->get_x_size() < rw || color->get_y_size() < rh ||
      depth->get_x_size() < rw || depth->get_y_size() < rh ||
      motion->get_x_size() < rw || motion->get_y_size() < rh) {
    // An input, such as a color source set by the application, has not yet
    // followed a change of the render size.  Skip this frame, and start over
    // with a fresh history once the sizes agree.  Rather than showing the
    // stale or undefined contents of the output, stretch the color image.
    reset_history();
    stretch_color(vkgsg, color, output);
    return;
  }
  VulkanTextureContext *o = vkgsg->use_texture(output, VK_IMAGE_LAYOUT_GENERAL, stage,
                                               VK_ACCESS_2_SHADER_READ_BIT | VK_ACCESS_2_SHADER_WRITE_BIT, true);
  if (o == nullptr || o->_image == VK_NULL_HANDLE) {
    return;
  }
  vkgsg->flush_barriers();
  VkCommandBuffer cmd = vkgsg->get_command_buffer();
  bool reset = take_reset();
  if (_feature == nullptr) {
    NVSDK_NGX_DLSS_Create_Params create = {};
    create.Feature.InWidth = (unsigned)rw;
    create.Feature.InHeight = (unsigned)rh;
    create.Feature.InTargetWidth = (unsigned)output->get_x_size();
    create.Feature.InTargetHeight = (unsigned)output->get_y_size();
    create.Feature.InPerfQualityValue = perf_value(get_quality());
    create.InFeatureCreateFlags = NVSDK_NGX_DLSS_Feature_Flags_MVLowRes | NVSDK_NGX_DLSS_Feature_Flags_AutoExposure;
    NVSDK_NGX_Result r = NGX_VULKAN_CREATE_DLSS_EXT(cmd, 1, 1, &_feature, _params, &create);
    if (NVSDK_NGX_FAILED(r)) {
      vulkandisplay_cat.error()
        << "Failed to create DLSS feature.\n";
      _ready = false;
      return;
    }
    _feature_out_width = output->get_x_size();
    _feature_out_height = output->get_y_size();
    _feature_quality = get_quality();
    reset = true;
  }
  // Since the scene buffer is inverted (its first row is the bottom of the
  // image), the y axis of DLSS's image space points up, like that of NDC.  The
  // motion vectors, which point from the current to the previous position,
  // can therefore be passed as they are.  DLSS expects the jitter as the
  // offset of the sample within the pixel, which is opposite to the shift
  // that the film offset applies to the image.
  LVecBase2 jitter = get_jitter();
  NVSDK_NGX_Resource_VK rc = ngx_resource(c, color, false, false);
  NVSDK_NGX_Resource_VK rd = ngx_resource(d, depth, true, false);
  NVSDK_NGX_Resource_VK rm = ngx_resource(m, motion, false, false);
  NVSDK_NGX_Resource_VK ro = ngx_resource(o, output, false, true);
  NVSDK_NGX_VK_DLSS_Eval_Params ev = {};
  ev.Feature.pInColor = &rc;
  ev.Feature.pInOutput = &ro;
  ev.pInDepth = &rd;
  ev.pInMotionVectors = &rm;
  ev.InJitterOffsetX = (float)-jitter[0];
  ev.InJitterOffsetY = (float)-jitter[1];
  ev.InRenderSubrectDimensions.Width = (unsigned)rw;
  ev.InRenderSubrectDimensions.Height = (unsigned)rh;
  ev.InReset = reset ? 1 : 0;
  ev.InMVScaleX = 1.0f;
  ev.InMVScaleY = 1.0f;
  ev.InFrameTimeDeltaInMsec = (float)(get_frame_dt() * 1000.0);
  NVSDK_NGX_Result r = NGX_VULKAN_EVALUATE_DLSS_EXT(cmd, _feature, _params, &ev);
  if (NVSDK_NGX_FAILED(r)) {
    vulkandisplay_cat.error()
      << "Failed to evaluate DLSS (error 0x" << std::hex << (unsigned)r
      << std::dec << ").\n";
    // Recreate the feature on the next frame rather than giving up.
    NVSDK_NGX_VULKAN_ReleaseFeature(_feature);
    _feature = nullptr;
    stretch_color(vkgsg, color, output);
    return;
  }
  // DLSS writes the output as a storage image; transition it so that it can
  // be sampled by the card that displays it.
  vkgsg->use_texture(output, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT,
                     VK_ACCESS_2_SHADER_READ_BIT, false);
  vkgsg->flush_barriers();
}

/**
 * Fills the output texture with the color image, stretched to the output size,
 * for a frame that DLSS can't upscale.
 */
void VulkanDlssUpscaler::
stretch_color(VulkanGraphicsStateGuardian *vkgsg, Texture *color, Texture *output) {
  VulkanTextureContext *c = vkgsg->use_texture(color, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                                               VK_PIPELINE_STAGE_2_BLIT_BIT,
                                               VK_ACCESS_2_TRANSFER_READ_BIT, false);
  VulkanTextureContext *o = vkgsg->use_texture(output, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                                               VK_PIPELINE_STAGE_2_BLIT_BIT,
                                               VK_ACCESS_2_TRANSFER_WRITE_BIT, true);
  if (c == nullptr || o == nullptr || c->_image == VK_NULL_HANDLE || o->_image == VK_NULL_HANDLE) {
    return;
  }
  vkgsg->flush_barriers();

  VkImageBlit region = {};
  region.srcSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
  region.srcSubresource.layerCount = 1;
  region.srcOffsets[1].x = std::min((int)c->_extent.width, get_render_width());
  region.srcOffsets[1].y = std::min((int)c->_extent.height, get_render_height());
  region.srcOffsets[1].z = 1;
  region.dstSubresource = region.srcSubresource;
  region.dstOffsets[1].x = (int)o->_extent.width;
  region.dstOffsets[1].y = (int)o->_extent.height;
  region.dstOffsets[1].z = 1;
  vkCmdBlitImage(vkgsg->get_command_buffer(), c->_image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                 o->_image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &region, VK_FILTER_LINEAR);

  vkgsg->use_texture(output, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT,
                     VK_ACCESS_2_SHADER_READ_BIT, false);
  vkgsg->flush_barriers();
}

#endif  // HAVE_DLSS
