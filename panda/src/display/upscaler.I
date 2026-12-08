/**
 * PANDA 3D SOFTWARE
 * Copyright (c) Carnegie Mellon University.  All rights reserved.
 *
 * All use of this software is subject to the terms of the revised BSD
 * license.  You should have received a copy of this license along
 * with this source code in a file named "LICENSE."
 *
 * @file upscaler.I
 * @author mghost99
 * @date 2026-12-08
 */

/**
 * Returns the quality mode this upscaler was created with, which determines
 * the ratio between the render size and the output size.
 */
INLINE Upscaler::Quality Upscaler::
get_quality() const {
  return _quality;
}

/**
 * Returns true if the upscaler is currently attached to an output.
 */
INLINE bool Upscaler::
is_active() const {
  return _output != nullptr && _scene_buffer != nullptr;
}

/**
 * Returns the output this upscaler is attached to, or NULL.
 */
INLINE GraphicsOutput *Upscaler::
get_output() const {
  return _output;
}

/**
 * Returns the buffer that the scene is rendered into, at the render size.
 */
INLINE GraphicsOutput *Upscaler::
get_scene_buffer() const {
  return _scene_buffer;
}

/**
 * Returns the buffer that the motion vectors are rendered into, or NULL if the
 * back-end does not use motion vectors.
 */
INLINE GraphicsOutput *Upscaler::
get_motion_buffer() const {
  return _motion_buffer;
}

/**
 * Returns the texture holding the rendered scene's color, at the render size.
 */
INLINE Texture *Upscaler::
get_color_texture() const {
  return _color;
}

/**
 * Returns the texture holding the rendered scene's depth, at the render size.
 */
INLINE Texture *Upscaler::
get_depth_texture() const {
  return _depth;
}

/**
 * Returns the texture holding the motion vectors, in render-size pixels,
 * pointing from the current frame to the previous one.  Returns NULL if the
 * back-end does not use motion vectors.
 */
INLINE Texture *Upscaler::
get_motion_texture() const {
  return _motion;
}

/**
 * Returns the width at which the scene is rendered.
 */
INLINE int Upscaler::
get_render_width() const {
  return _render_width;
}

/**
 * Returns the height at which the scene is rendered.
 */
INLINE int Upscaler::
get_render_height() const {
  return _render_height;
}

/**
 * Returns the current frame's sub-pixel camera jitter, in render-size pixels,
 * in the range -0.5 to 0.5.
 */
INLINE LVecBase2 Upscaler::
get_jitter() const {
  return _jitter;
}

/**
 * Returns the current frame's unjittered world-to-clip transform, relative to
 * the scene root.
 */
INLINE const LMatrix4 &Upscaler::
get_view_projection() const {
  return _view_proj;
}

/**
 * Returns the previous frame's unjittered world-to-clip transform.
 */
INLINE const LMatrix4 &Upscaler::
get_prev_view_projection() const {
  return _prev_view_proj;
}

/**
 * Returns the texture that is passed to the back-end as the color input; this
 * is the scene's color texture unless set_color_source() was called.
 */
INLINE Texture *Upscaler::
get_color_source() const {
  return (_color_source != nullptr) ? _color_source.p() : _color.p();
}

/**
 * Returns the draw mask of the camera that renders the motion vectors.
 */
INLINE DrawMask Upscaler::
get_motion_camera_mask() const {
  return _motion_mask;
}

/**
 * Returns true if textures in the scene are given a negative LOD bias to
 * compensate for the reduced render size.  See set_texture_lod_bias().
 */
INLINE bool Upscaler::
get_texture_lod_bias() const {
  return _lod_bias;
}

/**
 * Returns a sequence number that is incremented whenever the render size or
 * the output size changes.
 */
INLINE UpdateSeq Upscaler::
get_resize_seq() const {
  return _resize_seq;
}

/**
 * Returns the time elapsed since the previous frame, in seconds.  Intended
 * for back-ends.
 */
INLINE double Upscaler::
get_frame_dt() const {
  return _dt;
}
