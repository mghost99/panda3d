/**
 * PANDA 3D SOFTWARE
 * Copyright (c) Carnegie Mellon University.  All rights reserved.
 *
 * All use of this software is subject to the terms of the revised BSD
 * license.  You should have received a copy of this license along
 * with this source code in a file named "LICENSE."
 *
 * @file cAstronInternalRepository.I
 * @author mghost99
 * @date 2026-12-15
 */

/**
 * This process's own channel: the sender of what it sends, and where the
 * state server sends what belongs to the objects it owns.
 */
INLINE CHANNEL_TYPE CAstronInternalRepository::
get_our_channel() const {
  return _our_channel;
}

/**
 *
 */
INLINE CHANNEL_TYPE CAstronInternalRepository::
get_stateserver_channel() const {
  return _stateserver_channel;
}

/**
 *
 */
INLINE CHANNEL_TYPE CAstronInternalRepository::
get_database_channel() const {
  return _database_channel;
}

#ifndef CPPPARSER
/**
 *
 */
template<class T>
PT(T) CAstronInternalRepository::
create(DOID_TYPE parent, ZONEID_TYPE zone, std::function<void(T &)> stage, DOID_TYPE do_id) {
  PT(T) object = new T;
  describe(object, T::dclass_number, 0, parent, zone);
  if (stage) {
    stage(*object);
  }
  generate_with_required(object, T::dclass_number, parent, zone, do_id);
  return object;
}

/**
 *
 */
template<class T>
PT(T) CAstronInternalRepository::
add_global(DOID_TYPE do_id) {
  PT(T) object = new T;
  add_global_object(object, T::dclass_number, do_id);
  return object;
}
#endif  // CPPPARSER
