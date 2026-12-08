/**
 * PANDA 3D SOFTWARE
 * Copyright (c) Carnegie Mellon University.  All rights reserved.
 *
 * All use of this software is subject to the terms of the revised BSD
 * license.  You should have received a copy of this license along
 * with this source code in a file named "LICENSE."
 *
 * @file upscaler.h
 * @author mghost99
 * @date 2026-12-08
 */

#ifndef UPSCALER_H
#define UPSCALER_H

#include "pandabase.h"
#include "typedReferenceCount.h"
#include "nodePath.h"
#include "texture.h"
#include "shader.h"
#include "lens.h"
#include "drawMask.h"
#include "updateSeq.h"
#include "pvector.h"
#include "pmap.h"

class GraphicsOutput;
class GraphicsStateGuardian;
class DisplayRegion;

/**
 * Renders the 3D display region of a window or buffer at a reduced resolution
 * and reconstructs a full-resolution image from it, using a temporal
 * upscaling technique implemented by the graphics back-end, such as NVIDIA
 * DLSS.  It is enabled with GraphicsOutput::set_upscaler().
 *
 * While attached, the display region renders into an internal buffer at the
 * render size that the back-end chooses for the output's size, with a
 * sub-pixel camera jitter applied through the lens's film offset.  A second
 * buffer renders the screen-space motion vectors.  The back-end combines these
 * into an output texture that is shown on the output in place of the original
 * display region.  Resizing the output resizes all of this automatically.
 *
 * The motion pass draws every object with a built-in shader that reprojects
 * it with the previous frame's camera.  Nodes that move need to be registered
 * with track_motion().  Nodes whose vertex shader displaces the vertices can
 * be given their own shader for the motion pass with set_motion_shader(); it
 * receives the following inputs:
 *
 *   mat4 u_mvViewProj, u_mvPrevViewProj  // unjittered world-to-clip
 *   mat4 u_mvWorldDelta                  // this frame's world to last frame's
 *   vec2 u_mvRenderSize
 *
 * and should write vec4((prev_ndc - cur_ndc) * 0.5 * u_mvRenderSize, 0, 1).
 * Nodes such as particles can be excluded with exclude_from_motion().
 *
 * Upscaler::make("none") creates an upscaler that renders at the output's
 * size without jitter, which is useful as a render-to-texture setup with a
 * hook for a post-processing pass (see set_color_source()).
 */
class EXPCL_PANDA_DISPLAY Upscaler : public TypedReferenceCount {
PUBLISHED:
  enum Quality {
    // Renders at the output's size, ie. anti-aliasing only (DLAA).
    Q_native,
    Q_quality,
    Q_balanced,
    Q_performance,
    Q_ultra_performance,
  };

  static PT(Upscaler) make(const std::string &name, Quality quality = Q_quality,
                           GraphicsStateGuardian *gsg = nullptr);
  static bool is_supported(const std::string &name, GraphicsStateGuardian *gsg);
  static std::string choose(GraphicsStateGuardian *gsg);
  static Quality parse_quality(const std::string &name);
  virtual ~Upscaler();

  virtual std::string get_name() const;
  void set_quality(Quality quality);
  INLINE Quality get_quality() const;
  INLINE bool is_active() const;
  MAKE_PROPERTY(name, get_name);
  MAKE_PROPERTY(quality, get_quality, set_quality);
  MAKE_PROPERTY(active, is_active);

  INLINE GraphicsOutput *get_output() const;
  INLINE GraphicsOutput *get_scene_buffer() const;
  INLINE GraphicsOutput *get_motion_buffer() const;
  MAKE_PROPERTY(output, get_output);
  MAKE_PROPERTY(scene_buffer, get_scene_buffer);
  MAKE_PROPERTY(motion_buffer, get_motion_buffer);

  INLINE Texture *get_color_texture() const;
  INLINE Texture *get_depth_texture() const;
  INLINE Texture *get_motion_texture() const;
  Texture *get_output_texture() const;
  MAKE_PROPERTY(color_texture, get_color_texture);
  MAKE_PROPERTY(depth_texture, get_depth_texture);
  MAKE_PROPERTY(motion_texture, get_motion_texture);
  MAKE_PROPERTY(output_texture, get_output_texture);

  INLINE int get_render_width() const;
  INLINE int get_render_height() const;
  INLINE LVecBase2 get_jitter() const;
  INLINE const LMatrix4 &get_view_projection() const;
  INLINE const LMatrix4 &get_prev_view_projection() const;
  MAKE_PROPERTY(render_width, get_render_width);
  MAKE_PROPERTY(render_height, get_render_height);
  MAKE_PROPERTY(jitter, get_jitter);

  void set_color_source(Texture *texture);
  INLINE Texture *get_color_source() const;
  MAKE_PROPERTY(color_source, get_color_source, set_color_source);

  void track_motion(const NodePath &np);
  void untrack_motion(const NodePath &np);
  void set_motion_shader(const NodePath &np, Shader *shader);
  void exclude_from_motion(NodePath np);
  INLINE DrawMask get_motion_camera_mask() const;

  void add_input_target(const NodePath &np);
  void remove_input_target(const NodePath &np);

  void set_texture_lod_bias(bool enable);
  INLINE bool get_texture_lod_bias() const;
  MAKE_PROPERTY(texture_lod_bias, get_texture_lod_bias, set_texture_lod_bias);
  void update_texture_lod_bias();

  void reset_history();
  INLINE UpdateSeq get_resize_seq() const;

public:
  typedef PT(Upscaler) (*Factory)(Quality quality);
  typedef bool (*SupportedFunc)(GraphicsStateGuardian *gsg);
  static void register_factory(const std::string &name, Factory factory,
                               int priority = 0, SupportedFunc supported = nullptr);

  bool attach(GraphicsOutput *output, DisplayRegion *region);
  void detach();
  void prepare_frame(Thread *current_thread);

  bool take_reset();
  INLINE double get_frame_dt() const;

  virtual bool init_backend(GraphicsStateGuardian *gsg, int out_width, int out_height);
  virtual bool choose_render_size(int out_width, int out_height, int &width, int &height);
  virtual bool wants_jitter() const;
  virtual bool has_output_texture() const;
  virtual void evaluate(GraphicsStateGuardian *gsg);
  virtual void release_backend();

protected:
  explicit Upscaler(Quality quality);

private:
  void update_clears();
  bool make_buffers();
  void resize(int out_width, int out_height);
  void apply_lod_bias(PN_stdfloat bias);
  void restore_lod_bias();
  void update_card();

  Quality _quality;
  bool _quality_changed;
  GraphicsOutput *_output;
  PT(DisplayRegion) _region;
  PT(DisplayRegion) _card_region;
  NodePath _camera, _scene, _card_root, _card, _motion_camera;
  PT(Lens) _lens, _ref_lens;
  PT(GraphicsOutput) _scene_buffer, _motion_buffer;
  PT(Texture) _color, _depth, _motion, _out, _color_source;
  int _out_width, _out_height, _render_width, _render_height;
  unsigned int _jitter_index;
  LVecBase2 _jitter;
  LMatrix4 _view_proj, _prev_view_proj;
  bool _have_prev, _reset, _lod_bias;
  double _dt, _last_time;
  UpdateSeq _resize_seq;
  DrawMask _motion_mask;
  PT(Shader) _motion_shader;

  struct Tracked {
    NodePath _np;
    LMatrix4 _prev;
    bool _have_prev;
  };
  pvector<Tracked> _tracked;
  pvector<NodePath> _input_targets;
  pmap<std::string, PT(Shader)> _motion_shaders;
  int _next_motion_shader;

  // The textures whose LOD bias we changed, with the bias they had before.
  typedef pmap<PT(Texture), PN_stdfloat> BiasedTextures;
  BiasedTextures _biased_textures;

  struct FactoryEntry {
    Factory _factory;
    int _priority;
    SupportedFunc _supported;
  };
  typedef pmap<std::string, FactoryEntry> Factories;
  static Factories *_factories;

public:
  static TypeHandle get_class_type() {
    return _type_handle;
  }
  static void init_type() {
    TypedReferenceCount::init_type();
    register_type(_type_handle, "Upscaler",
                  TypedReferenceCount::get_class_type());
  }
  virtual TypeHandle get_type() const {
    return get_class_type();
  }
  virtual TypeHandle force_init_type() {init_type(); return get_class_type();}

private:
  static TypeHandle _type_handle;
};

#include "upscaler.I"

#endif
