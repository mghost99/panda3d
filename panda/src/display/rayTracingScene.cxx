/**
 * PANDA 3D SOFTWARE
 * Copyright (c) Carnegie Mellon University.  All rights reserved.
 *
 * All use of this software is subject to the terms of the revised BSD
 * license.  You should have received a copy of this license along
 * with this source code in a file named "LICENSE."
 *
 * @file rayTracingScene.cxx
 * @author mghost99
 * @date 2026-12-08
 */

#include "rayTracingScene.h"
#include "geomNode.h"
#include "geomPrimitive.h"
#include "geomVertexReader.h"
#include "nodePathCollection.h"
#include "renderState.h"
#include "textureAttrib.h"
#include "colorAttrib.h"
#include "colorScaleAttrib.h"
#include "transparencyAttrib.h"
#include "texturePeeker.h"
#include "pnmImage.h"
#include "loaderOptions.h"
#include "paramValue.h"
#include "shaderInput.h"
#include "clockObject.h"
#include "config_display.h"

#include "pmap.h"

#include <algorithm>
#include <cmath>
#include <tuple>

TypeHandle RayTracingScene::_type_handle;

// The number of vertices stored in each row of the vertex texture.
static const int rt_vertex_row = 1024;

/**
 * Returns the uniform scale factor of the given transform: the cube root of
 * the determinant of its upper 3x3 part.
 */
static float
get_uniform_scale(const LMatrix4 &mat) {
  LVecBase3 r0 = mat.get_row3(0), r1 = mat.get_row3(1), r2 = mat.get_row3(2);
  return std::cbrt(std::fabs((float)r0.dot(r1.cross(r2))));
}

/**
 *
 */
RayTracingScene::
RayTracingScene(const NodePath &root) :
  _root(root),
  _texture_size(1024),
  _alpha_cutout(true),
  _next_id(1),
  _num_triangles(0),
  _num_blas_builds(0),
  _num_blas_updates(0),
  _num_tlas_builds(0),
  _last_update_frame(-1),
  _data_dirty(true),
  _layers_dirty(true),
  _scan_valid(false),
  _frames_since_scan(0),
  _rescan_interval(30)
{
  _vertex_tex = new Texture("rt-vertices");
  _vertex_tex->setup_2d_texture(rt_vertex_row * 3, 1, Texture::T_float, Texture::F_rgba32);
  _instance_tex = new Texture("rt-instances");
  _instance_tex->setup_2d_texture(2, 1, Texture::T_float, Texture::F_rgba32);
  _texture_array = new Texture("rt-textures");
  for (Texture *t : {_vertex_tex.p(), _instance_tex.p()}) {
    t->set_minfilter(SamplerState::FT_nearest);
    t->set_magfilter(SamplerState::FT_nearest);
    t->set_wrap_u(SamplerState::WM_clamp);
    t->set_wrap_v(SamplerState::WM_clamp);
    t->set_keep_ram_image(true);
  }
}

/**
 *
 */
RayTracingScene::
~RayTracingScene() {
}

/**
 * Sets the root of the scene, which is usually render.  The GeomNodes under
 * nodes marked with NodePath::set_ray_traced() below it are added to the
 * scene, with their transforms relative to the root.
 */
void RayTracingScene::
set_root(const NodePath &root) {
  _root = root;
  _scan_valid = false;
}

/**
 * Sets the size of each layer of the texture array, to which the textures of
 * the instances are resampled.  The default is 1024.
 */
void RayTracingScene::
set_texture_size(int size) {
  if (size != _texture_size && size > 0) {
    _texture_size = size;
    _layers_dirty = true;
    for (Geometry &g : _geometries) {
      // The texel densities depend on the layer size.
      g._modified = UpdateSeq::initial();
    }
  }
}

/**
 * When enabled, triangles whose texture is mostly transparent at their
 * corners, such as alpha-tested cut-outs, are left out of the acceleration
 * structures, so that rays pass through them.  This is enabled by default.
 */
void RayTracingScene::
set_alpha_cutout(bool enable) {
  if (enable != _alpha_cutout) {
    _alpha_cutout = enable;
    for (Geometry &g : _geometries) {
      g._modified = UpdateSeq::initial();
    }
  }
}

/**
 * Brings the scene up to date with the scene graph, reading only the Geoms
 * that are new or were modified.  The graphics back-end calls this once per
 * frame when the scene is first used, so it is usually not necessary to call
 * it explicitly, except to inspect the scene.  Returns true if anything
 * changed.
 */
bool RayTracingScene::
update(Thread *current_thread) {
  _last_update_frame = ClockObject::get_global_clock()->get_frame_count(current_thread);
  if (_root.is_empty()) {
    bool changed = !_instances.empty() || !_geometries.empty();
    _instances.clear();
    _geometries.clear();
    _scan.clear();
    _scan_valid = false;
    if (changed) {
      _geometry_seq++;
      _instance_seq++;
      _data_dirty = true;
    }
    return changed;
  }

  // Between full scans, only update the transforms of the instances found by
  // the last scan.
  if (_scan_valid && _scan.size() == _instances.size() &&
      (_rescan_interval > 0 && ++_frames_since_scan < _rescan_interval)) {
    bool moved = false, stale = false;
    NodePath last;
    LMatrix4 mat = LMatrix4::ident_mat();
    for (size_t i = 0; i < _scan.size() && !stale; ++i) {
      const ScanEntry &e = _scan[i];
      Instance &inst = _instances[i];
      if (e._np != last) {
        last = e._np;
        if (e._np.is_empty() || e._np.is_hidden() || !e._np.is_ray_traced()) {
          stale = true;
          break;
        }
        mat = e._np.get_mat(_root);
      }
      const Geometry &g = _geometries[inst._geometry];
      if (g._modified != e._geom->get_modified(current_thread) ||
          g._vdata_modified != e._geom->get_vertex_data(current_thread)->get_modified(current_thread)) {
        stale = true;
        break;
      }
      if (!mat.almost_equal(inst._transform, 1e-6f)) {
        // A change in scale changes the instance data, which requires a
        // full update.
        float scale = get_uniform_scale(mat);
        if (std::fabs(scale - inst._scale) > 1e-5f * std::max(scale, 1.0f)) {
          stale = true;
          break;
        }
        inst._transform = mat;
        moved = true;
      }
    }
    if (!stale) {
      if (moved) {
        _instance_seq++;
      }
      bool animated = update_animated(current_thread);
      return moved || animated;
    }
  }
  _frames_since_scan = 0;

  // Collect the GeomNodes at or below the marked nodes.  Nodes below a node
  // marked with set_ray_traced(false), and hidden nodes, are skipped below.
  NodePathCollection marked = _root.find_all_matches("**/=p3d-ray-traced=1");
  if (_root.get_tag("p3d-ray-traced") == "1") {
    marked.add_path(_root);
  }
  pvector<NodePath> geom_nodes;
  for (int i = 0; i < marked.get_num_paths(); ++i) {
    NodePath m = marked.get_path(i);
    if (m.node()->is_geom_node()) {
      geom_nodes.push_back(m);
    }
    NodePathCollection below = m.find_all_matches("**/+GeomNode");
    for (int j = 0; j < below.get_num_paths(); ++j) {
      geom_nodes.push_back(below.get_path(j));
    }
  }
  std::sort(geom_nodes.begin(), geom_nodes.end());
  geom_nodes.erase(std::unique(geom_nodes.begin(), geom_nodes.end()), geom_nodes.end());

  for (Geometry &g : _geometries) {
    g._used = false;
  }
  typedef std::tuple<const Geom *, const Texture *, bool> GeometryKey;
  pmap<GeometryKey, int> index;
  for (size_t i = 0; i < _geometries.size(); ++i) {
    const Geometry &g = _geometries[i];
    index[GeometryKey(g._geom.p(), g._texture.p(), g._vertex_color)] = (int)i;
  }

  bool geometry_changed = false;
  pvector<Instance> instances;
  pvector<ScanEntry> scan;
  for (const NodePath &np : geom_nodes) {
    if (np.is_hidden() || !np.is_ray_traced()) {
      continue;
    }
    GeomNode *gn = DCAST(GeomNode, np.node());
    LMatrix4 mat = np.get_mat(_root);
    float scale = get_uniform_scale(mat);
    if (scale <= 0.0f) {
      continue;
    }
    CPT(RenderState) net = np.get_net_state(current_thread);
    for (int gi = 0; gi < gn->get_num_geoms(); ++gi) {
      CPT(RenderState) st = net->compose(gn->get_geom_state(gi));
      // Determine the color the way Panda renders it: the texture on the
      // first stage, the vertex colors or a flat color, and the color scale.
      Texture *tex = nullptr;
      const TextureAttrib *ta = nullptr;
      if (st->get_attrib(ta) && ta->get_num_on_stages() > 0) {
        tex = ta->get_on_texture(ta->get_on_stage(0));
      }
      bool vertex_color = true;
      LColor color(1, 1, 1, 1);
      const ColorAttrib *ca = nullptr;
      if (st->get_attrib(ca)) {
        vertex_color = ca->get_color_type() == ColorAttrib::T_vertex;
        if (ca->get_color_type() == ColorAttrib::T_flat) {
          color = ca->get_color();
        }
      }
      const ColorScaleAttrib *csa = nullptr;
      if (st->get_attrib(csa)) {
        color.componentwise_mult(csa->get_scale());
      }
      if (!vertex_color && color[3] <= 0.0f) {
        // Geometry with a fully transparent flat color, such as invisible
        // walls, is not visible, so it should not occlude rays either.
        const TransparencyAttrib *tra = nullptr;
        if (st->get_attrib(tra) && tra->get_mode() != TransparencyAttrib::M_none) {
          continue;
        }
      }

      const Geom *geom = gn->get_geom(gi);
      GeometryKey key(geom, tex, vertex_color);
      auto it = index.find(key);
      int gidx;
      if (it == index.end()) {
        Geometry g;
        g._geom = geom;
        g._texture = tex;
        g._vertex_color = vertex_color;
        g._id = _next_id++;
        g._animated = false;
        g._version = 0;
        g._vertex_version = 0;
        g._first_vertex = 0;
        g._layer = -1;
        g._used = true;
        _geometries.push_back(std::move(g));
        gidx = (int)_geometries.size() - 1;
        index[key] = gidx;
      } else {
        gidx = it->second;
      }
      Geometry &g = _geometries[gidx];
      g._used = true;
      if (g._modified != geom->get_modified(current_thread) ||
          g._vdata_modified != geom->get_vertex_data(current_thread)->get_modified(current_thread) ||
          g._version == 0) {
        gather_geometry(g, geom, current_thread);
        g._modified = geom->get_modified(current_thread);
        g._vdata_modified = geom->get_vertex_data(current_thread)->get_modified(current_thread);
        g._version++;
        geometry_changed = true;
      }
      if (g._positions.empty()) {
        continue;
      }
      Instance inst;
      inst._geometry = gidx;
      inst._transform = mat;
      inst._color = color;
      inst._scale = scale;
      instances.push_back(inst);
      scan.push_back({np, geom});
    }
  }

  // Remove the geometries that are no longer used.
  if (std::any_of(_geometries.begin(), _geometries.end(), [](const Geometry &g) { return !g._used; })) {
    pvector<int> remap(_geometries.size(), -1);
    pvector<Geometry> kept;
    for (size_t i = 0; i < _geometries.size(); ++i) {
      if (_geometries[i]._used) {
        remap[i] = (int)kept.size();
        kept.push_back(std::move(_geometries[i]));
      }
    }
    _geometries.swap(kept);
    for (Instance &inst : instances) {
      inst._geometry = remap[inst._geometry];
    }
    geometry_changed = true;
  }

  // Assign the textures to layers of the texture array.
  pvector<PT(Texture)> layers;
  for (Geometry &g : _geometries) {
    g._layer = -1;
    if (g._texture != nullptr && !g._positions.empty()) {
      auto at = std::find(layers.begin(), layers.end(), g._texture);
      g._layer = (int)(at - layers.begin());
      if (at == layers.end()) {
        layers.push_back(g._texture);
      }
    }
  }
  if (layers != _layers) {
    _layers.swap(layers);
    _layers_dirty = true;
    geometry_changed = true;
  }

  // Distinguish between a change in the instance data (geometry, color or
  // scale), which requires rebuilding the data textures, and a change in
  // transforms only, which only requires rebuilding the TLAS.
  bool data_changed = instances.size() != _instances.size();
  bool moved = false;
  for (size_t i = 0; !data_changed && i < instances.size(); ++i) {
    const Instance &a = instances[i], &b = _instances[i];
    data_changed = a._geometry != b._geometry || !a._color.almost_equal(b._color, 1e-6f) ||
                   std::fabs(a._scale - b._scale) > 1e-5f * std::max(a._scale, 1.0f);
    moved = moved || !a._transform.almost_equal(b._transform, 1e-6f);
  }
  if (geometry_changed) {
    _geometry_seq++;
    data_changed = true;
  }
  bool instances_changed = data_changed || moved;
  if (instances_changed) {
    _instances.swap(instances);
    _instance_seq++;
  }
  if (data_changed) {
    _data_dirty = true;
  }
  _scan.swap(scan);
  _scan_valid = true;
  bool animated = update_animated(current_thread);
  if (_data_dirty) {
    rebuild_data_textures();
  }
  if (_layers_dirty) {
    rebuild_texture_array();
  }
  return geometry_changed || instances_changed || animated;
}

/**
 * Reads the triangles of the given Geom, with their texture coordinates,
 * texel densities and vertex colors.  Returns false if it has no triangles.
 */
bool RayTracingScene::
gather_geometry(Geometry &g, const Geom *geom_in, Thread *current_thread) {
  g._positions.clear();
  g._attribs.clear();
  g._colors.clear();
  g._rows.clear();

  PT(TexturePeeker) peek;
  if (g._texture != nullptr) {
    peek = g._texture->peek();
  }
  CPT(Geom) geom = geom_in->decompose();
  CPT(GeomVertexData) vd = geom->get_animated_vertex_data(true, current_thread);
  g._animated = geom_in->get_vertex_data(current_thread)->get_format()->get_animation().get_animation_type() != GeomEnums::AT_none;
  g._animated_vdata = vd;
  g._animated_modified = vd->get_modified(current_thread);
  bool has_uv = peek != nullptr && vd->has_column(InternalName::get_texcoord());
  bool has_col = g._vertex_color && vd->has_column(InternalName::get_color());
  bool cutout = _alpha_cutout && peek != nullptr && Texture::has_alpha(g._texture->get_format());
  GeomVertexReader vr(vd, InternalName::get_vertex());
  GeomVertexReader tr(vd, InternalName::get_texcoord());
  GeomVertexReader cr(vd, InternalName::get_color());
  for (size_t p = 0; p < geom->get_num_primitives(); ++p) {
    CPT(GeomPrimitive) prim = geom->get_primitive(p);
    if (prim->get_primitive_type() != GeomPrimitive::PT_polygons) {
      continue;
    }
    for (int k = 0; k < prim->get_num_primitives(); ++k) {
      int s = prim->get_primitive_start(k);
      if (prim->get_primitive_end(k) - s != 3) {
        continue;
      }
      LPoint3f pts[3];
      LColor cols[3];
      LTexCoordf tcs[3];
      float alpha = 0.0f;
      for (int j = 0; j < 3; ++j) {
        int vi = prim->get_vertex(s + j);
        vr.set_row(vi);
        pts[j] = LCAST(float, vr.get_data3());
        LColor c(1, 1, 1, 1), texel(1, 1, 1, 1);
        tcs[j] = LTexCoordf(0, 0);
        if (has_uv) {
          tr.set_row(vi);
          tcs[j] = LCAST(float, tr.get_data2());
          if (cutout) {
            peek->lookup(texel, tcs[j][0] - std::floor(tcs[j][0]), tcs[j][1] - std::floor(tcs[j][1]));
          }
        }
        if (has_col) {
          cr.set_row(vi);
          c.componentwise_mult(cr.get_data4());
        }
        cols[j] = c;
        alpha += c[3] * texel[3];
      }
      // Skip triangles that are mostly transparent at their corners.
      if (cutout && alpha < 1.5f) {
        continue;
      }
      float world = (pts[1] - pts[0]).cross(pts[2] - pts[0]).length();
      LVecBase2f e1 = tcs[1] - tcs[0], e2 = tcs[2] - tcs[0];
      float tex_area = std::fabs(e1[0] * e2[1] - e1[1] * e2[0]) * (float)_texture_size * (float)_texture_size;
      float density = (has_uv && world > 1e-12f) ? std::sqrt(tex_area / world) : 0.0f;
      for (int j = 0; j < 3; ++j) {
        g._rows.push_back(prim->get_vertex(s + j));
        g._positions.push_back(pts[j]);
        g._attribs.push_back(LVecBase4f(tcs[j][0], tcs[j][1], density, has_uv ? 0.0f : -1.0f));
        g._colors.push_back(LCAST(float, cols[j]));
      }
    }
  }
  return !g._positions.empty();
}

/**
 * Reads the positions of the given geometry again from its animated vertex
 * data, if the animation changed them.  The triangles stay the same, so the
 * graphics back-end can refit the acceleration structure rather than build it
 * again.  Returns true if the positions changed.
 */
bool RayTracingScene::
animate_geometry(Geometry &g, Thread *current_thread) {
  // This shares the animated vertices computed for rendering, so the vertices
  // are only animated once per frame.
  CPT(GeomVertexData) vd = g._geom->get_animated_vertex_data(true, current_thread);
  UpdateSeq modified = vd->get_modified(current_thread);
  if (vd == g._animated_vdata && modified == g._animated_modified) {
    return false;
  }
  g._animated_vdata = vd;
  g._animated_modified = modified;

  GeomVertexReader vr(vd, InternalName::get_vertex(), current_thread);
  int num_rows = vd->get_num_rows();
  for (size_t k = 0; k < g._rows.size(); ++k) {
    int row = g._rows[k];
    nassertd(row < num_rows) continue;
    vr.set_row_unsafe(row);
    g._positions[k] = LCAST(float, vr.get_data3());
  }
  ++g._vertex_version;
  return true;
}

/**
 * Refits the geometries with animated vertices, and updates their positions
 * in the vertex texture.  Returns true if any of them changed.
 */
bool RayTracingScene::
update_animated(Thread *current_thread) {
  bool changed = false;
  float *v = nullptr;
  PTA_uchar vimg;
  for (Geometry &g : _geometries) {
    if (!g._animated || g._positions.empty() || !animate_geometry(g, current_thread)) {
      continue;
    }
    changed = true;
    if (_data_dirty) {
      // The whole vertex texture is about to be filled in anyway.
      continue;
    }
    if (v == nullptr) {
      vimg = _vertex_tex->modify_ram_image();
      v = (float *)vimg.p();
    }
    for (size_t k = 0; k < g._positions.size(); ++k) {
      size_t vi = g._first_vertex + k;
      float *texel = v + ((vi / rt_vertex_row) * rt_vertex_row * 3 + (vi % rt_vertex_row) * 3) * 4;
      // Panda stores RGBA textures as BGRA in RAM.
      const LVecBase3f &p = g._positions[k];
      texel[0] = p[2];
      texel[1] = p[1];
      texel[2] = p[0];
    }
  }
  if (changed) {
    _vertex_seq++;
  }
  return changed;
}

/**
 * Fills in the vertex and instance textures.
 */
void RayTracingScene::
rebuild_data_textures() {
  _data_dirty = false;
  int total = 0;
  for (Geometry &g : _geometries) {
    g._first_vertex = total;
    total += (int)g._positions.size();
  }
  _num_triangles = 0;
  for (const Instance &inst : _instances) {
    _num_triangles += (int)_geometries[inst._geometry]._positions.size() / 3;
  }

  int rows = std::max(1, (total + rt_vertex_row - 1) / rt_vertex_row);
  if (_vertex_tex->get_y_size() != rows) {
    _vertex_tex->setup_2d_texture(rt_vertex_row * 3, rows, Texture::T_float, Texture::F_rgba32);
  }
  PTA_uchar vimg = PTA_uchar::empty_array((size_t)rt_vertex_row * 3 * rows * 16);
  float *v = (float *)vimg.p();
  // Panda stores RGBA textures as BGRA in RAM.
  auto put = [](float *dst, const LVecBase4f &c) {
    dst[0] = c[2]; dst[1] = c[1]; dst[2] = c[0]; dst[3] = c[3];
  };
  for (const Geometry &g : _geometries) {
    float layer = (float)g._layer;
    for (size_t k = 0; k < g._positions.size(); ++k) {
      size_t vi = g._first_vertex + k;
      float *texel = v + ((vi / rt_vertex_row) * rt_vertex_row * 3 + (vi % rt_vertex_row) * 3) * 4;
      const LVecBase3f &p = g._positions[k];
      LVecBase4f a = g._attribs[k];
      a[3] = a[3] < 0.0f ? -1.0f : layer;
      put(texel, LVecBase4f(p[0], p[1], p[2], 1.0f));
      put(texel + 4, a);
      put(texel + 8, g._colors[k]);
    }
  }
  _vertex_tex->set_ram_image(vimg);

  int n = std::max(1, (int)_instances.size());
  if (_instance_tex->get_y_size() != n) {
    _instance_tex->setup_2d_texture(2, n, Texture::T_float, Texture::F_rgba32);
  }
  PTA_uchar iimg = PTA_uchar::empty_array((size_t)2 * n * 16);
  float *it = (float *)iimg.p();
  for (size_t i = 0; i < _instances.size(); ++i) {
    const Instance &inst = _instances[i];
    const Geometry &g = _geometries[inst._geometry];
    put(it + i * 8, LVecBase4f((float)g._first_vertex, (float)g._layer, inst._scale, 0.0f));
    put(it + i * 8 + 4, inst._color);
  }
  _instance_tex->set_ram_image(iimg);
}

/**
 * Resamples the instances' textures into the layers of the texture array, and
 * generates mipmaps for it.
 */
void RayTracingScene::
rebuild_texture_array() {
  _layers_dirty = false;
  int n = std::max<int>(1, (int)_layers.size());
  int size = _texture_size;
  _texture_array->setup_2d_texture_array(size, size, n, Texture::T_unsigned_byte, Texture::F_rgba8);
  for (int z = 0; z < (int)_layers.size(); ++z) {
    PNMImage src, dst(size, size, 4);
    if (!_layers[z]->store(src)) {
      dst.fill(1.0f);
      dst.alpha_fill(1.0f);
    } else {
      if (!src.has_alpha()) {
        src.add_alpha();
        src.alpha_fill(1.0f);
      }
      dst.quick_filter_from(src);
    }
    _texture_array->load(dst, z, 0, LoaderOptions());
  }
  if (_layers.empty()) {
    PNMImage white(size, size, 4);
    white.fill(1.0f);
    white.alpha_fill(1.0f);
    _texture_array->load(white, 0, 0, LoaderOptions());
  }
  _texture_array->set_minfilter(SamplerState::FT_linear_mipmap_linear);
  _texture_array->set_magfilter(SamplerState::FT_linear);
  _texture_array->generate_ram_mipmap_images();
}

/**
 * Sets the shader inputs for this scene on the given node: <prefix>Scene for
 * the acceleration structure, and <prefix>Vertices, <prefix>Instances and
 * <prefix>Textures for the data textures.  See the class description.
 */
void RayTracingScene::
apply_shader_inputs(NodePath np, const std::string &prefix) {
  if (_last_update_frame < 0) {
    update();
  }
  np.set_shader_input(make_shader_input(prefix + "Scene"));
  np.set_shader_input(prefix + "Vertices", _vertex_tex);
  np.set_shader_input(prefix + "Instances", _instance_tex);
  np.set_shader_input(prefix + "Textures", _texture_array);
}

/**
 * Returns a shader input with the given name that binds this scene to an
 * accelerationStructureEXT shader parameter.
 */
ShaderInput RayTracingScene::
make_shader_input(const std::string &name) {
  return ShaderInput(name, new ParamTypedRefCount(this));
}

/**
 * Returns the texture containing the vertex data.  See the class description.
 */
Texture *RayTracingScene::
get_vertex_texture() {
  if (_last_update_frame < 0) {
    update();
  }
  return _vertex_tex;
}

/**
 * Returns the texture containing the instance data.  See the class
 * description.
 */
Texture *RayTracingScene::
get_instance_texture() {
  if (_last_update_frame < 0) {
    update();
  }
  return _instance_tex;
}

/**
 * Returns the texture array containing the instances' textures.
 */
Texture *RayTracingScene::
get_texture_array() {
  if (_last_update_frame < 0) {
    update();
  }
  return _texture_array;
}

/**
 *
 */
void RayTracingScene::
output(std::ostream &out) const {
  out << "RayTracingScene(" << _instances.size() << " instances of " << _geometries.size()
      << " geometries, " << _num_triangles << " triangles, " << _layers.size() << " textures)";
}
