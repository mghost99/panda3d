/**
 * PANDA 3D SOFTWARE
 * Copyright (c) Carnegie Mellon University.  All rights reserved.
 *
 * All use of this software is subject to the terms of the revised BSD
 * license.  You should have received a copy of this license along
 * with this source code in a file named "LICENSE."
 *
 * @file cAstronInternalRepository.cxx
 * @author mghost99
 * @date 2026-12-15
 */

#include "cAstronInternalRepository.h"
#include "astronWorkerPool.h"
#include "config_distributed.h"

#include "dcClass.h"
#include "dcField.h"
#include "dcPacker.h"

typedef AstronProtocol AP;

namespace {
  // The sender of the message being handled on this thread.
  thread_local CHANNEL_TYPE current_sender = 0;

  void add_datagram_blob(Datagram &datagram, const Datagram &inner) {
    datagram.add_uint16((uint16_t)inner.get_length());
    datagram.append_data(inner.get_data(), inner.get_length());
  }

  void add_values(Datagram &datagram, const pvector<CAstronRepository::FieldValue> &values) {
    datagram.add_uint16((uint16_t)values.size());
    for (const CAstronRepository::FieldValue &value : values) {
      datagram.add_uint16((uint16_t)value.field);
      datagram.append_data(value.bytes.data(), value.bytes.size());
    }
  }
}

/**
 * A repository without generated classes, for routing and client agent
 * control (from Python, for instance).
 */
CAstronInternalRepository::
CAstronInternalRepository(const Filename &dc_file, CHANNEL_TYPE our_channel,
                          CHANNEL_TYPE stateserver_channel) :
  CAstronInternalRepository(dc_file, nullptr, our_channel, stateserver_channel)
{
}

/**
 *
 */
CAstronInternalRepository::
CAstronInternalRepository(const Filename &dc_file, const DCBinding *binding,
                          CHANNEL_TYPE our_channel, CHANNEL_TYPE stateserver_channel) :
  CAstronRepository(dc_file, binding, F_internal),
  _our_channel(our_channel),
  _stateserver_channel(stateserver_channel)
{
}

/**
 *
 */
CAstronInternalRepository::
CAstronInternalRepository(const pvector<Filename> &dc_files, const DCBinding *binding,
                          CHANNEL_TYPE our_channel, CHANNEL_TYPE stateserver_channel) :
  CAstronRepository(dc_files, binding, F_internal),
  _our_channel(our_channel),
  _stateserver_channel(stateserver_channel)
{
}

/**
 *
 */
CAstronInternalRepository::
~CAstronInternalRepository() {
  // Stop the workers while this class can still handle what they run.
  disconnect();
}

/**
 * The name the message director shows for this connection in its log.
 */
void CAstronInternalRepository::
set_connection_name(const std::string &name) {
  _connection_name = name;
}

/**
 * The doIds allocate_do_id() hands out.
 */
void CAstronInternalRepository::
set_do_id_range(DOID_TYPE min_id, DOID_TYPE max_id) {
  std::lock_guard<std::mutex> guard(_id_lock);
  _next_do_id = min_id;
  _max_do_id = max_id;
}

/**
 * The control channel of the database server the db_ functions use.
 */
void CAstronInternalRepository::
set_database_channel(CHANNEL_TYPE channel) {
  _database_channel = channel;
}

/**
 * The sender of the message being handled: a client's channel for a field a
 * client sent.  Only meaningful inside a handler.
 */
CHANNEL_TYPE CAstronInternalRepository::
get_msg_sender() const {
  return current_sender;
}

/**
 *
 */
DOID_TYPE CAstronInternalRepository::
get_avatar_id_from_sender() const {
  return AP::get_avatar_id(current_sender);
}

/**
 *
 */
DOID_TYPE CAstronInternalRepository::
get_account_id_from_sender() const {
  return AP::get_account_id(current_sender);
}

/**
 * Connects to the message director, names the connection, subscribes our
 * channel and leaves a post-remove that deletes this process's objects if it
 * drops.
 */
bool CAstronInternalRepository::
connect(const std::string &host, int port) {
  if (!CAstronRepository::connect(host, port)) {
    return false;
  }
  Datagram named = make_control_datagram(AP::CONTROL_SET_CON_NAME);
  named.add_string(_connection_name);
  send(named);
  register_for_channel(_our_channel);

  Datagram cleanup = make_datagram(_stateserver_channel, AP::STATESERVER_DELETE_AI_OBJECTS);
  cleanup.add_uint64(_our_channel);
  add_post_remove(cleanup);
  return true;
}

/**
 *
 */
Datagram CAstronInternalRepository::
make_datagram(CHANNEL_TYPE to, CHANNEL_TYPE from, uint16_t type) {
  Datagram datagram;
  datagram.add_uint8(1);
  datagram.add_uint64(to);
  datagram.add_uint64(from);
  datagram.add_uint16(type);
  return datagram;
}

/**
 * A datagram to one channel, from ours, ready for its arguments.
 */
Datagram CAstronInternalRepository::
make_datagram(CHANNEL_TYPE to, uint16_t type) const {
  return make_datagram(to, _our_channel, type);
}

/**
 * A message to the message director itself.  CONTROL_ messages have no
 * sender: one recipient (the control channel), then the type.
 */
Datagram CAstronInternalRepository::
make_control_datagram(uint16_t type) {
  Datagram datagram;
  datagram.add_uint8(1);
  datagram.add_uint64(AP::control_channel);
  datagram.add_uint16(type);
  return datagram;
}

/**
 *
 */
void CAstronInternalRepository::
register_for_channel(CHANNEL_TYPE channel) {
  Datagram datagram = make_control_datagram(AP::CONTROL_ADD_CHANNEL);
  datagram.add_uint64(channel);
  send(datagram);
}

/**
 *
 */
void CAstronInternalRepository::
unregister_for_channel(CHANNEL_TYPE channel) {
  Datagram datagram = make_control_datagram(AP::CONTROL_REMOVE_CHANNEL);
  datagram.add_uint64(channel);
  send(datagram);
}

/**
 * Hears about every object entering a location, as an AI with an interest
 * in a zone does.
 */
void CAstronInternalRepository::
register_for_location_channel(DOID_TYPE parent, ZONEID_TYPE zone) {
  register_for_channel(AP::get_location_channel(parent, zone));
}

/**
 * A datagram the message director sends for us if this connection drops.
 */
void CAstronInternalRepository::
add_post_remove(const Datagram &message) {
  Datagram datagram = make_control_datagram(AP::CONTROL_ADD_POST_REMOVE);
  datagram.add_uint64(_our_channel);
  add_datagram_blob(datagram, message);
  send(datagram);
}

/**
 *
 */
void CAstronInternalRepository::
clear_post_removes() {
  Datagram datagram = make_control_datagram(AP::CONTROL_CLEAR_POST_REMOVES);
  datagram.add_uint64(_our_channel);
  send(datagram);
}

/**
 * The next doId of the range given to set_do_id_range(), or 0 when it has
 * run out.  Safe from any thread.
 */
DOID_TYPE CAstronInternalRepository::
allocate_do_id() {
  std::lock_guard<std::mutex> guard(_id_lock);
  if (_next_do_id == 0 || _next_do_id > _max_do_id) {
    distributed_cat.error() << "Out of doIds.\n";
    return 0;
  }
  return _next_do_id++;
}

/**
 *
 */
void CAstronInternalRepository::
generate_with_required(CDistributedObject *object, int dclass_number, DOID_TYPE parent,
                       ZONEID_TYPE zone, DOID_TYPE do_id, const pvector<int> &other_fields) {
  if (do_id == 0) {
    do_id = allocate_do_id();
    nassertv(do_id != 0);
  }
  describe(object, dclass_number, do_id, parent, zone);
  if (!_objects.insert(object)) {
    distributed_cat.error() << "doId " << do_id << " is already in use here.\n";
    return;
  }

  bool with_other = !other_fields.empty();
  Datagram create = make_datagram(_stateserver_channel, with_other
    ? AP::STATESERVER_CREATE_OBJECT_WITH_REQUIRED_OTHER
    : AP::STATESERVER_CREATE_OBJECT_WITH_REQUIRED);
  create.add_uint32(do_id);
  create.add_uint32(parent);
  create.add_uint32(zone);
  create.add_uint16((uint16_t)dclass_number);
  std::string required = pack_required(object);
  create.append_data(required.data(), required.size());
  if (with_other) {
    std::string other = pack_fields(object, other_fields);
    create.append_data(other.data(), other.size());
  }
  send(create);

  Datagram set_ai = make_datagram(do_id, AP::STATESERVER_OBJECT_SET_AI);
  set_ai.add_uint64(_our_channel);
  send(set_ai);

  // Announce it on its own worker, after anything already queued for it.
  PT(CDistributedObject) keep = object;
  post_to_object(object, [this, keep] { mark_generated(keep); });
}

/**
 *
 */
void CAstronInternalRepository::
add_global_object(CDistributedObject *object, int dclass_number, DOID_TYPE do_id) {
  describe(object, dclass_number, do_id, 0, 0);
  _objects.insert(object);
  register_for_channel(do_id);
  PT(CDistributedObject) keep = object;
  post_to_object(object, [this, keep] { mark_generated(keep); });
}

/**
 *
 */
void CAstronInternalRepository::
request_delete(DOID_TYPE do_id) {
  Datagram datagram = make_datagram(do_id, AP::STATESERVER_OBJECT_DELETE_RAM);
  datagram.add_uint32(do_id);
  send(datagram);
}

/**
 *
 */
void CAstronInternalRepository::
set_location(DOID_TYPE do_id, DOID_TYPE parent, ZONEID_TYPE zone) {
  Datagram datagram = make_datagram(do_id, AP::STATESERVER_OBJECT_SET_LOCATION);
  datagram.add_uint32(parent);
  datagram.add_uint32(zone);
  send(datagram);
}

/**
 *
 */
void CAstronInternalRepository::
set_ai(DOID_TYPE do_id, CHANNEL_TYPE ai_channel) {
  Datagram datagram = make_datagram(do_id, AP::STATESERVER_OBJECT_SET_AI);
  datagram.add_uint64(ai_channel);
  send(datagram);
}

/**
 *
 */
void CAstronInternalRepository::
set_owner(DOID_TYPE do_id, CHANNEL_TYPE owner) {
  Datagram datagram = make_datagram(do_id, AP::STATESERVER_OBJECT_SET_OWNER);
  datagram.add_uint64(owner);
  send(datagram);
}

/**
 *
 */
void CAstronInternalRepository::
client_set_state(CHANNEL_TYPE client, AstronProtocol::ClientState state) {
  Datagram datagram = make_datagram(client, AP::CLIENTAGENT_SET_STATE);
  datagram.add_uint16((uint16_t)state);
  send(datagram);
}

/**
 *
 */
void CAstronInternalRepository::
client_set_id(CHANNEL_TYPE client, CHANNEL_TYPE id) {
  Datagram datagram = make_datagram(client, AP::CLIENTAGENT_SET_CLIENT_ID);
  datagram.add_uint64(id);
  send(datagram);
}

/**
 * Passes a client-protocol datagram straight down to the client.
 */
void CAstronInternalRepository::
client_send_datagram(CHANNEL_TYPE client, const Datagram &inner) {
  Datagram datagram = make_datagram(client, AP::CLIENTAGENT_SEND_DATAGRAM);
  add_datagram_blob(datagram, inner);
  send(datagram);
}

/**
 *
 */
void CAstronInternalRepository::
client_eject(CHANNEL_TYPE client, uint16_t code, const std::string &reason) {
  Datagram datagram = make_datagram(client, AP::CLIENTAGENT_EJECT);
  datagram.add_uint16(code);
  datagram.add_string(reason);
  send(datagram);
}

/**
 *
 */
void CAstronInternalRepository::
client_drop(CHANNEL_TYPE client) {
  send(make_datagram(client, AP::CLIENTAGENT_DROP));
}

/**
 *
 */
void CAstronInternalRepository::
client_open_channel(CHANNEL_TYPE client, CHANNEL_TYPE channel) {
  Datagram datagram = make_datagram(client, AP::CLIENTAGENT_OPEN_CHANNEL);
  datagram.add_uint64(channel);
  send(datagram);
}

/**
 *
 */
void CAstronInternalRepository::
client_close_channel(CHANNEL_TYPE client, CHANNEL_TYPE channel) {
  Datagram datagram = make_datagram(client, AP::CLIENTAGENT_CLOSE_CHANNEL);
  datagram.add_uint64(channel);
  send(datagram);
}

/**
 *
 */
void CAstronInternalRepository::
client_add_post_remove(CHANNEL_TYPE client, const Datagram &message) {
  Datagram datagram = make_datagram(client, AP::CLIENTAGENT_ADD_POST_REMOVE);
  add_datagram_blob(datagram, message);
  send(datagram);
}

/**
 *
 */
void CAstronInternalRepository::
client_clear_post_removes(CHANNEL_TYPE client) {
  send(make_datagram(client, AP::CLIENTAGENT_CLEAR_POST_REMOVES));
}

/**
 *
 */
void CAstronInternalRepository::
client_declare_object(CHANNEL_TYPE client, DOID_TYPE do_id, uint16_t dclass) {
  Datagram datagram = make_datagram(client, AP::CLIENTAGENT_DECLARE_OBJECT);
  datagram.add_uint32(do_id);
  datagram.add_uint16(dclass);
  send(datagram);
}

/**
 *
 */
void CAstronInternalRepository::
client_undeclare_object(CHANNEL_TYPE client, DOID_TYPE do_id) {
  Datagram datagram = make_datagram(client, AP::CLIENTAGENT_UNDECLARE_OBJECT);
  datagram.add_uint32(do_id);
  send(datagram);
}

/**
 *
 */
void CAstronInternalRepository::
client_add_session_object(CHANNEL_TYPE client, DOID_TYPE do_id) {
  Datagram datagram = make_datagram(client, AP::CLIENTAGENT_ADD_SESSION_OBJECT);
  datagram.add_uint32(do_id);
  send(datagram);
}

/**
 *
 */
void CAstronInternalRepository::
client_remove_session_object(CHANNEL_TYPE client, DOID_TYPE do_id) {
  Datagram datagram = make_datagram(client, AP::CLIENTAGENT_REMOVE_SESSION_OBJECT);
  datagram.add_uint32(do_id);
  send(datagram);
}

/**
 * Opens an interest for the client, as if it had asked for it.
 */
void CAstronInternalRepository::
client_add_interest(CHANNEL_TYPE client, uint16_t interest, DOID_TYPE parent, ZONEID_TYPE zone) {
  Datagram datagram = make_datagram(client, AP::CLIENTAGENT_ADD_INTEREST);
  datagram.add_uint16(interest);
  datagram.add_uint32(parent);
  datagram.add_uint32(zone);
  send(datagram);
}

/**
 *
 */
void CAstronInternalRepository::
client_add_interest_multiple(CHANNEL_TYPE client, uint16_t interest, DOID_TYPE parent,
                             const pvector<ZONEID_TYPE> &zones) {
  Datagram datagram = make_datagram(client, AP::CLIENTAGENT_ADD_INTEREST_MULTIPLE);
  datagram.add_uint16(interest);
  datagram.add_uint32(parent);
  datagram.add_uint16((uint16_t)zones.size());
  for (ZONEID_TYPE zone : zones) {
    datagram.add_uint32(zone);
  }
  send(datagram);
}

/**
 *
 */
void CAstronInternalRepository::
client_remove_interest(CHANNEL_TYPE client, uint16_t interest) {
  Datagram datagram = make_datagram(client, AP::CLIENTAGENT_REMOVE_INTEREST);
  datagram.add_uint16(interest);
  send(datagram);
}

/**
 * Where the client's eyes are in a spatial zone, on a client agent with
 * spatial zones turned on: the object it sees from (0 to see nothing) and
 * the distances.  A stock Astron does not know this message.
 */
void CAstronInternalRepository::
client_set_spatial_view(CHANNEL_TYPE client, DOID_TYPE view_object,
                        uint32_t view_distance, uint32_t enemy_distance) {
  Datagram datagram = make_datagram(client, AP::CLIENTAGENT_SET_SPATIAL_VIEW);
  datagram.add_uint32(view_object);
  datagram.add_uint32(view_distance);
  datagram.add_uint32(enemy_distance);
  send(datagram);
}

/**
 *
 */
uint32_t CAstronInternalRepository::
next_context() {
  return _next_context++;
}

/**
 * The strand of the code making a request, so its answer comes back there.
 */
uint64_t CAstronInternalRepository::
current_key() const {
  return AstronWorkerPool::get_current_key();
}

/**
 *
 */
void CAstronInternalRepository::
db_create(uint16_t dclass, const pvector<FieldValue> &values, std::function<void(DOID_TYPE)> callback) {
  uint32_t context = next_context();
  {
    std::lock_guard<std::mutex> guard(_pending_lock);
    _pending_creates[context] = {current_key(), std::move(callback)};
  }
  Datagram datagram = make_datagram(_database_channel, AP::DBSERVER_CREATE_OBJECT);
  datagram.add_uint32(context);
  datagram.add_uint16(dclass);
  add_values(datagram, values);
  send(datagram);
}

/**
 *
 */
void CAstronInternalRepository::
db_get_all(DOID_TYPE do_id, std::function<void(const StoredObject &)> callback) {
  uint32_t context = next_context();
  {
    std::lock_guard<std::mutex> guard(_pending_lock);
    _pending_queries[context] = {current_key(), std::move(callback)};
  }
  Datagram datagram = make_datagram(_database_channel, AP::DBSERVER_OBJECT_GET_ALL);
  datagram.add_uint32(context);
  datagram.add_uint32(do_id);
  send(datagram);
}

/**
 *
 */
void CAstronInternalRepository::
db_get_fields(DOID_TYPE do_id, const pvector<int> &fields,
              std::function<void(const StoredObject &)> callback) {
  uint32_t context = next_context();
  {
    std::lock_guard<std::mutex> guard(_pending_lock);
    _pending_queries[context] = {current_key(), std::move(callback)};
  }
  Datagram datagram = make_datagram(_database_channel, AP::DBSERVER_OBJECT_GET_FIELDS);
  datagram.add_uint32(context);
  datagram.add_uint32(do_id);
  datagram.add_uint16((uint16_t)fields.size());
  for (int field : fields) {
    datagram.add_uint16((uint16_t)field);
  }
  send(datagram);
}

/**
 *
 */
void CAstronInternalRepository::
db_set_fields(DOID_TYPE do_id, const pvector<FieldValue> &values) {
  Datagram datagram = make_datagram(_database_channel, AP::DBSERVER_OBJECT_SET_FIELDS);
  datagram.add_uint32(do_id);
  add_values(datagram, values);
  send(datagram);
}

/**
 * The same with the fields already packed: uint16 count, then
 * [uint16 field, value] for each.
 */
void CAstronInternalRepository::
db_set_fields(DOID_TYPE do_id, const Datagram &packed_fields) {
  Datagram datagram = make_datagram(_database_channel, AP::DBSERVER_OBJECT_SET_FIELDS);
  datagram.add_uint32(do_id);
  datagram.append_data(packed_fields.get_data(), packed_fields.get_length());
  send(datagram);
}

/**
 *
 */
void CAstronInternalRepository::
db_delete(DOID_TYPE do_id) {
  Datagram datagram = make_datagram(_database_channel, AP::DBSERVER_OBJECT_DELETE);
  datagram.add_uint32(do_id);
  send(datagram);
}

/**
 * Loads a stored object into the state server at a location.
 */
void CAstronInternalRepository::
dbss_activate(DOID_TYPE do_id, DOID_TYPE parent, ZONEID_TYPE zone) {
  Datagram datagram = make_datagram(do_id, AP::DBSS_OBJECT_ACTIVATE_WITH_DEFAULTS);
  datagram.add_uint32(do_id);
  datagram.add_uint32(parent);
  datagram.add_uint32(zone);
  send(datagram);
}

/**
 * The same, overriding some of the stored values for this activation.
 */
void CAstronInternalRepository::
dbss_activate(DOID_TYPE do_id, DOID_TYPE parent, ZONEID_TYPE zone, uint16_t dclass,
              const pvector<FieldValue> &values) {
  Datagram datagram = make_datagram(do_id, AP::DBSS_OBJECT_ACTIVATE_WITH_DEFAULTS_OTHER);
  datagram.add_uint32(do_id);
  datagram.add_uint32(parent);
  datagram.add_uint32(zone);
  datagram.add_uint16(dclass);
  add_values(datagram, values);
  send(datagram);
}

/**
 *
 */
void CAstronInternalRepository::
dbss_get_activated(DOID_TYPE do_id, std::function<void(bool)> callback) {
  uint32_t context = next_context();
  {
    std::lock_guard<std::mutex> guard(_pending_lock);
    _pending_activations[context] = {current_key(), std::move(callback)};
  }
  Datagram datagram = make_datagram(do_id, AP::DBSS_OBJECT_GET_ACTIVATED);
  datagram.add_uint32(context);
  datagram.add_uint32(do_id);
  send(datagram);
}

/**
 *
 */
void CAstronInternalRepository::
dbss_delete_disk(DOID_TYPE do_id) {
  Datagram datagram = make_datagram(do_id, AP::DBSS_OBJECT_DELETE_DISK);
  datagram.add_uint32(do_id);
  send(datagram);
}

/**
 *
 */
void CAstronInternalRepository::
set_object_entered_callback(std::function<void(CDistributedObject *)> callback) {
  _object_entered_callback = std::move(callback);
}

/**
 *
 */
void CAstronInternalRepository::
set_object_left_callback(std::function<void(DOID_TYPE)> callback) {
  _object_left_callback = std::move(callback);
}

/**
 * Sends a field to the object's channel; the state server passes it on to
 * whoever should see it.
 */
void CAstronInternalRepository::
send_field(CDistributedObject *object, int field) {
  Datagram datagram = make_datagram(object->get_do_id(), AP::STATESERVER_OBJECT_SET_FIELD);
  datagram.add_uint32(object->get_do_id());
  datagram.add_uint16((uint16_t)field);
  std::string value = pack_field(object, field);
  datagram.append_data(value.data(), value.size());
  send(datagram);
}

/**
 * Sends a field to one client.  It goes through CLIENTAGENT_SEND_DATAGRAM,
 * so the client gets it even for an object it has no interest in (an
 * UberDOG answering a request, typically).
 */
void CAstronInternalRepository::
send_field_to(CDistributedObject *object, CHANNEL_TYPE channel, int field) {
  Datagram inner;
  inner.add_uint16(AP::CLIENT_OBJECT_SET_FIELD);
  inner.add_uint32(object->get_do_id());
  inner.add_uint16((uint16_t)field);
  std::string value = pack_field(object, field);
  inner.append_data(value.data(), value.size());
  client_send_datagram(channel, inner);
}

/**
 *
 */
uint64_t CAstronInternalRepository::
get_dispatch_key(uint16_t type, CheckedDatagramIterator &iter) const {
  switch (type) {
  case AP::STATESERVER_OBJECT_ENTER_AI_WITH_REQUIRED:
  case AP::STATESERVER_OBJECT_ENTER_AI_WITH_REQUIRED_OTHER:
  case AP::STATESERVER_OBJECT_ENTER_LOCATION_WITH_REQUIRED:
  case AP::STATESERVER_OBJECT_ENTER_LOCATION_WITH_REQUIRED_OTHER:
    {
      DOID_TYPE do_id = iter.get_doid();
      DOID_TYPE parent = iter.get_doid();
      ZONEID_TYPE zone = iter.get_zone();
      return get_key_for(do_id, parent, zone);
    }

  case AP::STATESERVER_OBJECT_SET_FIELD:
  case AP::STATESERVER_OBJECT_SET_FIELDS:
  case AP::STATESERVER_OBJECT_DELETE_RAM:
  case AP::STATESERVER_OBJECT_CHANGING_LOCATION:
  case AP::STATESERVER_OBJECT_CHANGING_AI:
  case AP::STATESERVER_OBJECT_CHANGING_OWNER:
    {
      DOID_TYPE do_id = iter.get_doid();
      PT(CDistributedObject) object = _objects.find(do_id);
      return object != nullptr ? get_object_key(object) : (uint64_t)do_id;
    }

  default:
    return 0;
  }
}

/**
 *
 */
void CAstronInternalRepository::
apply_fields(DOID_TYPE do_id, CheckedDatagramIterator &iter, bool several) {
  PT(CDistributedObject) object = _objects.find(do_id);
  if (object == nullptr) {
    // An update can race an object leaving; dropping it is harmless.
    iter.skip_bytes(iter.get_remaining_size());
    return;
  }
  pvector<FieldUpdate> updates;
  if (several) {
    read_updates(object, iter, updates);
  } else {
    uint16_t field = iter.get_uint16();
    FieldUpdate update;
    if (read_update(object, field, iter, update)) {
      updates.push_back(update);
    }
  }
  if (!iter.is_valid()) {
    return;
  }
  for (const FieldUpdate &update : updates) {
    apply_update(object, update);
  }
}

/**
 *
 */
void CAstronInternalRepository::
object_left(DOID_TYPE do_id) {
  if (remove_object(_objects, do_id) != nullptr && _object_left_callback) {
    _object_left_callback(do_id);
  }
}

/**
 * Reads [uint16 dclass,] uint16 count, then [uint16 field, value] * count,
 * measuring each value against its field.
 */
bool CAstronInternalRepository::
read_stored_fields(CheckedDatagramIterator &iter, StoredObject &stored, bool with_class) {
  const DCClass *dclass = nullptr;
  if (with_class) {
    stored.dclass = iter.get_uint16();
    if (!iter.is_valid() || stored.dclass >= get_dc_file().get_num_classes()) {
      iter.set_invalid();
      return false;
    }
    dclass = get_dc_file().get_class(stored.dclass);
  }
  uint16_t count = iter.get_uint16();
  for (uint16_t i = 0; i < count && iter.is_valid(); ++i) {
    uint16_t field_number = iter.get_uint16();
    const DCField *field = (dclass != nullptr)
      ? dclass->get_field_by_index(field_number)
      : get_dc_file().get_field_by_index(field_number);
    if (field == nullptr) {
      iter.set_invalid();
      return false;
    }
    const unsigned char *rest = iter.get_remaining_ptr();
    DCPacker packer;
    packer.set_unpack_data((const char *)rest, iter.get_remaining_size(), false);
    packer.begin_unpack(field);
    packer.unpack_skip();
    if (!packer.end_unpack()) {
      iter.set_invalid();
      return false;
    }
    size_t length = packer.get_num_unpacked_bytes();
    stored.values.push_back({(int)field_number, std::string((const char *)rest, length)});
    iter.skip_bytes(length);
  }
  return iter.is_valid();
}

/**
 * Runs the callback of a request on the strand it was made from.
 */
template<class Callback, class... Args>
void CAstronInternalRepository::
answer(std::map<uint32_t, Pending<Callback>> &pending, uint32_t context, Args &&...args) {
  Pending<Callback> request;
  {
    std::lock_guard<std::mutex> guard(_pending_lock);
    auto it = pending.find(context);
    if (it == pending.end()) {
      return;
    }
    request = std::move(it->second);
    pending.erase(it);
  }
  if (!request._callback) {
    return;
  }
  if (request._key == 0) {
    request._callback(args...);
  } else {
    auto callback = std::move(request._callback);
    post(request._key, [callback, args...] { callback(args...); });
  }
}

/**
 *
 */
void CAstronInternalRepository::
handle_message(uint16_t type, CheckedDatagramIterator &iter, CHANNEL_TYPE sender) {
  current_sender = sender;
  switch (type) {
  case AP::STATESERVER_OBJECT_SET_FIELD:
  case AP::STATESERVER_OBJECT_SET_FIELDS:
    {
      DOID_TYPE do_id = iter.get_doid();
      apply_fields(do_id, iter, type == AP::STATESERVER_OBJECT_SET_FIELDS);
    }
    break;

  case AP::STATESERVER_OBJECT_ENTER_AI_WITH_REQUIRED:
  case AP::STATESERVER_OBJECT_ENTER_AI_WITH_REQUIRED_OTHER:
  case AP::STATESERVER_OBJECT_ENTER_LOCATION_WITH_REQUIRED:
  case AP::STATESERVER_OBJECT_ENTER_LOCATION_WITH_REQUIRED_OTHER:
    {
      bool other = (type == AP::STATESERVER_OBJECT_ENTER_AI_WITH_REQUIRED_OTHER ||
                    type == AP::STATESERVER_OBJECT_ENTER_LOCATION_WITH_REQUIRED_OTHER);
      bool is_new = false;
      PT(CDistributedObject) object = enter_object(iter, other, _objects, A_server, is_new);
      if (is_new && _object_entered_callback) {
        _object_entered_callback(object);
      }
      // Whatever is left belongs to a class with no C++ class here.
      iter.skip_bytes(iter.get_remaining_size());
    }
    break;

  case AP::STATESERVER_OBJECT_CHANGING_LOCATION:
    {
      DOID_TYPE do_id = iter.get_doid();
      DOID_TYPE new_parent = iter.get_doid();
      ZONEID_TYPE new_zone = iter.get_zone();
      iter.get_doid();
      iter.get_zone();
      if (!iter.is_valid()) {
        break;
      }
      if (PT(CDistributedObject) object = _objects.find(do_id)) {
        move_object(object, new_parent, new_zone);
      }
    }
    break;

  case AP::STATESERVER_OBJECT_DELETE_RAM:
    {
      DOID_TYPE do_id = iter.get_doid();
      if (iter.is_valid()) {
        object_left(do_id);
      }
    }
    break;

  case AP::STATESERVER_OBJECT_CHANGING_AI:
    {
      DOID_TYPE do_id = iter.get_doid();
      CHANNEL_TYPE new_ai = iter.get_channel();
      iter.get_channel();
      if (iter.is_valid() && new_ai != _our_channel) {
        object_left(do_id);
      }
    }
    break;

  case AP::STATESERVER_OBJECT_CHANGING_OWNER:
    // The object stays here; nothing to do.
    iter.skip_bytes(iter.get_remaining_size());
    break;

  case AP::DBSERVER_CREATE_OBJECT_RESP:
    {
      uint32_t context = iter.get_uint32();
      DOID_TYPE do_id = iter.get_doid();
      if (iter.is_valid()) {
        answer(_pending_creates, context, do_id);
      }
    }
    break;

  case AP::DBSERVER_OBJECT_GET_ALL_RESP:
  case AP::DBSERVER_OBJECT_GET_FIELDS_RESP:
    {
      uint32_t context = iter.get_uint32();
      StoredObject stored;
      stored.found = iter.get_uint8() != 0;
      if (stored.found) {
        read_stored_fields(iter, stored, type == AP::DBSERVER_OBJECT_GET_ALL_RESP);
      }
      if (iter.is_valid()) {
        answer(_pending_queries, context, stored);
      }
    }
    break;

  case AP::DBSS_OBJECT_GET_ACTIVATED_RESP:
    {
      uint32_t context = iter.get_uint32();
      iter.get_doid();
      bool activated = iter.get_uint8() != 0;
      if (iter.is_valid()) {
        answer(_pending_activations, context, activated);
      }
    }
    break;

  default:
    handle_unknown_message(type, iter, sender);
    break;
  }
}

/**
 * Other notifications are not needed here; they are ignored.
 */
void CAstronInternalRepository::
handle_unknown_message(uint16_t type, CheckedDatagramIterator &iter, CHANNEL_TYPE) {
  if (distributed_cat.is_debug()) {
    distributed_cat.debug() << "Ignoring message type " << type << "\n";
  }
  iter.skip_bytes(iter.get_remaining_size());
}
