/**
 * PANDA 3D SOFTWARE
 * Copyright (c) Carnegie Mellon University.  All rights reserved.
 *
 * All use of this software is subject to the terms of the revised BSD
 * license.  You should have received a copy of this license along
 * with this source code in a file named "LICENSE."
 *
 * @file vulkanDlssUpscaler.h
 * @author mghost99
 * @date 2026-12-08
 */

#ifndef VULKANDLSSUPSCALER_H
#define VULKANDLSSUPSCALER_H

#include "config_vulkandisplay.h"
#include "upscaler.h"

#ifdef HAVE_DLSS

struct NVSDK_NGX_Handle;
struct NVSDK_NGX_Parameter;
class VulkanGraphicsStateGuardian;

/**
 * Implements the Upscaler interface using NVIDIA DLSS super resolution.  It is
 * created with Upscaler::make("dlss"), or by make("auto") on a GPU that
 * supports it, and requires vulkan-dlss (or upscaler dlss or auto) to be set
 * before the window is opened, so that the Vulkan extensions it needs are
 * enabled.  The DLSS runtime library is searched for in the driver's
 * directory, the application's directory, the directory of the Panda3D
 * libraries and dlss-runtime-dir.
 */
class EXPCL_VULKANDISPLAY VulkanDlssUpscaler : public Upscaler {
public:
  VulkanDlssUpscaler(Quality quality);
  virtual ~VulkanDlssUpscaler();

  static PT(Upscaler) make_dlss(Quality quality);
  static bool is_supported(GraphicsStateGuardian *gsg);
  static void get_extensions(pvector<std::string> &instance, pvector<std::string> &device);

  virtual std::string get_name() const override;
  virtual bool init_backend(GraphicsStateGuardian *gsg, int out_width, int out_height) override;
  virtual bool choose_render_size(int out_width, int out_height, int &width, int &height) override;
  virtual bool wants_jitter() const override;
  virtual void release_backend() override;
  virtual void evaluate(GraphicsStateGuardian *gsg) override;
  virtual bool has_output_texture() const override;

private:
  void stretch_color(VulkanGraphicsStateGuardian *vkgsg, Texture *color, Texture *output);

  VulkanGraphicsStateGuardian *_gsg;
  NVSDK_NGX_Parameter *_params;
  NVSDK_NGX_Handle *_feature;
  int _feature_out_width, _feature_out_height;
  Quality _feature_quality;
  bool _ready;
  // Whether NGX was initialized for this upscaler.
  bool _initialized;
  // Set while checking whether DLSS is supported, to report failures at the
  // debug level rather than as errors.
  bool _probe;

public:
  static TypeHandle get_class_type() {
    return _type_handle;
  }
  static void init_type() {
    Upscaler::init_type();
    register_type(_type_handle, "VulkanDlssUpscaler",
                  Upscaler::get_class_type());
  }
  virtual TypeHandle get_type() const {
    return get_class_type();
  }
  virtual TypeHandle force_init_type() {init_type(); return get_class_type();}

private:
  static TypeHandle _type_handle;
};

#endif  // HAVE_DLSS

#endif
