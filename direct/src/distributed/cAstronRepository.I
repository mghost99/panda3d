/**
 * PANDA 3D SOFTWARE
 * Copyright (c) Carnegie Mellon University.  All rights reserved.
 *
 * All use of this software is subject to the terms of the revised BSD
 * license.  You should have received a copy of this license along
 * with this source code in a file named "LICENSE."
 *
 * @file cAstronRepository.I
 * @author mghost99
 * @date 2026-12-15
 */

/**
 * The parsed .dc files.
 */
INLINE const DCFile &CAstronRepository::
get_dc_file() const {
  return _dc_file;
}

/**
 * Panda's hash of the .dc files; the client agent must compute the same one.
 */
INLINE uint32_t CAstronRepository::
get_dc_hash() const {
  return _dc_hash;
}

#ifndef CPPPARSER
/**
 *
 */
INLINE void CAstronRepository::
set_owner_view(CDistributedObject *object) {
  object->_owner_view = true;
}

/**
 *
 */
template<class T>
void CAstronRepository::
register_class() {
  _factories[(uint16_t)T::dclass_number] = [] { return PT(CDistributedObject)(new T); };
}

/**
 * The object with this doId if it is a T, or nullptr.
 */
template<class T>
PT(T) CAstronRepository::
find_as(DOID_TYPE do_id) const {
  PT(CDistributedObject) object = _objects.find(do_id);
  return PT(T)(dynamic_cast<T *>(object.p()));
}

/**
 * Every live object that is a T.
 */
template<class T>
pvector<PT(T)> CAstronRepository::
get_all() const {
  pvector<PT(T)> found;
  for (const PT(CDistributedObject) &object : _objects.get_all()) {
    if (T *typed = dynamic_cast<T *>(object.p())) {
      found.push_back(typed);
    }
  }
  return found;
}

/**
 *
 */
template<class T>
PT(T) CAstronRepository::
make_detached() const {
  PT(T) object = new T;
  describe(object, T::dclass_number, 0, 0, 0);
  return object;
}
#endif  // CPPPARSER
