/**
 * PANDA 3D SOFTWARE
 * Copyright (c) Carnegie Mellon University.  All rights reserved.
 *
 * All use of this software is subject to the terms of the revised BSD
 * license.  You should have received a copy of this license along
 * with this source code in a file named "LICENSE."
 *
 * @file cDistributedObject.I
 * @author mghost99
 * @date 2026-12-15
 */

/**
 *
 */
INLINE DOID_TYPE CDistributedObject::
get_do_id() const {
  return _do_id;
}

/**
 *
 */
INLINE DOID_TYPE CDistributedObject::
get_parent_id() const {
  return _parent_id;
}

/**
 *
 */
INLINE ZONEID_TYPE CDistributedObject::
get_zone_id() const {
  return _zone_id;
}

/**
 *
 */
INLINE const DCClass *CDistributedObject::
get_dclass() const {
  return _dclass;
}

/**
 *
 */
INLINE CAstronRepository *CDistributedObject::
get_repository() const {
  return _repository;
}

/**
 * True once the object has all of its required fields and is live.  The
 * handle_ functions also run while the required fields of a new object are
 * unpacked, before this is true.
 */
INLINE bool CDistributedObject::
is_generated() const {
  return _generated;
}

/**
 * True on a client for the owner's view of an object it owns.
 */
INLINE bool CDistributedObject::
is_owner_view() const {
  return _owner_view;
}
