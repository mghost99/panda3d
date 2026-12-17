/**
 * PANDA 3D SOFTWARE
 * Copyright (c) Carnegie Mellon University.  All rights reserved.
 *
 * All use of this software is subject to the terms of the revised BSD
 * license.  You should have received a copy of this license along
 * with this source code in a file named "LICENSE."
 *
 * @file checkedDatagramIterator.I
 * @author mghost99
 * @date 2026-12-15
 */

/**
 *
 */
INLINE CheckedDatagramIterator::
CheckedDatagramIterator(const void *data, size_t size) :
  _data((const unsigned char *)data),
  _size(size)
{
}

/**
 * Returns true if every read so far found enough bytes.
 */
INLINE bool CheckedDatagramIterator::
is_valid() const {
  return _valid;
}

/**
 * Marks the datagram as malformed, for a value that was read but makes no
 * sense (an unknown class number, say).
 */
INLINE void CheckedDatagramIterator::
set_invalid() {
  _valid = false;
  _index = _size;
}

/**
 *
 */
INLINE bool CheckedDatagramIterator::
get_bool() {
  return get_uint8() != 0;
}

/**
 *
 */
INLINE DOID_TYPE CheckedDatagramIterator::
get_doid() {
  return get_uint32();
}

/**
 *
 */
INLINE ZONEID_TYPE CheckedDatagramIterator::
get_zone() {
  return get_uint32();
}

/**
 *
 */
INLINE CHANNEL_TYPE CheckedDatagramIterator::
get_channel() {
  return get_uint64();
}

/**
 * The bytes not read yet; field values are unpacked from here with DCPacker.
 */
INLINE const unsigned char *CheckedDatagramIterator::
get_remaining_ptr() const {
  return _data + _index;
}

/**
 *
 */
INLINE size_t CheckedDatagramIterator::
get_remaining_size() const {
  return _size - _index;
}

/**
 *
 */
INLINE size_t CheckedDatagramIterator::
get_current_index() const {
  return _index;
}

/**
 * Returns true if size more bytes can be read; otherwise marks the datagram
 * as malformed.
 */
INLINE bool CheckedDatagramIterator::
require(size_t size) {
  if (_valid && size <= _size - _index) {
    return true;
  }
  set_invalid();
  return false;
}
