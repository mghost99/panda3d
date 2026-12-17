/**
 * PANDA 3D SOFTWARE
 * Copyright (c) Carnegie Mellon University.  All rights reserved.
 *
 * All use of this software is subject to the terms of the revised BSD
 * license.  You should have received a copy of this license along
 * with this source code in a file named "LICENSE."
 *
 * @file cAstronClientRepository.h
 * @author mghost99
 * @date 2026-12-15
 */

#ifndef CASTRONCLIENTREPOSITORY_H
#define CASTRONCLIENTREPOSITORY_H

#include "cAstronRepository.h"

#ifndef CPPPARSER
#include <map>
#endif

/**
 * A game client's connection to an Astron client agent: the C++ counterpart
 * of direct.distributed.AstronClientRepository.  It says hello, opens and
 * closes interests, generates the objects the client agent sends, applies
 * their field updates, and sends the client's own updates.
 */
class EXPCL_DIRECT_DISTRIBUTED CAstronClientRepository : public CAstronRepository {
PUBLISHED:
  // The layout of CLIENT_HELLO the client agent expects.
  enum HelloFormat {
    // Stock Astron: uint32 dc hash, string version.
    HF_standard,
    // A client agent that can resume dropped sessions: bool resuming,
    // uint64 connection id, [uint64 resume token if resuming], uint32 dc
    // hash, string version.
    HF_resumable,
  };

  explicit CAstronClientRepository(const Filename &dc_file);
  virtual ~CAstronClientRepository();

  void set_hello_format(HelloFormat format);
  HelloFormat get_hello_format() const;
  void set_connection_id(uint64_t connection_id);
  uint64_t get_connection_id() const;
  void set_resume_token(uint64_t token);
  uint64_t get_resume_token() const;

  void send_hello(const std::string &version);
  void send_disconnect();
  void send_heartbeat();
  void set_heartbeat_interval(double seconds);
  double get_heartbeat_interval() const;
  void send_location(DOID_TYPE do_id, DOID_TYPE parent, ZONEID_TYPE zone);

  bool is_hello_accepted() const;
  bool is_ejected() const;
  uint16_t get_eject_code() const;
  std::string get_eject_reason() const;

  void remove_interest(uint16_t interest);
  size_t get_num_interests() const;
  PT(CDistributedObject) find_owned(DOID_TYPE do_id) const;

  MAKE_PROPERTY(hello_format, get_hello_format, set_hello_format);
  MAKE_PROPERTY(resume_token, get_resume_token, set_resume_token);

public:
  CAstronClientRepository(const Filename &dc_file, const DCBinding *binding);
  CAstronClientRepository(const pvector<Filename> &dc_files, const DCBinding *binding);

#ifndef CPPPARSER
  // Interests.  done runs when the client agent has sent every object in
  // it.  Returns the interest's id, or 0 if the client already has the most
  // interests the client agent allows (astron-max-interests).
  uint16_t add_interest(DOID_TYPE parent, ZONEID_TYPE zone, std::function<void()> done = nullptr);
  uint16_t add_interest(DOID_TYPE parent, const pvector<ZONEID_TYPE> &zones,
                        std::function<void()> done = nullptr);
  void remove_interest(uint16_t interest, std::function<void()> done);

  // A local view of an UberDOG, which the client agent never sends: the
  // client can then send its clsend fields and receive its answers.
  template<class T>
  PT(T) add_global(DOID_TYPE do_id);
  void add_global_object(CDistributedObject *object, int dclass_number, DOID_TYPE do_id);

  // Interests the server opened for this client (CLIENTAGENT_ADD_INTEREST).
  struct ServerInterest {
    DOID_TYPE parent = 0;
    pvector<ZONEID_TYPE> zones;
  };
  std::map<uint16_t, ServerInterest> get_server_interests() const;

  void set_hello_callback(std::function<void()> callback);
  void set_eject_callback(std::function<void(uint16_t code, const std::string &reason)> callback);
  void set_object_entered_callback(std::function<void(CDistributedObject *object)> callback);
  void set_object_left_callback(std::function<void(DOID_TYPE do_id)> callback);

  void send_field(CDistributedObject *object, int field) override;
  void send_field_to(CDistributedObject *object, CHANNEL_TYPE channel, int field) override;

protected:
  void handle_message(uint16_t type, CheckedDatagramIterator &iter, CHANNEL_TYPE sender) override;
  uint64_t get_dispatch_key(uint16_t type, CheckedDatagramIterator &iter) const override;
  void update() override;
  virtual void handle_unknown_message(uint16_t type, CheckedDatagramIterator &iter);

private:
  void init();
  uint16_t open_interest(std::function<void()> done, uint32_t &context);
  void apply_fields(DOID_TYPE do_id, CheckedDatagramIterator &iter, bool several);
  void interest_done(uint32_t context);

  HelloFormat _hello_format;
  std::atomic<uint64_t> _connection_id {0};
  std::atomic<uint64_t> _resume_token {0};
  std::atomic<bool> _hello_accepted {false};
  std::atomic<uint16_t> _eject_code {0};
  double _heartbeat_interval = 0.0;
  double _last_heartbeat = -1.0e9;

  mutable std::mutex _lock;
  std::string _eject_reason;
  uint32_t _next_context = 1;
  uint16_t _next_interest = 1;
  pvector<uint16_t> _open_interests;
  std::map<uint32_t, std::function<void()>> _pending_interests;
  std::map<uint16_t, ServerInterest> _server_interests;
  ObjectTable _owned;

  std::function<void()> _hello_callback;
  std::function<void(uint16_t, const std::string &)> _eject_callback;
  std::function<void(CDistributedObject *)> _object_entered_callback;
  std::function<void(DOID_TYPE)> _object_left_callback;
#endif  // CPPPARSER
};

#ifndef CPPPARSER
/**
 *
 */
template<class T>
PT(T) CAstronClientRepository::
add_global(DOID_TYPE do_id) {
  PT(T) object = new T;
  add_global_object(object, T::dclass_number, do_id);
  return object;
}
#endif  // CPPPARSER

#endif
