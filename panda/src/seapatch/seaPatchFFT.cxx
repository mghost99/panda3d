/**
 * PANDA 3D SOFTWARE
 * Copyright (c) Carnegie Mellon University.  All rights reserved.
 *
 * All use of this software is subject to the terms of the revised BSD
 * license.  You should have received a copy of this license along
 * with this source code in a file named "LICENSE."
 *
 * @file seaPatchFFT.cxx
 */

#include "seaPatchFFT.h"
#include "config_seapatch.h"
#include "computeNode.h"
#include "shader.h"
#include "shaderAttrib.h"
#include "shaderInput.h"
#include "graphicsEngine.h"
#include "graphicsPipe.h"
#include "graphicsStateGuardian.h"
#include "frameBufferProperties.h"
#include "windowProperties.h"
#include "camera.h"
#include "orthographicLens.h"
#include "displayRegion.h"

#include <algorithm>
#include <cmath>
#include <complex>

TypeHandle SeaPatchFFT::_type_handle;

namespace {

const float pi = 3.14159265358979f;
const float g = 9.81f;

/**
 * The four passes: the spectrum at time t (4 complex fields per cascade, each
 * packing two real fields), the inverse FFT along the rows, along the
 * columns, and the assembly of the fields into the textures, with foam where
 * the surface folds.  N, LOG_N and NUM_CASCADES are defined before this.
 */
const char *const compute_shader_body = R"(
layout(local_size_x = 256) in;

uniform ivec4 u_pass;
uniform vec4 u_params;   // time, choppiness, foam fade, depth
uniform vec4 u_tiles;

layout(std430) readonly buffer SeaPatchH0 { vec4 h0[]; };   // h0(k), conj(h0(-k))
layout(std430) buffer SeaPatchWork { vec2 work[]; };        // [c][field][j][i]
layout(std430) buffer SeaPatchFoam { float foam[]; };       // [c][j][i]
layout(rgba32f) uniform writeonly image2D u_disp0;
layout(rgba32f) uniform writeonly image2D u_deriv0;
#if NUM_CASCADES > 1
layout(rgba32f) uniform writeonly image2D u_disp1;
layout(rgba32f) uniform writeonly image2D u_deriv1;
#endif
#if NUM_CASCADES > 2
layout(rgba32f) uniform writeonly image2D u_disp2;
layout(rgba32f) uniform writeonly image2D u_deriv2;
#endif

const float PI = 3.14159265358979;
const float G = 9.81;

vec2 cmul(vec2 a, vec2 b) { return vec2(a.x * b.x - a.y * b.y, a.x * b.y + a.y * b.x); }
vec2 mulI(vec2 a) { return vec2(-a.y, a.x); }

shared vec2 s_line[N];

uint fieldBase(int c, int f) { return uint((c * 4 + f) * N * N); }

void spectrum() {
  uint id = gl_GlobalInvocationID.x;
  if (id >= uint(N * N * NUM_CASCADES)) return;
  int c = int(id) / (N * N), idx = int(id) % (N * N);
  int i = idx % N, j = idx / N;
  int mi = i < N / 2 ? i : i - N, mj = j < N / 2 ? j : j - N;
  float dk = 2.0 * PI / u_tiles[c];
  float kx = float(mi) * dk, ky = float(mj) * dk;
  float k = sqrt(kx * kx + ky * ky);
  float w = sqrt(G * k * tanh(min(k * u_params.w, 20.0))) * u_params.x;
  vec2 e = vec2(cos(w), sin(w));
  vec4 a = h0[uint(c * N * N + idx)];
  vec2 h = cmul(a.xy, e) + cmul(a.zw, vec2(e.x, -e.y));
  float ik = k > 1e-6 ? 1.0 / k : 0.0;
  vec2 dx = -mulI(h) * (kx * ik), dy = -mulI(h) * (ky * ik);
  vec2 sx = mulI(h) * kx, sy = mulI(h) * ky;
  vec2 dxx = h * (kx * kx * ik), dyy = h * (ky * ky * ik), dxy = h * (kx * ky * ik);
  work[fieldBase(c, 0) + uint(idx)] = h + mulI(dx);
  work[fieldBase(c, 1) + uint(idx)] = dy + mulI(sx);
  work[fieldBase(c, 2) + uint(idx)] = sy + mulI(dxx);
  work[fieldBase(c, 3) + uint(idx)] = dyy + mulI(dxy);
}

// One line of the transform: the elements base + t * stride, t in [0, N).
void fftLine(uint base, uint stride) {
  uint tid = gl_LocalInvocationID.x;
  for (uint t = tid; t < uint(N); t += 256u) {
    s_line[bitfieldReverse(t) >> (32 - LOG_N)] = work[base + t * stride];
  }
  barrier();
  for (int len = 2; len <= N; len <<= 1) {
    int half_ = len >> 1;
    for (uint b = tid; b < uint(N / 2); b += 256u) {
      int grp = int(b) / half_, kk = int(b) % half_;
      int i0 = grp * len + kk, i1 = i0 + half_;
      float ang = 2.0 * PI * float(kk) / float(len);
      vec2 u = s_line[i0], v = cmul(s_line[i1], vec2(cos(ang), sin(ang)));
      s_line[i0] = u + v;
      s_line[i1] = u - v;
    }
    barrier();
  }
  for (uint t = tid; t < uint(N); t += 256u) {
    work[base + t * stride] = s_line[t];
  }
}

void assemble() {
  uint id = gl_GlobalInvocationID.x;
  if (id >= uint(N * N * NUM_CASCADES)) return;
  int c = int(id) / (N * N), idx = int(id) % (N * N);
  ivec2 p = ivec2(idx % N, idx / N);
  float lambda = u_params.y;
  vec2 f0 = work[fieldBase(c, 0) + uint(idx)], f1 = work[fieldBase(c, 1) + uint(idx)];
  vec2 f2 = work[fieldBase(c, 2) + uint(idx)], f3 = work[fieldBase(c, 3) + uint(idx)];
  float h = f0.x, dx = f0.y * lambda, dy = f1.x * lambda, sx = f1.y, sy = f2.x;
  float jxx = f2.y * lambda, jyy = f3.x * lambda, jxy = f3.y * lambda;
  float jac = (1.0 + jxx) * (1.0 + jyy) - jxy * jxy;
  float fresh = clamp((0.55 - jac) * 2.5, 0.0, 1.0);
  uint fi = uint(c * N * N + idx);
  float fm = max(foam[fi] * u_params.z, fresh);
  if (isnan(fm) || isinf(fm)) fm = 0.0;
  foam[fi] = fm;
  vec4 d = vec4(dx, dy, h, 1.0), s = vec4(sx, sy, fm, jac);
  if (c == 0) { imageStore(u_disp0, p, d); imageStore(u_deriv0, p, s); }
#if NUM_CASCADES > 1
  else if (c == 1) { imageStore(u_disp1, p, d); imageStore(u_deriv1, p, s); }
#endif
#if NUM_CASCADES > 2
  else { imageStore(u_disp2, p, d); imageStore(u_deriv2, p, s); }
#endif
}

void main() {
  if (u_pass.x == 0) {
    spectrum();
  } else if (u_pass.x == 1 || u_pass.x == 2) {
    // One workgroup per (line, field, cascade).
    uint line = gl_WorkGroupID.x;
    uint base = fieldBase(int(gl_WorkGroupID.z), int(gl_WorkGroupID.y));
    if (u_pass.x == 1) {
      fftLine(base + line * uint(N), 1u);
    } else {
      fftLine(base + line, uint(N));
    }
  } else {
    assemble();
  }
}
)";

/**
 * A random Gaussian pair for one mode, from the seed, the cascade and the
 * wavenumber index alone.
 */
void
mode_gauss(unsigned int seed, int c, int mi, int mj, float &g0, float &g1) {
  auto mix = [](uint64_t x) {
    x ^= x >> 33; x *= 0xff51afd7ed558ccdULL;
    x ^= x >> 33; x *= 0xc4ceb9fe1a85ec53ULL;
    x ^= x >> 33;
    return x;
  };
  uint64_t h = mix(((uint64_t)seed << 40) ^ ((uint64_t)(c + 1) << 32) ^
                   ((uint64_t)(uint16_t)mi << 16) ^ (uint16_t)mj);
  uint64_t h2 = mix(h + 0x9e3779b97f4a7c15ULL);
  float u1 = ((h >> 11) + 1) * (1.0f / 9007199254740993.0f);
  float u2 = (h2 >> 11) * (1.0f / 9007199254740992.0f);
  float r = std::sqrt(-2.0f * std::log(u1));
  g0 = r * std::cos(2.0f * pi * u2);
  g1 = r * std::sin(2.0f * pi * u2);
}

/**
 * The JONSWAP frequency spectrum S(w) for wind speed U over fetch F.
 */
struct Jonswap {
  float alpha, wp, gamma;
  Jonswap(float U, float F) {
    float chi = std::max(g * F / (U * U), 1.0f);
    alpha = 0.076f * std::pow(chi, -0.22f);
    wp = 22.0f * g / U * std::pow(chi, -0.33f);
    gamma = 3.3f;
  }
  float operator()(float w) const {
    if (w <= 1e-4f) {
      return 0.0f;
    }
    float sigma = w <= wp ? 0.07f : 0.09f;
    float r = std::exp(-(w - wp) * (w - wp) / (2.0f * sigma * sigma * wp * wp));
    return alpha * g * g / std::pow(w, 5.0f) *
      std::exp(-1.25f * std::pow(wp / w, 4.0f)) * std::pow(gamma, r);
  }
};

/**
 * How much a depth of h damps waves of frequency w (TMA).
 */
float
tma(float w, float h) {
  float wh = w * std::sqrt(h / g);
  if (wh <= 1.0f) {
    return 0.5f * wh * wh;
  }
  if (wh < 2.0f) {
    return 1.0f - 0.5f * (2.0f - wh) * (2.0f - wh);
  }
  return 1.0f;
}

/**
 * Directional spreading, cos^2s(theta/2) with Mitsuyasu's s, normalized.
 */
float
spread(float theta, float w, float wp) {
  float r = w / wp;
  float s = r <= 1.0f ? 6.97f * std::pow(r, 4.06f) : 9.77f * std::pow(r, -2.5f);
  s = std::max(s, 0.5f);
  float norm = std::exp(std::lgamma(s + 1.0f) - std::lgamma(s + 0.5f)) / (2.0f * std::sqrt(pi));
  return norm * std::pow(std::fabs(std::cos(theta * 0.5f)), 2.0f * s);
}

}  // namespace

/**
 * Creates the waves with FFTs of size x size (a power of two, at most 512)
 * for each of num_cascades (at most 3) cascades.  The same seed gives the same
 * waves.
 */
SeaPatchFFT::
SeaPatchFFT(int size, int num_cascades, unsigned int seed) :
  _size(256),
  _num_cascades(std::max(1, std::min(num_cascades, 3))),
  _seed(seed),
  _wind_speed(9.0f),
  _wind_heading(30.0f),
  _wave_height(1.0f),
  _choppiness(1.0f),
  _depth(200.0f),
  _params(PTA_LVecBase4f::empty_array(1)),
  _last_time(-1.0)
{
  int n = 16;
  while (n < size && n < 512) {
    n <<= 1;
  }
  _size = n;

  // Tile sizes with awkward ratios, so that the cascades never line up.
  static const float tiles[3] = {263.0f, 41.7f, 6.1f};
  for (int c = 0; c < 3; ++c) {
    _tiles[c] = (_num_cascades == 1) ? 250.0f : tiles[c];
  }
  build_spectrum();
}

/**
 *
 */
SeaPatchFFT::
~SeaPatchFFT() {
  cleanup();
}

/**
 * Sets the wind speed in metres per second, the heading in degrees that the
 * wind blows towards, the significant wave height in metres and the
 * choppiness, and draws the spectrum anew.
 */
void SeaPatchFFT::
set_weather(float wind_speed, float wind_heading, float wave_height,
            float choppiness) {
  _wind_speed = wind_speed;
  _wind_heading = wind_heading;
  _wave_height = wave_height;
  _choppiness = choppiness;
  build_spectrum();
  upload_spectrum();
}

/**
 * Draws h0(k) for every mode of every cascade from the spectrum.
 */
void SeaPatchFFT::
build_spectrum() {
  const int n = _size;
  float U = std::max(_wind_speed, 0.5f);
  Jonswap wind(U, 100000.0f);
  const float wh = _wind_heading * pi / 180.0f;

  std::vector<std::complex<float> > h0((size_t)n * n * _num_cascades);
  double variance = 0.0;
  for (int c = 0; c < _num_cascades; ++c) {
    float dk = 2.0f * pi / _tiles[c];
    // Each cascade owns a band of wavenumbers, so none counts a wave twice.
    float k_lo = (c == 0) ? 0.0f : 2.0f * pi / _tiles[c] * 6.0f;
    float k_hi = (c + 1 < _num_cascades) ? 2.0f * pi / _tiles[c + 1] * 6.0f : 1e9f;
    for (int mj = -n / 2; mj < n / 2; ++mj) {
      for (int mi = -n / 2; mi < n / 2; ++mi) {
        float kx = mi * dk, ky = mj * dk;
        float k = std::sqrt(kx * kx + ky * ky);
        if (k < 1e-6f || k < k_lo || k >= k_hi) {
          continue;
        }
        float w = std::sqrt(g * k * std::tanh(std::min(k * _depth, 20.0f)));
        float th = std::atan2(ky, kx);
        float jac = g / (2.0f * w) / k;
        float damp = tma(w, _depth) * std::exp(-k * k * 0.0004f);
        float e = wind(w) * spread(th - wh, w, wind.wp) * jac * damp * dk * dk;
        variance += e;
        float g0, g1;
        mode_gauss(_seed, c, mi, mj, g0, g1);
        float amp = std::sqrt(e * 0.5f);
        size_t idx = (size_t)c * n * n + (size_t)((mj + n) % n) * n + (mi + n) % n;
        h0[idx] = std::complex<float>(g0 * amp, g1 * amp) * 0.70710678f;
      }
    }
  }

  // Scale to the requested significant height, which is 4 sigma.
  float target = _wave_height / 4.0f;
  float scale = (variance > 0.0) ? (float)(target / std::sqrt(variance)) : 0.0f;

  // Pack h0(k) and conj(h0(-k)) per texel.
  _h0.resize((size_t)n * n * _num_cascades);
  for (int c = 0; c < _num_cascades; ++c) {
    size_t base = (size_t)c * n * n;
    for (int j = 0; j < n; ++j) {
      for (int i = 0; i < n; ++i) {
        size_t idx = (size_t)j * n + i;
        size_t m = (size_t)((n - j) % n) * n + (n - i) % n;
        std::complex<float> a = h0[base + idx] * scale;
        std::complex<float> b = h0[base + m] * scale;
        _h0[base + idx].set(a.real(), a.imag(), b.real(), -b.imag());
      }
    }
  }

  if (seapatch_cat.is_debug()) {
    seapatch_cat.debug()
      << "FFT waves: wind " << U << " m/s towards " << _wind_heading
      << " deg, Hs " << _wave_height << " m (x" << scale << "), "
      << n << "x" << n << " in " << _num_cascades << " cascades\n";
  }
}

/**
 * Replaces the spectrum buffer, if the passes have been set up.
 */
void SeaPatchFFT::
upload_spectrum() {
  if (_root.is_empty()) {
    return;
  }
  vector_uchar data((const unsigned char *)_h0.data(),
                    (const unsigned char *)(_h0.data() + _h0.size()));
  _h0_buffer = new ShaderBuffer("SeaPatchH0", std::move(data), GeomEnums::UH_static);
  _root.set_shader_input(ShaderInput("SeaPatchH0", _h0_buffer));
}

/**
 * Returns a new texture for one cascade's field.
 */
PT(Texture) SeaPatchFFT::
make_field_texture(const std::string &name) const {
  PT(Texture) tex = new Texture(name);
  tex->setup_2d_texture(_size, _size, Texture::T_float, Texture::F_rgba32);
  tex->set_wrap_u(SamplerState::WM_repeat);
  tex->set_wrap_v(SamplerState::WM_repeat);
  tex->set_minfilter(SamplerState::FT_linear);
  tex->set_magfilter(SamplerState::FT_linear);
  tex->set_clear_color(LColor(0, 0, 0, 1));
  return tex;
}

/**
 * Creates the textures and the compute passes, which run every frame in an
 * offscreen buffer that renders before the given output.  Returns false if
 * the renderer doesn't support compute shaders or the buffer could not be
 * made.
 */
bool SeaPatchFFT::
setup(GraphicsOutput *host) {
  cleanup();
  nassertr(host != nullptr, false);

  GraphicsStateGuardian *gsg = host->get_gsg();
  if (gsg == nullptr || !gsg->get_supports_compute_shaders()) {
    seapatch_cat.info()
      << "Compute shaders are not supported; not computing FFT waves.\n";
    return false;
  }

  int log_n = 0;
  while ((1 << log_n) < _size) {
    ++log_n;
  }
  std::ostringstream src;
  src << "#version 430\n"
      << "#define N " << _size << "\n"
      << "#define LOG_N " << log_n << "\n"
      << "#define NUM_CASCADES " << _num_cascades << "\n"
      << compute_shader_body;
  PT(Shader) shader = Shader::make_compute(Shader::SL_GLSL, src.str());
  if (shader == nullptr) {
    seapatch_cat.error()
      << "Failed to compile the FFT wave compute shader.\n";
    return false;
  }

  // A tiny buffer that renders before the host, so the textures are written
  // before anything in the host (or its other buffers) samples them.
  FrameBufferProperties fbp;
  fbp.set_rgb_color(true);
  fbp.set_rgba_bits(8, 8, 8, 8);
  fbp.set_depth_bits(0);
  WindowProperties props = WindowProperties::size(16, 16);
  GraphicsEngine *engine = host->get_engine();
  _buffer = engine->make_output(host->get_pipe(), "seapatch-fft", -100, fbp,
                                props, GraphicsPipe::BF_refuse_window,
                                gsg, host);
  if (_buffer == nullptr) {
    seapatch_cat.error()
      << "Failed to create the FFT wave buffer.\n";
    return false;
  }
  _buffer->set_clear_color_active(false);
  _buffer->set_clear_depth_active(false);

  _root = NodePath("seapatch-fft");
  _root.set_shader(shader);
  _root.set_bin("fixed", 0);
  _root.set_depth_test(false);
  _root.set_depth_write(false);

  const int n = _size;
  size_t texels = (size_t)n * n * _num_cascades;
  upload_spectrum();
  _work_buffer = new ShaderBuffer("SeaPatchWork", texels * 4 * 8, GeomEnums::UH_dynamic);
  _foam_buffer = new ShaderBuffer("SeaPatchFoam", texels * 4, GeomEnums::UH_dynamic);
  _root.set_shader_input(ShaderInput("SeaPatchWork", _work_buffer));
  _root.set_shader_input(ShaderInput("SeaPatchFoam", _foam_buffer));
  _root.set_shader_input(ShaderInput("u_params", _params));
  _root.set_shader_input(ShaderInput("u_tiles", LVecBase4f(_tiles[0], _tiles[1], _tiles[2], 1.0f)));

  for (int c = 0; c < _num_cascades; ++c) {
    std::string suffix = std::to_string(c);
    _disp[c] = make_field_texture("seapatch-fft-disp" + suffix);
    _deriv[c] = make_field_texture("seapatch-fft-deriv" + suffix);
    _root.set_shader_input(ShaderInput("u_disp" + suffix, _disp[c], false, true, -1, 0));
    _root.set_shader_input(ShaderInput("u_deriv" + suffix, _deriv[c], false, true, -1, 0));
  }

  // Each pass is its own node with its own u_pass, so that it gets its own
  // shader state and the renderer synchronizes the passes' buffer accesses.
  int groups = (int)((texels + 255) / 256);
  for (int pass = 0; pass < 4; ++pass) {
    PT(ComputeNode) node = new ComputeNode("seapatch-fft-pass" + std::to_string(pass));
    if (pass == 1 || pass == 2) {
      node->add_dispatch(n, 4, _num_cascades);
    } else {
      node->add_dispatch(groups, 1, 1);
    }
    _passes[pass] = _root.attach_new_node(node);
    _passes[pass].set_shader_input(ShaderInput("u_pass", LVecBase4i(pass, 0, 0, 0)));
    _passes[pass].set_bin("fixed", pass);
  }

  PT(Camera) camera = new Camera("seapatch-fft-camera");
  camera->set_lens(new OrthographicLens);
  NodePath camera_np = _root.attach_new_node(camera);
  camera->set_scene(_root);
  DisplayRegion *dr = _buffer->make_display_region();
  dr->set_camera(camera_np);

  update(0.0);
  return true;
}

/**
 * Removes the buffer and the passes.
 */
void SeaPatchFFT::
cleanup() {
  if (_buffer != nullptr) {
    GraphicsEngine *engine = _buffer->get_engine();
    if (engine != nullptr) {
      engine->remove_window(_buffer);
    }
    _buffer.clear();
  }
  if (!_root.is_empty()) {
    _root.remove_node();
  }
  for (int pass = 0; pass < 4; ++pass) {
    _passes[pass] = NodePath();
  }
  _last_time = -1.0;
}

/**
 * Sets the time, in seconds, that the next frame's passes evaluate the waves
 * at.  Call this once per frame.
 */
void SeaPatchFFT::
update(double time) {
  float dt = (_last_time >= 0.0) ? (float)(time - _last_time) : 0.0f;
  dt = std::max(0.0f, std::min(dt, 0.25f));
  _last_time = time;
  // The time wraps, so that single precision keeps its resolution; the
  // pattern jumps once a few hours in.
  float t = (float)std::fmod(time, 8192.0);
  _params[0].set(t, _choppiness, std::exp(-dt * 0.9f), _depth);
}

/**
 * Returns the indicated cascade's displacement texture: dx, dy, height and 1,
 * in metres.
 */
Texture *SeaPatchFFT::
get_displacement(int cascade) const {
  nassertr(cascade >= 0 && cascade < _num_cascades, nullptr);
  return _disp[cascade];
}

/**
 * Returns the indicated cascade's derivative texture: the slope in x and y,
 * the foam and the Jacobian of the displacement.
 */
Texture *SeaPatchFFT::
get_derivatives(int cascade) const {
  nassertr(cascade >= 0 && cascade < _num_cascades, nullptr);
  return _deriv[cascade];
}

/**
 * Gives the textures to the given node as prefix + "Disp0", prefix +
 * "Deriv0" etc., and the tile sizes in metres as prefix + "Tiles".
 */
void SeaPatchFFT::
apply_shader_inputs(NodePath np, const std::string &prefix) const {
  nassertv(!np.is_empty());
  for (int c = 0; c < 3; ++c) {
    int src = std::min(c, _num_cascades - 1);
    if (_disp[src] == nullptr) {
      return;
    }
    std::string suffix = std::to_string(c);
    np.set_shader_input(prefix + "Disp" + suffix, _disp[src]);
    np.set_shader_input(prefix + "Deriv" + suffix, _deriv[src]);
  }
  np.set_shader_input(prefix + "Tiles",
    LVecBase4f(_tiles[0], _num_cascades > 1 ? _tiles[1] : 1e9f,
               _num_cascades > 2 ? _tiles[2] : 1e9f, (float)_num_cascades));
}
