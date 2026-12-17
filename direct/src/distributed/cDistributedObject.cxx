/**
 * PANDA 3D SOFTWARE
 * Copyright (c) Carnegie Mellon University.  All rights reserved.
 *
 * All use of this software is subject to the terms of the revised BSD
 * license.  You should have received a copy of this license along
 * with this source code in a file named "LICENSE."
 *
 * @file cDistributedObject.cxx
 * @author mghost99
 * @date 2026-12-15
 */

#include "cDistributedObject.h"
#include "cAstronRepository.h"
#include "config_distributed.h"

TypeHandle CDistributedObject::_type_handle;

/**
 * The generated classes override this; a field reaching the base class is
 * not in the object's dclass.
 */
bool CDistributedObject::
unpack_field(int, DCPacker &) {
  return false;
}

/**
 *
 */
bool CDistributedObject::
pack_field(int, DCPacker &) const {
  return false;
}

/**
 *
 */
void CDistributedObject::
post(std::function<void()> function) {
  nassertv(_repository != nullptr);
  _repository->post_to_object(this, std::move(function));
}

/**
 *
 */
void CDistributedObject::
send_field(int field) {
  if (_repository == nullptr || !_generated) {
    distributed_cat.error()
      << "d_ function called on an object that is not generated; use the set_ "
         "function before generating it\n";
    return;
  }
  _repository->send_field(this, field);
}

/**
 *
 */
void CDistributedObject::
send_field_to(CHANNEL_TYPE channel, int field) {
  nassertv(_repository != nullptr);
  _repository->send_field_to(this, channel, field);
}
