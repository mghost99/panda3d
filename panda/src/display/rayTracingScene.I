/**
 * PANDA 3D SOFTWARE
 * Copyright (c) Carnegie Mellon University.  All rights reserved.
 *
 * All use of this software is subject to the terms of the revised BSD
 * license.  You should have received a copy of this license along
 * with this source code in a file named "LICENSE."
 *
 * @file rayTracingScene.I
 * @author mghost99
 * @date 2026-12-08
 */

/**
 * Returns the root of the scene.  See set_root().
 */
INLINE NodePath RayTracingScene::
get_root() const {
  return _root;
}

/**
 * Returns the size of each layer of the texture array.  See
 * set_texture_size().
 */
INLINE int RayTracingScene::
get_texture_size() const {
  return _texture_size;
}

/**
 * Sets the number of frames between full scans of the scene graph.
 *
 * Between full scans, update() only follows the transforms of the instances
 * that were found, which is much cheaper.  A full scan is also done when
 * rescan() is called, and as soon as one of the found nodes is removed,
 * hidden, unmarked, or its Geom is modified.  Nodes that are newly marked for
 * ray tracing are only picked up by the next full scan.  A value of 0 scans
 * the scene graph every frame.  The default is 30.
 */
INLINE void RayTracingScene::
set_rescan_interval(int frames) {
  _rescan_interval = std::max(frames, 0);
}

/**
 * Returns the number of frames between full scans of the scene graph.  See
 * set_rescan_interval().
 */
INLINE int RayTracingScene::
get_rescan_interval() const {
  return _rescan_interval;
}

/**
 * Requests that the next update() does a full scan of the scene graph.  This
 * should be called after marking new nodes for ray tracing or changing the
 * render state of the marked nodes.
 */
INLINE void RayTracingScene::
rescan() {
  _scan_valid = false;
}

/**
 * Returns true if triangles that are mostly transparent are left out of the
 * scene.  See set_alpha_cutout().
 */
INLINE bool RayTracingScene::
get_alpha_cutout() const {
  return _alpha_cutout;
}

/**
 * Returns the number of instances in the scene.
 */
INLINE int RayTracingScene::
get_num_instances() const {
  return (int)_instances.size();
}

/**
 * Returns the number of distinct geometries in the scene.
 */
INLINE int RayTracingScene::
get_num_geometries() const {
  return (int)_geometries.size();
}

/**
 * Returns the total number of triangles in all instances of the scene.
 */
INLINE int RayTracingScene::
get_num_triangles() const {
  return _num_triangles;
}

/**
 * Returns the number of bottom-level acceleration structures that the
 * graphics back-end has built for this scene so far.
 */
INLINE int RayTracingScene::
get_num_blas_builds() const {
  return _num_blas_builds;
}

/**
 * Returns the number of times the graphics back-end has refitted a
 * bottom-level acceleration structure to animated vertices so far.
 */
INLINE int RayTracingScene::
get_num_blas_updates() const {
  return _num_blas_updates;
}

/**
 * Returns the number of times the graphics back-end has built the top-level
 * acceleration structure for this scene so far.
 */
INLINE int RayTracingScene::
get_num_tlas_builds() const {
  return _num_tlas_builds;
}

/**
 * Returns the list of geometries.  For use by the graphics back-end.
 */
INLINE const pvector<RayTracingScene::Geometry> &RayTracingScene::
get_geometries() const {
  return _geometries;
}

/**
 * Returns the list of instances.  For use by the graphics back-end.
 */
INLINE const pvector<RayTracingScene::Instance> &RayTracingScene::
get_instances() const {
  return _instances;
}

/**
 * Returns a sequence number that is incremented whenever the list of
 * geometries or any of the geometries changes.
 */
INLINE UpdateSeq RayTracingScene::
get_geometry_seq() const {
  return _geometry_seq;
}

/**
 * Returns a sequence number that is incremented whenever the list of
 * instances or any of their transforms changes.
 */
INLINE UpdateSeq RayTracingScene::
get_instance_seq() const {
  return _instance_seq;
}

/**
 * Returns a sequence number that is incremented whenever the positions of
 * animated vertices changed, without a change in the triangles.
 */
INLINE UpdateSeq RayTracingScene::
get_vertex_seq() const {
  return _vertex_seq;
}

/**
 * Returns the frame number of the last call to update(), or -1 if it has
 * never been called.
 */
INLINE int RayTracingScene::
get_last_update_frame() const {
  return _last_update_frame;
}

/**
 * Called by the graphics back-end to record the number of acceleration
 * structures it has built.
 */
INLINE void RayTracingScene::
count_builds(int num_blas, int num_tlas, int num_blas_updates) {
  _num_blas_builds += num_blas;
  _num_tlas_builds += num_tlas;
  _num_blas_updates += num_blas_updates;
}
