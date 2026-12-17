/**
 * PANDA 3D SOFTWARE
 * Copyright (c) Carnegie Mellon University.  All rights reserved.
 *
 * All use of this software is subject to the terms of the revised BSD
 * license.  You should have received a copy of this license along
 * with this source code in a file named "LICENSE."
 *
 * @file cDistributedObject.h
 * @author mghost99
 * @date 2026-12-15
 */

#ifndef CDISTRIBUTEDOBJECT_H
#define CDISTRIBUTEDOBJECT_H

#include "astronProtocol.h"
#include "typedReferenceCount.h"

#ifndef CPPPARSER
#include <functional>
#endif

class CAstronRepository;
class DCClass;
class DCPacker;

/**
 * The base of every distributed object written in C++, on a client, an AI
 * or an UberDOG.
 *
 * dc-codegen turns each dclass of a .dc file into a class deriving from this
 * one (or from the class generated for its dc parent), with a stored value
 * and set_/d_/handle_ functions for each field.  Game code derives from a
 * generated class and overrides the handle_ functions of the fields it
 * cares about, and the announce_generate(), location_changed() and disable()
 * hooks below.
 *
 * When the repository runs a worker pool, every message for one object is
 * handled on one thread at a time, in the order it arrived, so an object's
 * own code needs no locking.
 */
class EXPCL_DIRECT_DISTRIBUTED CDistributedObject : public TypedReferenceCount {
public:
  CDistributedObject() = default;
  CDistributedObject(const CDistributedObject &copy) = delete;
  CDistributedObject &operator = (const CDistributedObject &copy) = delete;
  virtual ~CDistributedObject() = default;

PUBLISHED:
  INLINE DOID_TYPE get_do_id() const;
  INLINE DOID_TYPE get_parent_id() const;
  INLINE ZONEID_TYPE get_zone_id() const;
  INLINE const DCClass *get_dclass() const;
  INLINE CAstronRepository *get_repository() const;

  INLINE bool is_generated() const;
  INLINE bool is_owner_view() const;

  MAKE_PROPERTY(do_id, get_do_id);
  MAKE_PROPERTY(parent_id, get_parent_id);
  MAKE_PROPERTY(zone_id, get_zone_id);
  MAKE_PROPERTY(dclass, get_dclass);

public:
  // Unpacks one value of a field (the packer is positioned on it) into the
  // object and runs its handle_ function.  Returns false for a field the
  // class does not have or a value that does not unpack.  Generated.
  virtual bool unpack_field(int field, DCPacker &packer);
  // Packs the stored value of a field.  Generated.
  virtual bool pack_field(int field, DCPacker &packer) const;

#ifndef CPPPARSER
  // Runs a function on this object's worker (or right away, on the calling
  // thread, if the repository has no worker pool).  Use it to touch the
  // object from another object or from a timer.
  void post(std::function<void()> function);
#endif

protected:
  // The object has all of its required fields and is live.
  virtual void announce_generate() {}
  // The object moved (it is already at the new location when this runs).
  virtual void location_changed(DOID_TYPE parent, ZONEID_TYPE zone) {}
  // The object left this process: deleted, handed to another AI, or out of
  // a client's interests.  It is no longer in the repository.
  virtual void disable() {}

  // Sends the stored value of a field to wherever this repository sends
  // updates: the client agent on a client, the object's channel on an AI or
  // UberDOG.  Used by the generated d_ functions.
  void send_field(int field);
  // Sends the stored value of a field to one channel, a client's for
  // instance (an UberDOG answering the client that asked).
  void send_field_to(CHANNEL_TYPE channel, int field);

private:
  CAstronRepository *_repository = nullptr;
  const DCClass *_dclass = nullptr;
  DOID_TYPE _do_id = 0;
  DOID_TYPE _parent_id = 0;
  ZONEID_TYPE _zone_id = 0;
  bool _generated = false;
  bool _owner_view = false;

  friend class CAstronRepository;

public:
  static TypeHandle get_class_type() {
    return _type_handle;
  }
  static void init_type() {
    TypedReferenceCount::init_type();
    register_type(_type_handle, "CDistributedObject",
                  TypedReferenceCount::get_class_type());
  }
  virtual TypeHandle get_type() const {
    return get_class_type();
  }
  virtual TypeHandle force_init_type() {init_type(); return get_class_type();}

private:
  static TypeHandle _type_handle;
};

#include "cDistributedObject.I"

#endif
