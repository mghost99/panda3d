/**
 * PANDA 3D SOFTWARE
 * Copyright (c) Carnegie Mellon University.  All rights reserved.
 *
 * All use of this software is subject to the terms of the revised BSD
 * license.  You should have received a copy of this license along
 * with this source code in a file named "LICENSE."
 *
 * @file cAstronInternalRepository.h
 * @author mghost99
 * @date 2026-12-15
 */

#ifndef CASTRONINTERNALREPOSITORY_H
#define CASTRONINTERNALREPOSITORY_H

#include "cAstronRepository.h"

#ifndef CPPPARSER
#include <map>
#endif

/**
 * An AI's or UberDOG's connection to an Astron message director: the C++
 * counterpart of direct.distributed.AstronInternalRepository.
 *
 * It owns and generates distributed objects on the state server, receives
 * the objects the state server hands it, talks to the database and the
 * client agents, and hands each incoming message to the C++ object it is
 * for.  One process can stand up a whole district with it, on one thread or
 * (with set_num_threads()) on many.
 */
class EXPCL_DIRECT_DISTRIBUTED CAstronInternalRepository : public CAstronRepository {
PUBLISHED:
  explicit CAstronInternalRepository(const Filename &dc_file, CHANNEL_TYPE our_channel,
                                     CHANNEL_TYPE stateserver_channel);
  virtual ~CAstronInternalRepository();

  void set_connection_name(const std::string &name);
  void set_do_id_range(DOID_TYPE min_id, DOID_TYPE max_id);
  void set_database_channel(CHANNEL_TYPE channel);

  INLINE CHANNEL_TYPE get_our_channel() const;
  INLINE CHANNEL_TYPE get_stateserver_channel() const;
  INLINE CHANNEL_TYPE get_database_channel() const;

  CHANNEL_TYPE get_msg_sender() const;
  DOID_TYPE get_avatar_id_from_sender() const;
  DOID_TYPE get_account_id_from_sender() const;

  bool connect(const std::string &host, int port);

  // Message director.
  void register_for_channel(CHANNEL_TYPE channel);
  void unregister_for_channel(CHANNEL_TYPE channel);
  void register_for_location_channel(DOID_TYPE parent, ZONEID_TYPE zone);
  void add_post_remove(const Datagram &datagram);
  void clear_post_removes();

  DOID_TYPE allocate_do_id();

  Datagram make_datagram(CHANNEL_TYPE to, uint16_t type) const;
  static Datagram make_datagram(CHANNEL_TYPE to, CHANNEL_TYPE from, uint16_t type);
  static Datagram make_control_datagram(uint16_t type);

  // State server.
  void request_delete(DOID_TYPE do_id);
  void set_location(DOID_TYPE do_id, DOID_TYPE parent, ZONEID_TYPE zone);
  void set_ai(DOID_TYPE do_id, CHANNEL_TYPE ai_channel);
  void set_owner(DOID_TYPE do_id, CHANNEL_TYPE owner);

  // Client agent, addressed by a client's channel.
  void client_set_state(CHANNEL_TYPE client, AstronProtocol::ClientState state);
  void client_set_id(CHANNEL_TYPE client, CHANNEL_TYPE id);
  void client_send_datagram(CHANNEL_TYPE client, const Datagram &datagram);
  void client_eject(CHANNEL_TYPE client, uint16_t code, const std::string &reason);
  void client_drop(CHANNEL_TYPE client);
  void client_open_channel(CHANNEL_TYPE client, CHANNEL_TYPE channel);
  void client_close_channel(CHANNEL_TYPE client, CHANNEL_TYPE channel);
  void client_add_post_remove(CHANNEL_TYPE client, const Datagram &datagram);
  void client_clear_post_removes(CHANNEL_TYPE client);
  void client_declare_object(CHANNEL_TYPE client, DOID_TYPE do_id, uint16_t dclass);
  void client_undeclare_object(CHANNEL_TYPE client, DOID_TYPE do_id);
  void client_add_session_object(CHANNEL_TYPE client, DOID_TYPE do_id);
  void client_remove_session_object(CHANNEL_TYPE client, DOID_TYPE do_id);
  void client_add_interest(CHANNEL_TYPE client, uint16_t interest, DOID_TYPE parent, ZONEID_TYPE zone);
  void client_add_interest_multiple(CHANNEL_TYPE client, uint16_t interest, DOID_TYPE parent,
                                    const pvector<ZONEID_TYPE> &zones);
  void client_remove_interest(CHANNEL_TYPE client, uint16_t interest);
  void client_set_spatial_view(CHANNEL_TYPE client, DOID_TYPE view_object,
                               uint32_t view_distance, uint32_t enemy_distance);

  void db_set_fields(DOID_TYPE do_id, const Datagram &packed_fields);
  void db_delete(DOID_TYPE do_id);
  void dbss_delete_disk(DOID_TYPE do_id);

public:
  CAstronInternalRepository(const Filename &dc_file, const DCBinding *binding,
                            CHANNEL_TYPE our_channel, CHANNEL_TYPE stateserver_channel);
  CAstronInternalRepository(const pvector<Filename> &dc_files, const DCBinding *binding,
                            CHANNEL_TYPE our_channel, CHANNEL_TYPE stateserver_channel);

  // What the database server returned for an object.
  struct StoredObject {
    bool found = false;
    uint16_t dclass = 0;
    pvector<FieldValue> values;
  };

#ifndef CPPPARSER
  // Creates an object on the state server, owned by this process.  stage
  // sets its required fields first (with the generated set_ functions).
  template<class T>
  PT(T) create(DOID_TYPE parent, ZONEID_TYPE zone, std::function<void(T &)> stage = nullptr,
               DOID_TYPE do_id = 0);
  // The same for an object made by hand; other_fields are sent with it.
  void generate_with_required(CDistributedObject *object, int dclass_number, DOID_TYPE parent,
                              ZONEID_TYPE zone, DOID_TYPE do_id = 0,
                              const pvector<int> &other_fields = pvector<int>());

  // A global object (an UberDOG) with a fixed doId, handled by this process.
  template<class T>
  PT(T) add_global(DOID_TYPE do_id);
  void add_global_object(CDistributedObject *object, int dclass_number, DOID_TYPE do_id);

  // Database server and DBSS.  Each callback runs when the answer arrives, on
  // the worker the request was made from.
  void db_create(uint16_t dclass, const pvector<FieldValue> &values,
                 std::function<void(DOID_TYPE do_id)> callback);
  void db_get_all(DOID_TYPE do_id, std::function<void(const StoredObject &object)> callback);
  void db_get_fields(DOID_TYPE do_id, const pvector<int> &fields,
                     std::function<void(const StoredObject &object)> callback);
  void db_set_fields(DOID_TYPE do_id, const pvector<FieldValue> &values);
  void dbss_activate(DOID_TYPE do_id, DOID_TYPE parent, ZONEID_TYPE zone);
  void dbss_activate(DOID_TYPE do_id, DOID_TYPE parent, ZONEID_TYPE zone, uint16_t dclass,
                     const pvector<FieldValue> &values);
  void dbss_get_activated(DOID_TYPE do_id, std::function<void(bool activated)> callback);

  // An object the state server handed this process (ENTER_AI or
  // ENTER_LOCATION) was generated here.
  void set_object_entered_callback(std::function<void(CDistributedObject *object)> callback);
  // An object left this process.
  void set_object_left_callback(std::function<void(DOID_TYPE do_id)> callback);

  void send_field(CDistributedObject *object, int field) override;
  void send_field_to(CDistributedObject *object, CHANNEL_TYPE channel, int field) override;

protected:
  void handle_message(uint16_t type, CheckedDatagramIterator &iter, CHANNEL_TYPE sender) override;
  uint64_t get_dispatch_key(uint16_t type, CheckedDatagramIterator &iter) const override;
  // Messages this class does not handle; override it for a cluster's own.
  virtual void handle_unknown_message(uint16_t type, CheckedDatagramIterator &iter,
                                      CHANNEL_TYPE sender);

private:
  template<class Callback>
  struct Pending {
    uint64_t _key;
    Callback _callback;
  };

  uint32_t next_context();
  uint64_t current_key() const;
  void apply_fields(DOID_TYPE do_id, CheckedDatagramIterator &iter, bool several);
  void object_left(DOID_TYPE do_id);
  bool read_stored_fields(CheckedDatagramIterator &iter, StoredObject &stored, bool with_class);
  template<class Callback, class... Args>
  void answer(std::map<uint32_t, Pending<Callback>> &pending, uint32_t context, Args &&...args);

  CHANNEL_TYPE _our_channel;
  CHANNEL_TYPE _stateserver_channel;
  CHANNEL_TYPE _database_channel = 0;
  std::string _connection_name = "C++ internal repository";

  std::mutex _id_lock;
  DOID_TYPE _next_do_id = 0;
  DOID_TYPE _max_do_id = 0;
  std::atomic<uint32_t> _next_context {1};

  std::mutex _pending_lock;
  std::map<uint32_t, Pending<std::function<void(DOID_TYPE)>>> _pending_creates;
  std::map<uint32_t, Pending<std::function<void(const StoredObject &)>>> _pending_queries;
  std::map<uint32_t, Pending<std::function<void(bool)>>> _pending_activations;

  std::function<void(CDistributedObject *)> _object_entered_callback;
  std::function<void(DOID_TYPE)> _object_left_callback;
#endif  // CPPPARSER
};

#include "cAstronInternalRepository.I"

#endif
