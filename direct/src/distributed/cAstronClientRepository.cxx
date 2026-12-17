/**
 * PANDA 3D SOFTWARE
 * Copyright (c) Carnegie Mellon University.  All rights reserved.
 *
 * All use of this software is subject to the terms of the revised BSD
 * license.  You should have received a copy of this license along
 * with this source code in a file named "LICENSE."
 *
 * @file cAstronClientRepository.cxx
 * @author mghost99
 * @date 2026-12-15
 */

#include "cAstronClientRepository.h"
#include "config_distributed.h"

#include <algorithm>
#include <chrono>

typedef AstronProtocol AP;

namespace {
  Datagram client_datagram(uint16_t type) {
    Datagram datagram;
    datagram.add_uint16(type);
    return datagram;
  }

  double now_seconds() {
    using namespace std::chrono;
    return duration<double>(steady_clock::now().time_since_epoch()).count();
  }
}

/**
 * A client without generated classes (from Python, for instance).
 */
CAstronClientRepository::
CAstronClientRepository(const Filename &dc_file) :
  CAstronClientRepository(dc_file, nullptr)
{
}

/**
 *
 */
CAstronClientRepository::
CAstronClientRepository(const Filename &dc_file, const DCBinding *binding) :
  CAstronRepository(dc_file, binding, F_client)
{
  init();
}

/**
 *
 */
CAstronClientRepository::
CAstronClientRepository(const pvector<Filename> &dc_files, const DCBinding *binding) :
  CAstronRepository(dc_files, binding, F_client)
{
  init();
}

/**
 *
 */
CAstronClientRepository::
~CAstronClientRepository() {
  disconnect();
}

/**
 *
 */
void CAstronClientRepository::
init() {
  _hello_format = (astron_hello_format.get_value() == "resumable") ? HF_resumable : HF_standard;
  _heartbeat_interval = astron_heartbeat_interval;
}

/**
 * Which CLIENT_HELLO layout send_hello() writes.  The default comes from the
 * astron-hello-format config variable ("standard" or "resumable").
 */
void CAstronClientRepository::
set_hello_format(HelloFormat format) {
  _hello_format = format;
}

/**
 *
 */
CAstronClientRepository::HelloFormat CAstronClientRepository::
get_hello_format() const {
  return _hello_format;
}

/**
 * The id a resumable hello sends; 0 asks for no resumable session.
 */
void CAstronClientRepository::
set_connection_id(uint64_t connection_id) {
  _connection_id = connection_id;
}

/**
 *
 */
uint64_t CAstronClientRepository::
get_connection_id() const {
  return _connection_id;
}

/**
 * A token from an earlier session: the next resumable hello asks to resume
 * it.  Set 0 to start a new session.
 */
void CAstronClientRepository::
set_resume_token(uint64_t token) {
  _resume_token = token;
}

/**
 * The token a resumable client agent sends back with its heartbeats (0 until
 * it sends one).  Keep it to resume after a dropped connection.
 */
uint64_t CAstronClientRepository::
get_resume_token() const {
  return _resume_token;
}

/**
 * CLIENT_HELLO with the .dc hash and the game version.
 */
void CAstronClientRepository::
send_hello(const std::string &version) {
  Datagram datagram = client_datagram(AP::CLIENT_HELLO);
  if (_hello_format == HF_resumable) {
    uint64_t token = _resume_token;
    datagram.add_bool(token != 0);
    datagram.add_uint64(_connection_id);
    if (token != 0) {
      datagram.add_uint64(token);
    }
  }
  datagram.add_uint32(get_dc_hash());
  datagram.add_string(version);
  send(datagram);
}

/**
 *
 */
void CAstronClientRepository::
send_disconnect() {
  send(client_datagram(AP::CLIENT_DISCONNECT));
}

/**
 *
 */
void CAstronClientRepository::
send_heartbeat() {
  _last_heartbeat = now_seconds();
  send(client_datagram(AP::CLIENT_HEARTBEAT));
}

/**
 * Sends a heartbeat this often while connected (0 to stop).  The default
 * comes from the astron-heartbeat-interval config variable.
 */
void CAstronClientRepository::
set_heartbeat_interval(double seconds) {
  _heartbeat_interval = seconds;
}

/**
 *
 */
double CAstronClientRepository::
get_heartbeat_interval() const {
  return _heartbeat_interval;
}

/**
 *
 */
void CAstronClientRepository::
update() {
  if (_heartbeat_interval > 0.0 && _hello_accepted &&
      now_seconds() - _last_heartbeat >= _heartbeat_interval) {
    send_heartbeat();
  }
}

/**
 *
 */
void CAstronClientRepository::
send_location(DOID_TYPE do_id, DOID_TYPE parent, ZONEID_TYPE zone) {
  Datagram datagram = client_datagram(AP::CLIENT_OBJECT_LOCATION);
  datagram.add_uint32(do_id);
  datagram.add_uint32(parent);
  datagram.add_uint32(zone);
  send(datagram);
}

/**
 *
 */
bool CAstronClientRepository::
is_hello_accepted() const {
  return _hello_accepted;
}

/**
 *
 */
bool CAstronClientRepository::
is_ejected() const {
  return _eject_code != 0;
}

/**
 *
 */
uint16_t CAstronClientRepository::
get_eject_code() const {
  return _eject_code;
}

/**
 *
 */
std::string CAstronClientRepository::
get_eject_reason() const {
  std::lock_guard<std::mutex> guard(_lock);
  return _eject_reason;
}

/**
 * Picks an interest id and a context, or returns 0 when no more interests
 * are allowed.
 */
uint16_t CAstronClientRepository::
open_interest(std::function<void()> done, uint32_t &context) {
  std::lock_guard<std::mutex> guard(_lock);
  if ((int)_open_interests.size() >= astron_max_interests) {
    distributed_cat.error()
      << "Already at astron-max-interests (" << astron_max_interests << ").\n";
    return 0;
  }
  uint16_t interest = 0;
  do {
    interest = _next_interest++;
    if (_next_interest == 0) {
      _next_interest = 1;
    }
  } while (std::find(_open_interests.begin(), _open_interests.end(), interest) != _open_interests.end());
  _open_interests.push_back(interest);
  context = _next_context++;
  _pending_interests[context] = std::move(done);
  return interest;
}

/**
 *
 */
uint16_t CAstronClientRepository::
add_interest(DOID_TYPE parent, ZONEID_TYPE zone, std::function<void()> done) {
  uint32_t context;
  uint16_t interest = open_interest(std::move(done), context);
  if (interest == 0) {
    return 0;
  }
  Datagram datagram = client_datagram(AP::CLIENT_ADD_INTEREST);
  datagram.add_uint32(context);
  datagram.add_uint16(interest);
  datagram.add_uint32(parent);
  datagram.add_uint32(zone);
  send(datagram);
  return interest;
}

/**
 *
 */
uint16_t CAstronClientRepository::
add_interest(DOID_TYPE parent, const pvector<ZONEID_TYPE> &zones, std::function<void()> done) {
  uint32_t context;
  uint16_t interest = open_interest(std::move(done), context);
  if (interest == 0) {
    return 0;
  }
  Datagram datagram = client_datagram(AP::CLIENT_ADD_INTEREST_MULTIPLE);
  datagram.add_uint32(context);
  datagram.add_uint16(interest);
  datagram.add_uint32(parent);
  datagram.add_uint16((uint16_t)zones.size());
  for (ZONEID_TYPE zone : zones) {
    datagram.add_uint32(zone);
  }
  send(datagram);
  return interest;
}

/**
 *
 */
void CAstronClientRepository::
remove_interest(uint16_t interest) {
  remove_interest(interest, nullptr);
}

/**
 *
 */
void CAstronClientRepository::
remove_interest(uint16_t interest, std::function<void()> done) {
  uint32_t context;
  {
    std::lock_guard<std::mutex> guard(_lock);
    _open_interests.erase(std::remove(_open_interests.begin(), _open_interests.end(), interest),
                          _open_interests.end());
    context = _next_context++;
    _pending_interests[context] = std::move(done);
  }
  Datagram datagram = client_datagram(AP::CLIENT_REMOVE_INTEREST);
  datagram.add_uint32(context);
  datagram.add_uint16(interest);
  send(datagram);
}

/**
 *
 */
size_t CAstronClientRepository::
get_num_interests() const {
  std::lock_guard<std::mutex> guard(_lock);
  return _open_interests.size();
}

/**
 * The owner's view of an object this client owns.
 */
PT(CDistributedObject) CAstronClientRepository::
find_owned(DOID_TYPE do_id) const {
  return _owned.find(do_id);
}

/**
 *
 */
void CAstronClientRepository::
add_global_object(CDistributedObject *object, int dclass_number, DOID_TYPE do_id) {
  describe(object, dclass_number, do_id, 0, 0);
  _objects.insert(object);
  PT(CDistributedObject) keep = object;
  post_to_object(object, [this, keep] { mark_generated(keep); });
}

/**
 *
 */
std::map<uint16_t, CAstronClientRepository::ServerInterest> CAstronClientRepository::
get_server_interests() const {
  std::lock_guard<std::mutex> guard(_lock);
  return _server_interests;
}

/**
 *
 */
void CAstronClientRepository::
set_hello_callback(std::function<void()> callback) {
  _hello_callback = std::move(callback);
}

/**
 *
 */
void CAstronClientRepository::
set_eject_callback(std::function<void(uint16_t, const std::string &)> callback) {
  _eject_callback = std::move(callback);
}

/**
 *
 */
void CAstronClientRepository::
set_object_entered_callback(std::function<void(CDistributedObject *)> callback) {
  _object_entered_callback = std::move(callback);
}

/**
 *
 */
void CAstronClientRepository::
set_object_left_callback(std::function<void(DOID_TYPE)> callback) {
  _object_left_callback = std::move(callback);
}

/**
 *
 */
void CAstronClientRepository::
send_field(CDistributedObject *object, int field) {
  Datagram datagram = client_datagram(AP::CLIENT_OBJECT_SET_FIELD);
  datagram.add_uint32(object->get_do_id());
  datagram.add_uint16((uint16_t)field);
  std::string value = pack_field(object, field);
  datagram.append_data(value.data(), value.size());
  send(datagram);
}

/**
 * A client can only send to the client agent.
 */
void CAstronClientRepository::
send_field_to(CDistributedObject *object, CHANNEL_TYPE, int field) {
  distributed_cat.error()
    << "A client cannot send a field to a channel; sending it to the client agent.\n";
  send_field(object, field);
}

/**
 *
 */
uint64_t CAstronClientRepository::
get_dispatch_key(uint16_t type, CheckedDatagramIterator &iter) const {
  switch (type) {
  case AP::CLIENT_ENTER_OBJECT_REQUIRED:
  case AP::CLIENT_ENTER_OBJECT_REQUIRED_OTHER:
  case AP::CLIENT_ENTER_OBJECT_REQUIRED_OWNER:
  case AP::CLIENT_ENTER_OBJECT_REQUIRED_OTHER_OWNER:
    {
      DOID_TYPE do_id = iter.get_doid();
      DOID_TYPE parent = iter.get_doid();
      ZONEID_TYPE zone = iter.get_zone();
      return get_key_for(do_id, parent, zone);
    }

  case AP::CLIENT_OBJECT_SET_FIELD:
  case AP::CLIENT_OBJECT_SET_FIELDS:
  case AP::CLIENT_OBJECT_LOCATION:
  case AP::CLIENT_OBJECT_LEAVING:
  case AP::CLIENT_OBJECT_LEAVING_OWNER:
    {
      DOID_TYPE do_id = iter.get_doid();
      PT(CDistributedObject) object = _objects.find(do_id);
      if (object == nullptr) {
        object = _owned.find(do_id);
      }
      return object != nullptr ? get_object_key(object) : (uint64_t)do_id;
    }

  default:
    return 0;
  }
}

/**
 * Reads one value (or a count and several), then applies them to both the
 * visible and the owner view of the object, if there are both.
 */
void CAstronClientRepository::
apply_fields(DOID_TYPE do_id, CheckedDatagramIterator &iter, bool several) {
  PT(CDistributedObject) object = _objects.find(do_id);
  PT(CDistributedObject) owned = _owned.find(do_id);
  if (object == nullptr && owned == nullptr) {
    // An update can race an object leaving; dropping it is harmless.
    iter.skip_bytes(iter.get_remaining_size());
    return;
  }
  const CDistributedObject *target = object != nullptr ? object.p() : owned.p();
  pvector<FieldUpdate> updates;
  if (several) {
    read_updates(target, iter, updates);
  } else {
    uint16_t field = iter.get_uint16();
    FieldUpdate update;
    if (read_update(target, field, iter, update)) {
      updates.push_back(update);
    }
  }
  if (!iter.is_valid()) {
    return;
  }
  for (const FieldUpdate &update : updates) {
    if (object != nullptr) {
      apply_update(object, update);
    }
    if (owned != nullptr) {
      apply_update(owned, update);
    }
  }
}

/**
 *
 */
void CAstronClientRepository::
interest_done(uint32_t context) {
  std::function<void()> done;
  {
    std::lock_guard<std::mutex> guard(_lock);
    auto it = _pending_interests.find(context);
    if (it == _pending_interests.end()) {
      return;
    }
    done = std::move(it->second);
    _pending_interests.erase(it);
  }
  if (done) {
    done();
  }
}

/**
 *
 */
void CAstronClientRepository::
handle_message(uint16_t type, CheckedDatagramIterator &iter, CHANNEL_TYPE) {
  switch (type) {
  case AP::CLIENT_HELLO_RESP:
    _hello_accepted = true;
    if (_hello_callback) {
      _hello_callback();
    }
    break;

  case AP::CLIENT_EJECT:
    {
      uint16_t code = iter.get_uint16();
      std::string reason = iter.get_string();
      if (!iter.is_valid()) {
        break;
      }
      {
        std::lock_guard<std::mutex> guard(_lock);
        _eject_reason = reason;
      }
      _eject_code = code;
      if (_eject_callback) {
        _eject_callback(code, reason);
      }
    }
    break;

  case AP::CLIENT_ENTER_OBJECT_REQUIRED:
  case AP::CLIENT_ENTER_OBJECT_REQUIRED_OTHER:
  case AP::CLIENT_ENTER_OBJECT_REQUIRED_OWNER:
  case AP::CLIENT_ENTER_OBJECT_REQUIRED_OTHER_OWNER:
    {
      bool owner = (type == AP::CLIENT_ENTER_OBJECT_REQUIRED_OWNER ||
                    type == AP::CLIENT_ENTER_OBJECT_REQUIRED_OTHER_OWNER);
      bool other = (type == AP::CLIENT_ENTER_OBJECT_REQUIRED_OTHER ||
                    type == AP::CLIENT_ENTER_OBJECT_REQUIRED_OTHER_OWNER);
      bool is_new = false;
      PT(CDistributedObject) object =
        enter_object(iter, other, owner ? _owned : _objects, owner ? A_owner : A_client, is_new);
      if (is_new && _object_entered_callback) {
        _object_entered_callback(object);
      }
      iter.skip_bytes(iter.get_remaining_size());
    }
    break;

  case AP::CLIENT_OBJECT_SET_FIELD:
  case AP::CLIENT_OBJECT_SET_FIELDS:
    {
      DOID_TYPE do_id = iter.get_doid();
      apply_fields(do_id, iter, type == AP::CLIENT_OBJECT_SET_FIELDS);
    }
    break;

  case AP::CLIENT_OBJECT_LOCATION:
    {
      DOID_TYPE do_id = iter.get_doid();
      DOID_TYPE parent = iter.get_doid();
      ZONEID_TYPE zone = iter.get_zone();
      if (!iter.is_valid()) {
        break;
      }
      if (PT(CDistributedObject) object = _objects.find(do_id)) {
        move_object(object, parent, zone);
      }
      if (PT(CDistributedObject) owned = _owned.find(do_id)) {
        move_object(owned, parent, zone);
      }
    }
    break;

  case AP::CLIENT_OBJECT_LEAVING:
    {
      DOID_TYPE do_id = iter.get_doid();
      if (iter.is_valid() && remove_object(_objects, do_id) != nullptr && _object_left_callback) {
        _object_left_callback(do_id);
      }
    }
    break;

  case AP::CLIENT_OBJECT_LEAVING_OWNER:
    {
      DOID_TYPE do_id = iter.get_doid();
      if (iter.is_valid()) {
        remove_object(_owned, do_id);
      }
    }
    break;

  case AP::CLIENT_DONE_INTEREST_RESP:
    {
      uint32_t context = iter.get_uint32();
      iter.get_uint16();
      if (iter.is_valid()) {
        interest_done(context);
      }
    }
    break;

  // The server opened or closed an interest for us (CLIENTAGENT_ADD_INTEREST
  // and friends); the objects follow as usual.
  case AP::CLIENT_ADD_INTEREST:
    {
      iter.get_uint32();
      uint16_t interest = iter.get_uint16();
      ServerInterest added;
      added.parent = iter.get_doid();
      added.zones.push_back(iter.get_zone());
      if (iter.is_valid()) {
        std::lock_guard<std::mutex> guard(_lock);
        _server_interests[interest] = std::move(added);
      }
    }
    break;

  case AP::CLIENT_ADD_INTEREST_MULTIPLE:
    {
      iter.get_uint32();
      uint16_t interest = iter.get_uint16();
      ServerInterest added;
      added.parent = iter.get_doid();
      uint16_t count = iter.get_uint16();
      for (uint16_t i = 0; i < count && iter.is_valid(); ++i) {
        added.zones.push_back(iter.get_zone());
      }
      if (iter.is_valid()) {
        std::lock_guard<std::mutex> guard(_lock);
        _server_interests[interest] = std::move(added);
      }
    }
    break;

  case AP::CLIENT_REMOVE_INTEREST:
    {
      iter.get_uint32();
      uint16_t interest = iter.get_uint16();
      if (iter.is_valid()) {
        std::lock_guard<std::mutex> guard(_lock);
        _server_interests.erase(interest);
      }
    }
    break;

  case AP::CLIENT_HEARTBEAT:
    // A resumable client agent appends the session's resume token.
    if (iter.get_remaining_size() != 0) {
      uint64_t token = iter.get_uint64();
      if (iter.is_valid()) {
        _resume_token = token;
      }
    }
    break;

  default:
    handle_unknown_message(type, iter);
    break;
  }
}

/**
 * A message type a client does not expect; the datagram counts as
 * malformed.  Override it for a cluster's own messages.
 */
void CAstronClientRepository::
handle_unknown_message(uint16_t type, CheckedDatagramIterator &iter) {
  iter.set_invalid();
}
