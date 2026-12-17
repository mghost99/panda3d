/**
 * PANDA 3D SOFTWARE
 * Copyright (c) Carnegie Mellon University.  All rights reserved.
 *
 * All use of this software is subject to the terms of the revised BSD
 * license.  You should have received a copy of this license along
 * with this source code in a file named "LICENSE."
 *
 * @file cAstronRepository.h
 * @author mghost99
 * @date 2026-12-15
 */

#ifndef CASTRONREPOSITORY_H
#define CASTRONREPOSITORY_H

#include "astronProtocol.h"
#include "cDistributedObject.h"
#include "checkedDatagramIterator.h"
#include "datagram.h"
#include "dcFile.h"
#include "filename.h"
#include "pointerTo.h"
#include "pvector.h"

#ifndef CPPPARSER
#include <atomic>
#include <functional>
#include <memory>
#include <mutex>
#include <shared_mutex>
#include <string>
#include <unordered_map>
#include <vector>
#endif

class AstronWorkerPool;
class DCField;

/**
 * What dc-codegen generates for a set of .dc files: a function that looks up
 * the generated classes and fields in the parsed file, and the hash of the
 * files the code was made from.  Pass it to a repository's constructor.
 */
struct DCBinding {
  void (*bind)(const DCFile &file);
  uint32_t generated_hash;
};

/**
 * The object repository that the C++ Astron client and internal (AI and
 * UberDOG) repositories share: the parsed .dc file, the connection, the
 * table of live objects, and the packing and unpacking of field values with
 * DCPacker, so the wire format is the same as Panda's Python repositories'.
 *
 * By default everything runs on the thread that calls poll().  Call
 * set_num_threads() before connecting to have a network thread do the
 * socket work and a pool of worker threads handle the messages instead,
 * ordered per object (or per zone, see set_ordering()).
 */
class EXPCL_DIRECT_DISTRIBUTED CAstronRepository {
PUBLISHED:
  enum Ordering {
    // Messages for one object are handled in order, one at a time; different
    // objects in parallel.
    O_object,
    // Messages for objects in one location (parent and zone) are handled in
    // order, one at a time; different locations in parallel.
    O_zone,
  };

  virtual ~CAstronRepository();

  bool connect(const std::string &host, int port);
  void disconnect();
  bool is_connected() const;

  void poll();
  void flush();
  void run();
  void stop();

  void set_num_threads(int num_threads);
  int get_num_threads() const;
  void set_ordering(Ordering ordering);
  Ordering get_ordering() const;
  void wait_idle();

  INLINE const DCFile &get_dc_file() const;
  INLINE uint32_t get_dc_hash() const;

  bool handle_datagram(const Datagram &datagram);
  void send(const Datagram &datagram);

  PT(CDistributedObject) find_object(DOID_TYPE do_id) const;
  size_t get_num_objects() const;

  size_t get_num_malformed() const;
  std::string get_last_error() const;

  MAKE_PROPERTY(dc_hash, get_dc_hash);
  MAKE_PROPERTY(num_threads, get_num_threads, set_num_threads);
  MAKE_PROPERTY(ordering, get_ordering, set_ordering);

public:
  enum Framing {
    F_client,
    F_internal,
  };

  // Which required fields a message carries.  The state server sends a
  // server every required field, a client only the broadcast or clrecv ones,
  // and an owner those and the ownrecv ones.
  enum Audience {
    A_server,
    A_client,
    A_owner,
  };

  // The raw packed bytes of one field value, as the database keeps them.
  struct FieldValue {
    int field;
    std::string bytes;
  };

  // One field's packed value, measured against the field but not yet written
  // into an object.  Messages with several values read them all first, so a
  // malformed message changes nothing.
  struct FieldUpdate {
    const DCField *field;
    const unsigned char *data;
    size_t size;
  };

#ifndef CPPPARSER
  // Makes objects of T's dclass with T's default constructor when they
  // arrive from the network.  T is a generated class or one derived from it.
  template<class T> void register_class();

  template<class T> PT(T) find_as(DOID_TYPE do_id) const;
  template<class T> pvector<PT(T)> get_all() const;

  // An object of T that is not in the table and never generated: a holder
  // for values going to or coming from the database.
  template<class T> PT(T) make_detached() const;

  std::string pack_field(const CDistributedObject *object, int field) const;
  std::string pack_required(const CDistributedObject *object, Audience audience = A_server) const;
  // uint16 count, then [uint16 field, value] for each field given.
  std::string pack_fields(const CDistributedObject *object, const pvector<int> &fields) const;
  pvector<FieldValue> pack_values(const CDistributedObject *object, const pvector<int> &fields) const;

  bool read_update(const CDistributedObject *object, int field, CheckedDatagramIterator &iter,
                   FieldUpdate &update) const;
  // uint16 count, then [uint16 field, value] * count.
  bool read_updates(const CDistributedObject *object, CheckedDatagramIterator &iter,
                    pvector<FieldUpdate> &updates) const;
  bool apply_update(CDistributedObject *object, const FieldUpdate &update) const;
  bool unpack_field(CDistributedObject *object, int field, CheckedDatagramIterator &iter) const;
  bool unpack_required(CDistributedObject *object, CheckedDatagramIterator &iter,
                       Audience audience = A_server) const;
  bool unpack_other(CDistributedObject *object, CheckedDatagramIterator &iter) const;
  bool unpack_values(CDistributedObject *object, const pvector<FieldValue> &values) const;

  // Sends an object's field: a client sends to the client agent, an AI or
  // UberDOG to the object's channel.
  virtual void send_field(CDistributedObject *object, int field) = 0;
  virtual void send_field_to(CDistributedObject *object, CHANNEL_TYPE channel, int field) = 0;

  // Runs a function on the worker of a key (or right away, without a pool).
  void post(uint64_t key, std::function<void()> function);
  void post_to_object(CDistributedObject *object, std::function<void()> function);
  uint64_t get_object_key(const CDistributedObject *object) const;

  // Hands every outgoing datagram to a function instead of the connection,
  // so tests can see exactly what would go on the wire.
  void set_transport(std::function<void(const Datagram &)> transport);

  // Runs (on the repository's own strand) when the connection is lost.
  void set_disconnect_callback(std::function<void()> callback);

  void log_error(const std::string &message) const;

protected:
  CAstronRepository(const Filename &dc_file, const DCBinding *binding, Framing framing);
  CAstronRepository(const pvector<Filename> &dc_files, const DCBinding *binding, Framing framing);

  virtual void handle_message(uint16_t type, CheckedDatagramIterator &iter, CHANNEL_TYPE sender) = 0;
  // The strand a message goes to: an object's key for messages about one
  // object, 0 (the repository's own strand) otherwise.  iter is positioned
  // after the message type.
  virtual uint64_t get_dispatch_key(uint16_t type, CheckedDatagramIterator &iter) const = 0;
  uint64_t get_key_for(DOID_TYPE do_id, DOID_TYPE parent, ZONEID_TYPE zone) const;
  // Runs on each poll(), or each turn of the network thread: for timed work
  // like heartbeats.
  virtual void update() {}

  // The live objects, by doId, safe to use from several workers.
  class ObjectTable {
  public:
    PT(CDistributedObject) find(DOID_TYPE do_id) const;
    bool insert(PT(CDistributedObject) object);
    PT(CDistributedObject) remove(DOID_TYPE do_id);
    size_t size() const;
    pvector<PT(CDistributedObject)> get_all() const;

  private:
    mutable std::shared_mutex _lock;
    std::unordered_map<DOID_TYPE, PT(CDistributedObject)> _objects;
  };

  PT(CDistributedObject) make_object(uint16_t dclass_number) const;
  void describe(CDistributedObject *object, int dclass_number, DOID_TYPE do_id,
                DOID_TYPE parent, ZONEID_TYPE zone) const;
  void mark_generated(CDistributedObject *object);
  INLINE static void set_owner_view(CDistributedObject *object);
  void move_object(CDistributedObject *object, DOID_TYPE parent, ZONEID_TYPE zone);
  PT(CDistributedObject) remove_object(ObjectTable &table, DOID_TYPE do_id);
  // Generates an object from a CREATE or ENTER message: uint32 do_id,
  // uint32 parent, uint32 zone, uint16 dclass, the required fields, and the
  // other fields if with_other.  An object already known is left as it is.
  PT(CDistributedObject) enter_object(CheckedDatagramIterator &iter, bool with_other,
                                      ObjectTable &table, Audience audience, bool &is_new);

  ObjectTable _objects;

private:
  void read_dc_files(const pvector<Filename> &dc_files, const DCBinding *binding);
  void dispatch(const Datagram &datagram);
  bool read_value(const DCField *field, CheckedDatagramIterator &iter, FieldUpdate &update) const;
  static bool carries(const DCField *field, Audience audience);
  void io_thread_main();
  void start_threads();
  void stop_threads();
  void lost_connection();

  DCFile _dc_file;
  uint32_t _dc_hash = 0;
  Framing _framing;
  std::unordered_map<uint16_t, std::function<PT(CDistributedObject)()>> _factories;

  struct Connection;
  std::unique_ptr<Connection> _connection;
  std::atomic<bool> _connected {false};
  std::atomic<bool> _running {false};

  int _num_threads = 0;
  Ordering _ordering = O_object;
  std::unique_ptr<AstronWorkerPool> _pool;

  std::function<void(const Datagram &)> _transport;
  std::function<void()> _disconnect_callback;
  mutable std::mutex _transport_lock;

  std::atomic<size_t> _num_malformed {0};
  mutable std::mutex _error_lock;
  mutable std::string _last_error;
#endif  // CPPPARSER
};

#include "cAstronRepository.I"

#endif
