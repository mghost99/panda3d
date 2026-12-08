/**
 * PANDA 3D SOFTWARE
 * Copyright (c) Carnegie Mellon University.  All rights reserved.
 *
 * All use of this software is subject to the terms of the revised BSD
 * license.  You should have received a copy of this license along
 * with this source code in a file named "LICENSE."
 *
 * @file rayTracingScene.h
 * @author mghost99
 * @date 2026-12-08
 */

#ifndef RAYTRACINGSCENE_H
#define RAYTRACINGSCENE_H

#include "pandabase.h"
#include "typedReferenceCount.h"
#include "nodePath.h"
#include "texture.h"
#include "geom.h"
#include "updateSeq.h"
#include "pvector.h"

class ShaderInput;

/**
 * Describes a part of the scene graph for hardware ray tracing.  Every
 * GeomNode at or below a node that was marked with NodePath::set_ray_traced()
 * and that is under the root of this scene is added to it.  The graphics
 * back-end builds a bottom-level acceleration structure for each Geom, which
 * is rebuilt only when the Geom is modified, and a top-level acceleration
 * structure that places the instances with their transforms relative to the
 * root, which is rebuilt only when an instance moved or the set of instances
 * changed.  The bottom-level structure of a Geom with animated vertices, such
 * as an Actor, is refitted to the animated vertices whenever they change.
 *
 * The scene is passed to shaders as a shader input; apply_shader_inputs()
 * sets the following inputs, under a configurable prefix:
 *
 *   uniform accelerationStructureEXT u_rtScene;
 *   uniform sampler2D u_rtVertices;       // RGBA32F, 3 texels per vertex
 *   uniform sampler2D u_rtInstances;      // RGBA32F, 2 texels per instance
 *   uniform sampler2DArray u_rtTextures;  // the instances' textures
 *
 * The data textures allow shading a hit.  For the instance with custom index
 * i and the primitive index p of the hit, they contain:
 *
 *   u_rtInstances texel (0, i): first vertex, texture layer or -1, scale
 *   u_rtInstances texel (1, i): flat color multiplied by the color scale
 *
 * and for each of the three vertices k of the triangle, with vertex index
 * v = first + 3p + k, at texel ((v % 1024) * 3 + j, v / 1024):
 *
 *   j = 0: object-space position (x, y, z, 1)
 *   j = 1: texture coordinate (x, y), texels per object-space unit at the
 *          layer size (z), texture layer or -1 (w)
 *   j = 2: vertex color
 */
class EXPCL_PANDA_DISPLAY RayTracingScene : public TypedReferenceCount {
PUBLISHED:
  explicit RayTracingScene(const NodePath &root = NodePath());
  virtual ~RayTracingScene();

  void set_root(const NodePath &root);
  INLINE NodePath get_root() const;
  MAKE_PROPERTY(root, get_root, set_root);

  void set_texture_size(int size);
  INLINE int get_texture_size() const;
  MAKE_PROPERTY(texture_size, get_texture_size, set_texture_size);

  INLINE void set_rescan_interval(int frames);
  INLINE int get_rescan_interval() const;
  MAKE_PROPERTY(rescan_interval, get_rescan_interval, set_rescan_interval);
  INLINE void rescan();

  void set_alpha_cutout(bool enable);
  INLINE bool get_alpha_cutout() const;
  MAKE_PROPERTY(alpha_cutout, get_alpha_cutout, set_alpha_cutout);

  bool update(Thread *current_thread = Thread::get_current_thread());

  void apply_shader_inputs(NodePath np, const std::string &prefix = "u_rt");
  ShaderInput make_shader_input(const std::string &name);

  Texture *get_vertex_texture();
  Texture *get_instance_texture();
  Texture *get_texture_array();

  INLINE int get_num_instances() const;
  INLINE int get_num_geometries() const;
  INLINE int get_num_triangles() const;
  INLINE int get_num_blas_builds() const;
  INLINE int get_num_blas_updates() const;
  INLINE int get_num_tlas_builds() const;

  void output(std::ostream &out) const;

public:
  // The geometry and instance lists, for the graphics back-end.
  struct Geometry {
    CPT(Geom) _geom;
    PT(Texture) _texture;
    bool _vertex_color;
    // The modified stamps of the Geom and of its vertex data at the time it
    // was read.
    UpdateSeq _modified;
    UpdateSeq _vdata_modified;
    // Whether the vertices are animated, and the animated vertex data from
    // which the positions were last read.
    bool _animated;
    CPT(GeomVertexData) _animated_vdata;
    UpdateSeq _animated_modified;
    // Uniquely identifies this geometry for as long as it exists.
    unsigned int _id;
    // Incremented whenever the geometry was read again.
    unsigned int _version;
    // Incremented whenever only the positions changed, with the same
    // triangles, so that the acceleration structure can be refitted.
    unsigned int _vertex_version;
    int _first_vertex;
    int _layer;
    // Three vertices per triangle, in object space.
    pvector<LVecBase3f> _positions;
    // Texture coordinate, texel density, and texture layer per vertex.
    pvector<LVecBase4f> _attribs;
    pvector<LVecBase4f> _colors;
    // The row in the vertex data of each vertex in _positions.
    pvector<int> _rows;
    bool _used;
  };
  struct Instance {
    // Index into the geometry list.
    int _geometry;
    // Object to root transform.
    LMatrix4 _transform;
    LColor _color;
    float _scale;
  };

  INLINE const pvector<Geometry> &get_geometries() const;
  INLINE const pvector<Instance> &get_instances() const;
  INLINE UpdateSeq get_geometry_seq() const;
  INLINE UpdateSeq get_instance_seq() const;
  INLINE UpdateSeq get_vertex_seq() const;
  INLINE int get_last_update_frame() const;
  INLINE void count_builds(int num_blas, int num_tlas, int num_blas_updates = 0);

private:
  bool gather_geometry(Geometry &geometry, const Geom *geom, Thread *current_thread);
  bool animate_geometry(Geometry &geometry, Thread *current_thread);
  bool update_animated(Thread *current_thread);
  void rebuild_data_textures();
  void rebuild_texture_array();

  NodePath _root;
  int _texture_size;
  bool _alpha_cutout;
  pvector<Geometry> _geometries;
  pvector<Instance> _instances;
  pvector<PT(Texture)> _layers;
  UpdateSeq _geometry_seq;
  UpdateSeq _instance_seq;
  UpdateSeq _vertex_seq;
  unsigned int _next_id;
  int _num_triangles;
  int _num_blas_builds;
  int _num_blas_updates;
  int _num_tlas_builds;
  int _last_update_frame;
  bool _data_dirty;
  bool _layers_dirty;

  // The node and Geom of each instance as found by the last full scan, in the
  // same order as _instances.
  struct ScanEntry {
    NodePath _np;
    const Geom *_geom;
  };
  pvector<ScanEntry> _scan;
  bool _scan_valid;
  int _frames_since_scan;
  int _rescan_interval;

  PT(Texture) _vertex_tex;
  PT(Texture) _instance_tex;
  PT(Texture) _texture_array;

public:
  static TypeHandle get_class_type() {
    return _type_handle;
  }
  static void init_type() {
    TypedReferenceCount::init_type();
    register_type(_type_handle, "RayTracingScene",
                  TypedReferenceCount::get_class_type());
  }
  virtual TypeHandle get_type() const {
    return get_class_type();
  }
  virtual TypeHandle force_init_type() {init_type(); return get_class_type();}

private:
  static TypeHandle _type_handle;
};

INLINE std::ostream &operator << (std::ostream &out, const RayTracingScene &scene) {
  scene.output(out);
  return out;
}

#include "rayTracingScene.I"

#endif
