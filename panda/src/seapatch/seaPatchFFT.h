/**
 * PANDA 3D SOFTWARE
 * Copyright (c) Carnegie Mellon University.  All rights reserved.
 *
 * All use of this software is subject to the terms of the revised BSD
 * license.  You should have received a copy of this license along
 * with this source code in a file named "LICENSE."
 *
 * @file seaPatchFFT.h
 */

#ifndef SEAPATCHFFT_H
#define SEAPATCHFFT_H

#include "piratesbase.h"
#include "typedReferenceCount.h"
#include "nodePath.h"
#include "texture.h"
#include "shaderBuffer.h"
#include "graphicsOutput.h"
#include "pointerToArray.h"
#include "luse.h"

/**
 * The detail waves of the sea as a Tessendorf FFT ocean, evolved on the GPU
 * with compute shaders.  A wind-driven spectrum (JONSWAP with directional
 * spreading) is drawn once on the CPU; every frame, four compute passes
 * evaluate it at the current time, run the inverse FFTs and write a
 * displacement texture (dx, dy, height) and a derivative texture (slope x,
 * slope y, foam, Jacobian) for each of up to three cascades of incommensurate
 * tile sizes, so the pattern doesn't visibly repeat.
 *
 * The textures are in metres and are meant to be sampled by the sea's shader
 * at its world position; apply_shader_inputs() gives them to a node.  The
 * passes run in an offscreen buffer that renders before the host output, so
 * they are done before anything samples the textures.  This needs a renderer
 * that supports compute shaders; setup() returns false otherwise.
 */
class EXPCL_PIRATES SeaPatchFFT : public TypedReferenceCount {
PUBLISHED:
  explicit SeaPatchFFT(int size = 256, int num_cascades = 3,
                       unsigned int seed = 1337);
  virtual ~SeaPatchFFT();

  void set_weather(float wind_speed, float wind_heading, float wave_height,
                   float choppiness);
  INLINE float get_wind_speed() const;
  INLINE float get_wind_heading() const;
  INLINE float get_wave_height() const;
  INLINE float get_choppiness() const;

  INLINE int get_size() const;
  INLINE int get_num_cascades() const;
  INLINE float get_tile_size(int cascade) const;

  bool setup(GraphicsOutput *host);
  void cleanup();
  INLINE bool is_ready() const;

  void update(double time);

  Texture *get_displacement(int cascade) const;
  Texture *get_derivatives(int cascade) const;
  void apply_shader_inputs(NodePath np, const std::string &prefix = "u_fft") const;

private:
  void build_spectrum();
  void upload_spectrum();
  PT(Texture) make_field_texture(const std::string &name) const;

  int _size;
  int _num_cascades;
  unsigned int _seed;
  float _wind_speed;
  float _wind_heading;
  float _wave_height;
  float _choppiness;
  float _depth;
  float _tiles[3];

  pvector<LVecBase4f> _h0;
  PT(ShaderBuffer) _h0_buffer;
  PT(ShaderBuffer) _work_buffer;
  PT(ShaderBuffer) _foam_buffer;
  PT(Texture) _disp[3];
  PT(Texture) _deriv[3];

  PT(GraphicsOutput) _buffer;
  NodePath _root;
  NodePath _passes[4];
  PTA_LVecBase4f _params;
  double _last_time;

public:
  static TypeHandle get_class_type() {
    return _type_handle;
  }
  static void init_type() {
    TypedReferenceCount::init_type();
    register_type(_type_handle, "SeaPatchFFT",
                  TypedReferenceCount::get_class_type());
  }
  virtual TypeHandle get_type() const {
    return get_class_type();
  }
  virtual TypeHandle force_init_type() {init_type(); return get_class_type();}

private:
  static TypeHandle _type_handle;
};

#include "seaPatchFFT.I"

#endif
