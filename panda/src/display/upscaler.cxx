/**
 * PANDA 3D SOFTWARE
 * Copyright (c) Carnegie Mellon University.  All rights reserved.
 *
 * All use of this software is subject to the terms of the revised BSD
 * license.  You should have received a copy of this license along
 * with this source code in a file named "LICENSE."
 *
 * @file upscaler.cxx
 * @author mghost99
 * @date 2026-12-08
 */

#include "upscaler.h"
#include "graphicsOutput.h"
#include "graphicsBuffer.h"
#include "graphicsEngine.h"
#include "graphicsStateGuardian.h"
#include "displayRegion.h"
#include "camera.h"
#include "orthographicLens.h"
#include "geom.h"
#include "geomNode.h"
#include "geomTristrips.h"
#include "geomVertexData.h"
#include "geomVertexWriter.h"
#include "shaderAttrib.h"
#include "string_utils.h"
#include "transparencyAttrib.h"
#include "textureCollection.h"
#include "clockObject.h"
#include "config_display.h"

#include <cmath>
#include <climits>

TypeHandle Upscaler::_type_handle;
Upscaler::Factories *Upscaler::_factories = nullptr;

// The shaders that render the motion vectors for objects that don't have a
// motion shader of their own.  The vertex shader computes the current and
// previous clip-space position of each vertex; the fragment shader writes the
// difference in render-size pixels.
static const char *const motion_vertex_shader =
  "#version 330\n"
  "uniform mat4 p3d_ModelViewProjectionMatrix;\n"
  "uniform mat4 p3d_ModelMatrix;\n"
  "uniform mat4 u_mvViewProj;\n"
  "uniform mat4 u_mvPrevViewProj;\n"
  "uniform mat4 u_mvWorldDelta;\n"
  "in vec4 p3d_Vertex;\n"
  "out vec4 v_cur;\n"
  "out vec4 v_prev;\n"
  "void main() {\n"
  "  vec4 w = p3d_ModelMatrix * p3d_Vertex;\n"
  "  v_cur = u_mvViewProj * w;\n"
  "  v_prev = u_mvPrevViewProj * (u_mvWorldDelta * w);\n"
  "  gl_Position = p3d_ModelViewProjectionMatrix * p3d_Vertex;\n"
  "}\n";

static const char *const motion_fragment_shader =
  "#version 330\n"
  "uniform vec2 u_mvRenderSize;\n"
  "in vec4 v_cur;\n"
  "in vec4 v_prev;\n"
  "out vec4 p3d_FragColor;\n"
  "void main() {\n"
  "  vec2 cur = v_cur.xy / v_cur.w;\n"
  "  vec2 prev = v_prev.xy / v_prev.w;\n"
  "  p3d_FragColor = vec4((prev - cur) * 0.5 * u_mvRenderSize, 0.0, 1.0);\n"
  "}\n";

// The tag key that the motion camera uses to select per-node motion shaders.
static const char *const motion_tag_key = "p3d-motion";

/**
 * Returns the n-th element of the Halton sequence with the given base, in the
 * range 0 to 1.
 */
static float
halton(unsigned int n, unsigned int base) {
  float f = 1.0f;
  float result = 0.0f;
  for (; n > 0; n /= base) {
    f /= (float)base;
    result += f * (float)(n % base);
  }
  return result;
}

/**
 * Creates an upscaler with the given back-end and quality mode, which may be
 * passed to GraphicsOutput::set_upscaler().  "none" creates an upscaler that
 * renders at the output's size; other names, such as "dlss", are registered by
 * the display module that implements them, which must therefore already have
 * been loaded.  Returns NULL if no such back-end is available.
 *
 * "auto" selects the back-end with the highest priority that the given GSG
 * supports, see choose(), and returns NULL if there is none, in which case
 * the scene should be rendered without an upscaler.
 */
PT(Upscaler) Upscaler::
make(const std::string &name, Quality quality, GraphicsStateGuardian *gsg) {
  if (name == "auto") {
    if (gsg == nullptr) {
      display_cat.error()
        << "Upscaler::make(\"auto\") requires a GraphicsStateGuardian.\n";
      return nullptr;
    }
    std::string chosen = choose(gsg);
    if (chosen == "none") {
      return nullptr;
    }
    return make(chosen, quality, gsg);
  }
  if (name.empty() || name == "none") {
    return new Upscaler(quality);
  }
  if (_factories != nullptr) {
    Factories::const_iterator it = _factories->find(name);
    if (it != _factories->end()) {
      return (*it).second._factory(quality);
    }
  }
  display_cat.error()
    << "No upscaler \"" << name << "\" is available.\n";
  return nullptr;
}

/**
 * Returns true if the back-end with the given name is available and can be
 * used with the given GSG.  "none" is always supported.
 */
bool Upscaler::
is_supported(const std::string &name, GraphicsStateGuardian *gsg) {
  if (name.empty() || name == "none") {
    return true;
  }
  if (name == "auto") {
    return gsg != nullptr && choose(gsg) != "none";
  }
  if (_factories == nullptr || gsg == nullptr) {
    return false;
  }
  Factories::const_iterator it = _factories->find(name);
  if (it == _factories->end()) {
    return false;
  }
  const FactoryEntry &entry = (*it).second;
  return entry._supported == nullptr || entry._supported(gsg);
}

/**
 * Returns the name of the back-end that make("auto") selects for the given
 * GSG: the registered back-end with the highest priority that reports that it
 * supports the GSG, or "none" if there is no such back-end.  The decision is
 * logged the first time it is made for a GSG.
 */
std::string Upscaler::
choose(GraphicsStateGuardian *gsg) {
  nassertr(gsg != nullptr, "none");
  std::string best = "none";
  int best_priority = 0;
  if (_factories != nullptr) {
    for (const auto &item : *_factories) {
      const FactoryEntry &entry = item.second;
      if (entry._supported == nullptr) {
        // Back-ends that cannot tell whether they are supported are only used
        // when asked for by name.
        continue;
      }
      if ((best == "none" || entry._priority > best_priority) && entry._supported(gsg)) {
        best = item.first;
        best_priority = entry._priority;
      }
    }
  }

  static const GraphicsStateGuardian *logged_gsg = nullptr;
  static std::string logged_choice;
  if (gsg != logged_gsg || best != logged_choice) {
    logged_gsg = gsg;
    logged_choice = best;
    if (best == "none") {
      display_cat.info()
        << "No upscaler is supported on " << gsg->get_driver_renderer()
        << "; rendering without upscaling.\n";
    } else {
      display_cat.info()
        << "Using " << upcase(best) << " upscaler on " << gsg->get_driver_renderer() << "\n";
    }
  }
  return best;
}

/**
 * Returns the Quality value corresponding to the given string, which is one
 * of "native", "quality", "balanced", "performance" or "ultra-performance".
 */
Upscaler::Quality Upscaler::
parse_quality(const std::string &name) {
  if (name == "native" || name == "dlaa") {
    return Q_native;
  }
  else if (name == "quality") {
    return Q_quality;
  }
  else if (name == "balanced") {
    return Q_balanced;
  }
  else if (name == "performance") {
    return Q_performance;
  }
  else if (name == "ultra-performance") {
    return Q_ultra_performance;
  }
  display_cat.error()
    << "Invalid upscaler quality: " << name << "\n";
  return Q_quality;
}

/**
 * Registers a function that creates an upscaler for the given back-end name.
 * This is called by display modules when they are initialized.  If a function
 * is given that reports whether a GSG supports the back-end, the back-end may
 * also be selected by make("auto"), which prefers the back-end with the
 * highest priority.
 */
void Upscaler::
register_factory(const std::string &name, Factory factory, int priority, SupportedFunc supported) {
  if (_factories == nullptr) {
    _factories = new Factories;
  }
  FactoryEntry entry;
  entry._factory = factory;
  entry._priority = priority;
  entry._supported = supported;
  (*_factories)[name] = entry;
}

/**
 *
 */
Upscaler::
Upscaler(Quality quality) :
  _quality(quality),
  _quality_changed(false),
  _output(nullptr),
  _out_width(0),
  _out_height(0),
  _render_width(0),
  _render_height(0),
  _jitter_index(0),
  _jitter(0, 0),
  _view_proj(LMatrix4::ident_mat()),
  _prev_view_proj(LMatrix4::ident_mat()),
  _have_prev(false),
  _reset(true),
  _lod_bias(true),
  _dt(1.0 / 60.0),
  _last_time(-1.0),
  _motion_mask(DrawMask::bit(29)),
  _next_motion_shader(0)
{
}

/**
 *
 */
Upscaler::
~Upscaler() {
}

/**
 * Returns the name of the back-end, as passed to make().
 */
std::string Upscaler::
get_name() const {
  return "none";
}

/**
 * Returns the texture that is displayed on the output: the upscaled image, or
 * the color source if the back-end does not produce an output texture.
 */
Texture *Upscaler::
get_output_texture() const {
  if (_out != nullptr) {
    return _out;
  }
  return get_color_source();
}

/**
 * Changes the quality mode.  If the upscaler is attached, it switches to the
 * render size of the new mode at the start of the next frame.  This is much
 * faster than replacing the upscaler, since the back-end stays initialized.
 */
void Upscaler::
set_quality(Quality quality) {
  if (quality != _quality) {
    _quality = quality;
    _quality_changed = true;
  }
}

/**
 * Specifies a texture, at the render size, to pass to the back-end instead of
 * the scene's color texture.  This allows inserting a post-processing pass,
 * such as ray-traced reflections, between rendering the scene and upscaling
 * it.  Passing NULL restores the scene's color texture.
 */
void Upscaler::
set_color_source(Texture *texture) {
  _color_source = texture;
  update_card();
}

/**
 * Indicates that the given node moves, so that the motion pass takes the
 * change in its transform since the previous frame into account.  Nodes that
 * don't move relative to the scene root need not be registered.
 */
void Upscaler::
track_motion(const NodePath &np) {
  for (const Tracked &tracked : _tracked) {
    if (tracked._np == np) {
      return;
    }
  }
  _tracked.push_back({np, LMatrix4::ident_mat(), false});
}

/**
 * Undoes the effect of a previous call to track_motion().
 */
void Upscaler::
untrack_motion(const NodePath &np) {
  for (auto it = _tracked.begin(); it != _tracked.end(); ++it) {
    if ((*it)._np == np) {
      NodePath(np).clear_shader_input("u_mvWorldDelta");
      _tracked.erase(it);
      return;
    }
  }
}

/**
 * Specifies the shader with which the given node is drawn in the motion pass,
 * instead of the built-in shader.  This is needed for nodes whose vertex
 * shader displaces the vertices.  See the class description for the inputs
 * that the shader receives.
 */
void Upscaler::
set_motion_shader(const NodePath &np, Shader *shader) {
  nassertv(!np.is_empty());
  std::string key = std::to_string(_next_motion_shader++);
  NodePath(np).set_tag(motion_tag_key, key);
  _motion_shaders[key] = shader;

  if (!_motion_camera.is_empty()) {
    Camera *camera = DCAST(Camera, _motion_camera.node());
    camera->set_tag_state(key, RenderState::make(ShaderAttrib::make(shader, 1001)));
  }
}

/**
 * Prevents the given node from being rendered in the motion pass.  This is
 * appropriate for particles and other nodes without a meaningful motion.
 */
void Upscaler::
exclude_from_motion(NodePath np) {
  np.hide(_motion_mask);
}

/**
 * Specifies whether textures in the scene are given a LOD bias of log2(render
 * size / output size), so that they are sampled with the level of detail
 * appropriate for the output resolution.  This is on by default.
 *
 * The bias is applied to the default sampler of each texture found under the
 * scene root when the upscaler is attached or resized, or when
 * update_texture_lod_bias() is called, and it is added to the bias the texture
 * already had.  The original values are restored when the upscaler is
 * detached or this is turned off.  Note that a texture that is also used
 * outside of the upscaled scene receives the bias there too.
 */
void Upscaler::
set_texture_lod_bias(bool enable) {
  if (_lod_bias != enable) {
    _lod_bias = enable;
    if (enable) {
      update_texture_lod_bias();
    } else {
      restore_lod_bias();
    }
  }
}

/**
 * Applies the texture LOD bias to the textures that were added to the scene
 * since the upscaler was attached or last resized.  See
 * set_texture_lod_bias().
 */
void Upscaler::
update_texture_lod_bias() {
  if (_lod_bias && is_active() && _out_width > 0 && _render_width > 0) {
    apply_lod_bias(std::log2((PN_stdfloat)_render_width / (PN_stdfloat)_out_width));
  }
}

/**
 * Makes the given node receive the u_upscalerJitter shader input as well.
 *
 * Every frame, before the cull traversal, the upscaler sets this input on the
 * scene root: its x and y components contain the shift in normalized device
 * coordinates that the jitter applies to the image (so that unjittered NDC =
 * jittered NDC - xy), and its z and w components contain the render size.
 * This is needed by passes that reconstruct positions from the depth buffer.
 * This method is useful for passes that are not part of the scene graph,
 * such as compute shaders rendered by another buffer.
 */
void Upscaler::
add_input_target(const NodePath &np) {
  for (const NodePath &target : _input_targets) {
    if (target == np) {
      return;
    }
  }
  _input_targets.push_back(np);
  NodePath(np).set_shader_input("u_upscalerJitter",
    LVecBase4f(0, 0, (float)_render_width, (float)_render_height));
}

/**
 * Undoes the effect of a previous call to add_input_target().
 */
void Upscaler::
remove_input_target(const NodePath &np) {
  for (auto it = _input_targets.begin(); it != _input_targets.end(); ++it) {
    if (*it == np) {
      _input_targets.erase(it);
      return;
    }
  }
}

/**
 * Discards the accumulated history in the next frame.  This should be called
 * after a camera cut.
 */
void Upscaler::
reset_history() {
  _reset = true;
  _have_prev = false;
  for (Tracked &tracked : _tracked) {
    tracked._have_prev = false;
  }
}

/**
 * Returns true if the back-end should discard its history in this frame, and
 * clears the flag.  Intended for back-ends.
 */
bool Upscaler::
take_reset() {
  bool reset = _reset;
  _reset = false;
  return reset;
}

/**
 * Called when the upscaler is attached to an output, to initialize the
 * back-end.  Returns false if the back-end cannot run on this GSG.
 */
bool Upscaler::
init_backend(GraphicsStateGuardian *gsg, int out_width, int out_height) {
  return true;
}

/**
 * Called to determine the render size for the given output size.  The default
 * implementation renders at the output size.
 */
bool Upscaler::
choose_render_size(int out_width, int out_height, int &width, int &height) {
  width = out_width;
  height = out_height;
  return true;
}

/**
 * Should be overridden to return true if the back-end needs a sub-pixel camera
 * jitter and motion vectors.
 */
bool Upscaler::
wants_jitter() const {
  return false;
}

/**
 * Should be overridden to return true if the back-end writes the upscaled
 * image into an output texture.  Otherwise, the color source is displayed
 * directly.
 */
bool Upscaler::
has_output_texture() const {
  return false;
}

/**
 * Called by the GSG on the draw thread, after the scene and motion buffers
 * have been rendered and before the output is rendered, to record the upscale
 * of the color source into the output texture.
 */
void Upscaler::
evaluate(GraphicsStateGuardian *gsg) {
}

/**
 * Called when the upscaler is detached, to release the back-end's resources.
 */
void Upscaler::
release_backend() {
}

/**
 * Takes over the given display region of the output, or the lowest-sorted
 * active display region with a perspective camera if region is NULL.  Called
 * by GraphicsOutput::set_upscaler(); returns false on failure.
 */
bool Upscaler::
attach(GraphicsOutput *output, DisplayRegion *region) {
  nassertr(output != nullptr, false);
  nassertr(_output == nullptr, false);

  if (region == nullptr) {
    int best_sort = INT_MAX;
    for (int i = 0; i < output->get_num_active_display_regions(); ++i) {
      DisplayRegion *dr = output->get_active_display_region(i);
      NodePath camera = dr->get_camera();
      if (camera.is_empty() || !camera.node()->is_of_type(Camera::get_class_type())) {
        continue;
      }
      Lens *lens = DCAST(Camera, camera.node())->get_lens();
      if (lens == nullptr || lens->is_orthographic()) {
        continue;
      }
      if (dr->get_sort() < best_sort) {
        best_sort = dr->get_sort();
        region = dr;
      }
    }
  }
  if (region == nullptr || region->get_camera().is_empty()) {
    display_cat.error()
      << "Output " << output->get_name() << " has no 3-D display region to upscale.\n";
    return false;
  }

  _output = output;
  _region = region;
  _camera = region->get_camera();
  Camera *camera = DCAST(Camera, _camera.node());
  _lens = camera->get_lens();
  _scene = camera->get_scene();
  if (_scene.is_empty()) {
    _scene = _camera.get_top();
  }
  _out_width = output->get_x_size();
  _out_height = output->get_y_size();

  if (!init_backend(output->get_gsg(), _out_width, _out_height) ||
      !choose_render_size(_out_width, _out_height, _render_width, _render_height) ||
      !make_buffers()) {
    GraphicsEngine *engine = output->get_engine();
    if (_scene_buffer != nullptr) {
      engine->remove_window(_scene_buffer);
      _scene_buffer = nullptr;
    }
    if (_motion_buffer != nullptr) {
      engine->remove_window(_motion_buffer);
      _motion_buffer = nullptr;
    }
    release_backend();
    _output = nullptr;
    _region = nullptr;
    return false;
  }

  region->set_active(false);
  update_texture_lod_bias();
  _reset = true;

  if (display_cat.is_debug()) {
    display_cat.debug()
      << "Upscaler " << get_name() << " rendering at " << _render_width << "x"
      << _render_height << " for " << _out_width << "x" << _out_height
      << " output " << output->get_name() << "\n";
  }
  return true;
}

/**
 * Copies the clear color of the region, or failing that of the output, to the
 * scene buffer, so that a background color set after the upscaler was
 * attached is still honored.
 */
void Upscaler::
update_clears() {
  if (_scene_buffer == nullptr) {
    return;
  }
  if (_region->get_clear_color_active()) {
    _scene_buffer->set_clear_color_active(true);
    _scene_buffer->set_clear_color(_region->get_clear_color());
  } else {
    _scene_buffer->set_clear_color_active(_output->get_clear_color_active());
    _scene_buffer->set_clear_color(_output->get_clear_color());
  }
}

/**
 * Creates the scene and motion buffers, the output texture and the card that
 * displays the result on the output.
 */
bool Upscaler::
make_buffers() {
  GraphicsEngine *engine = _output->get_engine();
  WindowProperties props = WindowProperties::size(_render_width, _render_height);
  int flags = GraphicsPipe::BF_refuse_window | GraphicsPipe::BF_resizeable;

  FrameBufferProperties fb_props;
  fb_props.set_rgb_color(true);
  fb_props.set_rgba_bits(8, 8, 8, 8);
  fb_props.set_depth_bits(32);
  _scene_buffer = engine->make_output(_output->get_pipe(), _output->get_name() + "-upscaler-scene",
                                      _output->get_sort() - 10, fb_props, props, flags,
                                      _output->get_gsg(), _output);
  if (_scene_buffer == nullptr) {
    display_cat.error()
      << "Failed to create upscaler scene buffer.\n";
    return false;
  }

  // These are sampled texel-for-texel, so they must not be padded to a power
  // of two.
  _color = new Texture("upscaler-color");
  _color->set_auto_texture_scale(ATS_none);
  _depth = new Texture("upscaler-depth");
  _depth->set_auto_texture_scale(ATS_none);
  _scene_buffer->add_render_texture(_color, GraphicsOutput::RTM_bind_or_copy, GraphicsOutput::RTP_color);
  _scene_buffer->add_render_texture(_depth, GraphicsOutput::RTM_bind_or_copy, GraphicsOutput::RTP_depth);

  // Take over the clears of the region and the output.
  update_clears();
  _scene_buffer->set_clear_depth_active(true);

  DisplayRegion *scene_dr = _scene_buffer->make_display_region();
  scene_dr->set_camera(_camera);
  scene_dr->set_sort(_region->get_sort());

  if (wants_jitter()) {
    FrameBufferProperties mv_props;
    mv_props.set_rgb_color(true);
    mv_props.set_float_color(true);
    mv_props.set_rgba_bits(16, 16, 16, 16);
    mv_props.set_depth_bits(32);
    _motion_buffer = engine->make_output(_output->get_pipe(), _output->get_name() + "-upscaler-motion",
                                         _output->get_sort() - 9, mv_props, props, flags,
                                         _output->get_gsg(), _output);
    if (_motion_buffer == nullptr) {
      display_cat.error()
        << "Failed to create upscaler motion buffer.\n";
      return false;
    }
    _motion = new Texture("upscaler-motion");
    _motion->set_auto_texture_scale(ATS_none);
    _motion_buffer->add_render_texture(_motion, GraphicsOutput::RTM_bind_or_copy, GraphicsOutput::RTP_color);
    _motion_buffer->set_clear_color_active(true);
    _motion_buffer->set_clear_color(LColor(0, 0, 0, 0));
    _motion_buffer->set_clear_depth_active(true);

    // The motion camera shares the lens, and therefore the jitter, of the
    // scene camera.  Everything is rendered opaque with the motion shader.
    PT(Camera) camera = new Camera("upscaler-motion", _lens);
    camera->set_camera_mask(_motion_mask);
    camera->set_scene(_scene);
    camera->set_tag_state_key(motion_tag_key);
    for (const auto &item : _motion_shaders) {
      camera->set_tag_state(item.first, RenderState::make(ShaderAttrib::make(item.second, 1001)));
    }
    _motion_camera = _camera.attach_new_node(camera);
    _motion_shader = Shader::make(Shader::SL_GLSL, motion_vertex_shader, motion_fragment_shader);

    DisplayRegion *motion_dr = _motion_buffer->make_display_region();
    motion_dr->set_camera(_motion_camera);
  }

  if (has_output_texture()) {
    _out = new Texture("upscaler-output");
    _out->set_auto_texture_scale(ATS_none);
    _out->setup_2d_texture(_out_width, _out_height, Texture::T_half_float, Texture::F_rgba16);
    // The back-end may not produce an image on the first frames, so make sure
    // that the card doesn't show undefined contents in the meantime.
    _out->set_clear_color(LColor(0, 0, 0, 1));
  }

  // The result is displayed on a card covering the original region.
  _card_root = NodePath("upscaler-card");
  _card_root.set_depth_test(false);
  _card_root.set_depth_write(false);

  PT(OrthographicLens) lens = new OrthographicLens;
  lens->set_film_size(2, 2);
  lens->set_near_far(-1000, 1000);
  PT(Camera) card_camera = new Camera("upscaler-card-camera", lens);
  NodePath card_camera_np = _card_root.attach_new_node(card_camera);

  // A full-screen quad in the XZ plane, facing the card camera.
  PT(GeomVertexData) vdata = new GeomVertexData("upscaler-card", GeomVertexFormat::get_v3t2(), Geom::UH_static);
  vdata->unclean_set_num_rows(4);
  {
    GeomVertexWriter vertex(vdata, InternalName::get_vertex());
    GeomVertexWriter texcoord(vdata, InternalName::get_texcoord());
    vertex.set_data3(-1, 0, 1);
    texcoord.set_data2(0, 1);
    vertex.set_data3(-1, 0, -1);
    texcoord.set_data2(0, 0);
    vertex.set_data3(1, 0, 1);
    texcoord.set_data2(1, 1);
    vertex.set_data3(1, 0, -1);
    texcoord.set_data2(1, 0);
  }
  PT(GeomTristrips) strip = new GeomTristrips(Geom::UH_static);
  strip->add_next_vertices(4);
  strip->close_primitive();
  PT(Geom) geom = new Geom(vdata);
  geom->add_primitive(strip);
  PT(GeomNode) card_node = new GeomNode("upscaler-card");
  card_node->add_geom(geom);
  _card = _card_root.attach_new_node(card_node);

  _card_region = _output->make_display_region(_region->get_dimensions());
  _card_region->set_sort(_region->get_sort());
  _card_region->set_camera(card_camera_np);
  update_card();
  return true;
}

/**
 * Applies the output texture to the card.
 */
void Upscaler::
update_card() {
  if (_card.is_empty()) {
    return;
  }
  Texture *tex = get_output_texture();
  if (tex != nullptr) {
    tex->set_minfilter(SamplerState::FT_linear);
    tex->set_magfilter(SamplerState::FT_linear);
    tex->set_wrap_u(SamplerState::WM_clamp);
    tex->set_wrap_v(SamplerState::WM_clamp);
    _card.set_texture(tex, 1);
  }
}

/**
 * Restores the output's display region and releases the buffers and the
 * back-end.  Called by GraphicsOutput::clear_upscaler().
 */
void Upscaler::
detach() {
  if (_output == nullptr) {
    return;
  }
  GraphicsEngine *engine = _output->get_engine();
  if (_card_region != nullptr) {
    _output->remove_display_region(_card_region);
    _card_region = nullptr;
  }
  if (_region != nullptr) {
    _region->set_active(true);
  }
  if (_scene_buffer != nullptr) {
    engine->remove_window(_scene_buffer);
  }
  if (_motion_buffer != nullptr) {
    engine->remove_window(_motion_buffer);
  }
  if (!_motion_camera.is_empty()) {
    _motion_camera.remove_node();
  }
  if (_lens != nullptr) {
    _lens->set_film_offset(LVecBase2(0, 0));
  }
  for (Tracked &tracked : _tracked) {
    tracked._np.clear_shader_input("u_mvWorldDelta");
  }
  restore_lod_bias();
  release_backend();

  _card.clear();
  _card_root.clear();
  _scene_buffer = nullptr;
  _motion_buffer = nullptr;
  _output = nullptr;
  _region = nullptr;
}

/**
 * Adapts to a new output size.
 */
void Upscaler::
resize(int out_width, int out_height) {
  int width, height;
  if (!choose_render_size(out_width, out_height, width, height)) {
    return;
  }
  _out_width = out_width;
  _out_height = out_height;
  _render_width = width;
  _render_height = height;

  for (GraphicsOutput *buffer : {_scene_buffer.p(), _motion_buffer.p()}) {
    if (buffer != nullptr && buffer->is_of_type(GraphicsBuffer::get_class_type())) {
      DCAST(GraphicsBuffer, buffer)->set_size(width, height);
    }
  }
  if (_out != nullptr) {
    _out->setup_2d_texture(out_width, out_height, Texture::T_half_float, Texture::F_rgba16);
    update_card();
  }
  update_texture_lod_bias();
  reset_history();
  ++_resize_seq;

  if (display_cat.is_debug()) {
    display_cat.debug()
      << "Upscaler " << get_name() << " now rendering at " << width << "x"
      << height << " for " << out_width << "x" << out_height << " output\n";
  }
}

/**
 * Sets the LOD bias of the textures under the scene root to their original
 * value plus the given bias.
 */
void Upscaler::
apply_lod_bias(PN_stdfloat bias) {
  if (_scene.is_empty()) {
    return;
  }
  TextureCollection textures = _scene.find_all_textures();
  for (int i = 0; i < textures.get_num_textures(); ++i) {
    Texture *tex = textures.get_texture(i);
    if (tex == _color || tex == _depth || tex == _motion || tex == _out) {
      continue;
    }
    SamplerState sampler = tex->get_default_sampler();
    BiasedTextures::iterator it = _biased_textures.find(tex);
    if (it == _biased_textures.end()) {
      it = _biased_textures.insert(BiasedTextures::value_type(tex, sampler.get_lod_bias())).first;
    }
    PN_stdfloat new_bias = (*it).second + bias;
    if (sampler.get_lod_bias() != new_bias) {
      sampler.set_lod_bias(new_bias);
      tex->set_default_sampler(sampler);
    }
  }
}

/**
 * Restores the original LOD bias of the textures that apply_lod_bias()
 * changed.
 */
void Upscaler::
restore_lod_bias() {
  for (const auto &item : _biased_textures) {
    SamplerState sampler = item.first->get_default_sampler();
    if (sampler.get_lod_bias() != item.second) {
      sampler.set_lod_bias(item.second);
      item.first->set_default_sampler(sampler);
    }
  }
  _biased_textures.clear();
}

/**
 * Called by the GraphicsEngine every frame, before the cull traversal.
 * Follows the output's size, applies this frame's jitter to the lens, and
 * updates the inputs of the motion pass.
 */
void Upscaler::
prepare_frame(Thread *current_thread) {
  if (!is_active()) {
    return;
  }
  int width = _output->get_x_size();
  int height = _output->get_y_size();
  if (width > 0 && height > 0 &&
      (width != _out_width || height != _out_height || _quality_changed)) {
    _quality_changed = false;
    resize(width, height);
  }
  update_clears();

  double now = ClockObject::get_global_clock()->get_frame_time(current_thread);
  if (_last_time >= 0.0 && now > _last_time) {
    _dt = now - _last_time;
  }
  _last_time = now;

  // We own the lens's film offset, which carries the jitter.  Keep an
  // unjittered copy for computing the motion vectors.
  _lens->set_film_offset(LVecBase2(0, 0));
  _ref_lens = _lens->make_copy();

  if (wants_jitter()) {
    // Cycle through the first 32 points of the Halton (2, 3) sequence.
    _jitter_index = _jitter_index % 32 + 1;
    _jitter.set(halton(_jitter_index, 2) - 0.5f, halton(_jitter_index, 3) - 0.5f);
    LVecBase2 film_size = _lens->get_film_size();
    _lens->set_film_offset(LVecBase2(_jitter[0] * film_size[0] / _render_width,
                                     _jitter[1] * film_size[1] / _render_height));
  } else {
    _jitter.set(0, 0);
  }

  LMatrix4 view = invert(_camera.get_mat(_scene));
  LMatrix4 view_proj = view * _ref_lens->get_projection_mat();
  _prev_view_proj = _have_prev ? _view_proj : view_proj;
  _view_proj = view_proj;
  _have_prev = true;

  // Determine the NDC shift of the jittered image by projecting a point on
  // the view axis through both lenses.
  LVecBase4 forward(_ref_lens->get_view_vector(), 1);
  LVecBase4 jittered = forward * _lens->get_projection_mat();
  LVecBase4 unjittered = forward * _ref_lens->get_projection_mat();
  LVecBase4f jitter_input(0, 0, (float)_render_width, (float)_render_height);
  if (jittered[3] != 0 && unjittered[3] != 0) {
    jitter_input[0] = (float)(jittered[0] / jittered[3] - unjittered[0] / unjittered[3]);
    jitter_input[1] = (float)(jittered[1] / jittered[3] - unjittered[1] / unjittered[3]);
  }
  _scene.set_shader_input("u_upscalerJitter", jitter_input);
  for (NodePath &target : _input_targets) {
    if (!target.is_empty()) {
      target.set_shader_input("u_upscalerJitter", jitter_input);
    }
  }

  if (!_motion_camera.is_empty()) {
    // The motion shader is applied with a priority, so that the nodes' own
    // shader inputs are still merged in, and transparency is overridden.
    CPT(RenderAttrib) attrib = ShaderAttrib::make(_motion_shader, 1000);
    const ShaderAttrib *sattr = DCAST(ShaderAttrib, attrib);
    attrib = sattr->set_shader_input(ShaderInput("u_mvViewProj", LCAST(float, _view_proj)));
    sattr = DCAST(ShaderAttrib, attrib);
    attrib = sattr->set_shader_input(ShaderInput("u_mvPrevViewProj", LCAST(float, _prev_view_proj)));
    sattr = DCAST(ShaderAttrib, attrib);
    attrib = sattr->set_shader_input(ShaderInput("u_mvWorldDelta", LMatrix4f::ident_mat()));
    sattr = DCAST(ShaderAttrib, attrib);
    attrib = sattr->set_shader_input(ShaderInput("u_mvRenderSize",
      LVecBase2f((float)_render_width, (float)_render_height)));

    CPT(RenderState) state = RenderState::make(attrib);
    state = state->set_attrib(TransparencyAttrib::make(TransparencyAttrib::M_none), 1000);
    DCAST(Camera, _motion_camera.node())->set_initial_state(state);

    for (Tracked &tracked : _tracked) {
      if (tracked._np.is_empty()) {
        continue;
      }
      LMatrix4 mat = tracked._np.get_mat(_scene);
      if (!tracked._have_prev) {
        tracked._prev = mat;
        tracked._have_prev = true;
      }
      tracked._np.set_shader_input("u_mvWorldDelta", LCAST(float, invert(mat) * tracked._prev));
      tracked._prev = mat;
    }
  }
}
