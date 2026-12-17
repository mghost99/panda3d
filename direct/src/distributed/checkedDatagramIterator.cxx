/**
 * PANDA 3D SOFTWARE
 * Copyright (c) Carnegie Mellon University.  All rights reserved.
 *
 * All use of this software is subject to the terms of the revised BSD
 * license.  You should have received a copy of this license along
 * with this source code in a file named "LICENSE."
 *
 * @file checkedDatagramIterator.cxx
 * @author mghost99
 * @date 2026-12-15
 */

#include "checkedDatagramIterator.h"
#include "datagram.h"

/**
 *
 */
CheckedDatagramIterator::
CheckedDatagramIterator(const Datagram &datagram) :
  _data((const unsigned char *)datagram.get_data()),
  _size(datagram.get_length())
{
}

/**
 *
 */
uint8_t CheckedDatagramIterator::
get_uint8() {
  if (!require(1)) {
    return 0;
  }
  return _data[_index++];
}

/**
 *
 */
uint16_t CheckedDatagramIterator::
get_uint16() {
  if (!require(2)) {
    return 0;
  }
  uint16_t value = (uint16_t)(_data[_index] | (_data[_index + 1] << 8));
  _index += 2;
  return value;
}

/**
 *
 */
uint32_t CheckedDatagramIterator::
get_uint32() {
  if (!require(4)) {
    return 0;
  }
  uint32_t value = 0;
  for (size_t i = 0; i < 4; ++i) {
    value |= (uint32_t)_data[_index + i] << (8 * i);
  }
  _index += 4;
  return value;
}

/**
 *
 */
uint64_t CheckedDatagramIterator::
get_uint64() {
  if (!require(8)) {
    return 0;
  }
  uint64_t value = 0;
  for (size_t i = 0; i < 8; ++i) {
    value |= (uint64_t)_data[_index + i] << (8 * i);
  }
  _index += 8;
  return value;
}

/**
 *
 */
std::string CheckedDatagramIterator::
get_string() {
  size_t size;
  const unsigned char *data = get_blob(size);
  return data != nullptr ? std::string((const char *)data, size) : std::string();
}

/**
 *
 */
const unsigned char *CheckedDatagramIterator::
get_blob(size_t &size) {
  size = get_uint16();
  if (!require(size)) {
    size = 0;
    return nullptr;
  }
  const unsigned char *data = _data + _index;
  _index += size;
  return data;
}

/**
 *
 */
void CheckedDatagramIterator::
skip_bytes(size_t size) {
  if (require(size)) {
    _index += size;
  }
}
