/**
 * PANDA 3D SOFTWARE
 * Copyright (c) Carnegie Mellon University.  All rights reserved.
 *
 * All use of this software is subject to the terms of the revised BSD
 * license.  You should have received a copy of this license along
 * with this source code in a file named "LICENSE."
 *
 * @file checkedDatagramIterator.h
 * @author mghost99
 * @date 2026-12-15
 */

#ifndef CHECKEDDATAGRAMITERATOR_H
#define CHECKEDDATAGRAMITERATOR_H

#include "astronProtocol.h"

#include <string>

class Datagram;

/**
 * A reader over a datagram received from the network that checks every read
 * against what is left.
 *
 * DatagramIterator asserts on a short read and then hands back zeros, which
 * would let a truncated message be acted on.  This one instead remembers that
 * it ran out (is_valid() becomes false and stays false) and returns zeros from
 * then on, so a handler reads everything it needs, checks is_valid() once,
 * and only then changes anything.
 */
class EXPCL_DIRECT_DISTRIBUTED CheckedDatagramIterator {
public:
  INLINE CheckedDatagramIterator(const void *data, size_t size);
  explicit CheckedDatagramIterator(const Datagram &datagram);

  INLINE bool is_valid() const;
  INLINE void set_invalid();

  uint8_t get_uint8();
  uint16_t get_uint16();
  uint32_t get_uint32();
  uint64_t get_uint64();
  INLINE bool get_bool();
  std::string get_string();
  // A uint16 length, then that many bytes.  Returns a pointer into the
  // datagram, or nullptr (and size 0) if it is short.
  const unsigned char *get_blob(size_t &size);

  INLINE DOID_TYPE get_doid();
  INLINE ZONEID_TYPE get_zone();
  INLINE CHANNEL_TYPE get_channel();

  void skip_bytes(size_t size);

  INLINE const unsigned char *get_remaining_ptr() const;
  INLINE size_t get_remaining_size() const;
  INLINE size_t get_current_index() const;

private:
  INLINE bool require(size_t size);

  const unsigned char *_data;
  size_t _size;
  size_t _index = 0;
  bool _valid = true;
};

#include "checkedDatagramIterator.I"

#endif
