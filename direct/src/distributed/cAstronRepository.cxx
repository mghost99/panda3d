/**
 * PANDA 3D SOFTWARE
 * Copyright (c) Carnegie Mellon University.  All rights reserved.
 *
 * All use of this software is subject to the terms of the revised BSD
 * license.  You should have received a copy of this license along
 * with this source code in a file named "LICENSE."
 *
 * @file cAstronRepository.cxx
 * @author mghost99
 * @date 2026-12-15
 */

#include "cAstronRepository.h"
#include "astronWorkerPool.h"
#include "config_distributed.h"

#include "buffered_datagramconnection.h"
#include "dcClass.h"
#include "dcField.h"
#include "dcPacker.h"
#include "socket_address.h"

#include <algorithm>
#include <thread>

namespace {
  // Astron frames each datagram with a 16-bit length, as
  // Buffered_DatagramConnection does.  The buffers match the ones
  // CConnectionRepository::connect_native() uses.
  constexpr int read_buffer_size = 4096000;
  constexpr int write_buffer_size = 4096000;
  constexpr int write_flush_point = 1400;
}

/**
 * The socket, and the queue of datagrams waiting for the network thread.
 */
struct CAstronRepository::Connection {
  Buffered_DatagramConnection _socket {read_buffer_size, write_buffer_size, write_flush_point};
  // Taken by whoever touches _socket: the network thread when there is one,
  // otherwise the threads calling poll() and send().
  std::mutex _socket_lock;

  std::mutex _queue_lock;
  pvector<Datagram> _outgoing;

  std::thread _io_thread;
  std::atomic<bool> _stop_io {false};
};

/**
 * Reads the .dc file and binds the generated code to it.  binding may be
 * nullptr for a repository that only routes messages and has no generated
 * classes (from Python, for instance).
 */
CAstronRepository::
CAstronRepository(const Filename &dc_file, const DCBinding *binding, Framing framing) :
  _framing(framing),
  _connection(new Connection)
{
  pvector<Filename> files;
  files.push_back(dc_file);
  read_dc_files(files, binding);
}

/**
 * The same, reading several .dc files in order, as a Python repository's
 * readDCFile() does.
 */
CAstronRepository::
CAstronRepository(const pvector<Filename> &dc_files, const DCBinding *binding, Framing framing) :
  _framing(framing),
  _connection(new Connection)
{
  read_dc_files(dc_files, binding);
}

/**
 *
 */
CAstronRepository::
~CAstronRepository() {
  disconnect();
}

/**
 *
 */
void CAstronRepository::
read_dc_files(const pvector<Filename> &dc_files, const DCBinding *binding) {
  _num_threads = std::max(0, (int)astron_worker_threads);
  _ordering = (astron_ordering.get_value() == "zone") ? O_zone : O_object;
  for (const Filename &filename : dc_files) {
    Filename resolved = filename;
    if (!_dc_file.read(resolved)) {
      distributed_cat.error() << "Could not read " << filename << "\n";
      log_error("could not read " + filename.get_fullpath());
    }
  }
  _dc_hash = (uint32_t)_dc_file.get_hash();
  if (binding != nullptr) {
    if (binding->generated_hash != _dc_hash) {
      // Every field number would mean something else; refuse to bind.
      distributed_cat.error()
        << "The .dc files changed since the code was generated from them (hash "
        << _dc_hash << ", generated from " << binding->generated_hash
        << "); run dc-codegen again.\n";
      log_error("the .dc files do not match the generated code");
      return;
    }
    binding->bind(_dc_file);
  }
}

/**
 * Opens a connection to the message director (for an AI or UberDOG) or the
 * client agent (for a client).  With set_num_threads() called earlier, this
 * also starts the network and worker threads.
 */
bool CAstronRepository::
connect(const std::string &host, int port) {
  disconnect();
  Socket_Address address;
  if (!address.set_host(host, port)) {
    log_error("cannot resolve " + host);
    return false;
  }
  {
    std::lock_guard<std::mutex> guard(_connection->_socket_lock);
    _connection->_socket.ClearAddresses();
    _connection->_socket.AddAddress(address);
    if (!_connection->_socket.DoConnect()) {
      log_error("cannot connect to " + host + ":" + std::to_string(port));
      return false;
    }
  }
  _connected = true;
  if (_num_threads > 0) {
    start_threads();
  }
  return true;
}

/**
 * Closes the connection and stops the network thread.  Worker threads finish
 * what is queued first.
 */
void CAstronRepository::
disconnect() {
  stop_threads();
  if (_connected.exchange(false)) {
    std::lock_guard<std::mutex> guard(_connection->_socket_lock);
    _connection->_socket.Flush();
    _connection->_socket.Reset();
  }
}

/**
 *
 */
bool CAstronRepository::
is_connected() const {
  return _connected;
}

/**
 * Sends what is queued and handles every datagram that has arrived.  Call it
 * often from the main loop when there is no worker pool; with one, the
 * network thread does this and poll() does nothing.
 */
void CAstronRepository::
poll() {
  if (!_connected || _pool != nullptr) {
    return;
  }
  pvector<Datagram> received;
  bool lost = false;
  {
    std::lock_guard<std::mutex> guard(_connection->_socket_lock);
    _connection->_socket.Flush();
    while (true) {
      // A fresh datagram each time: the ones received share no buffer.
      Datagram datagram;
      if (!_connection->_socket.GetMessage(datagram)) {
        break;
      }
      received.push_back(std::move(datagram));
    }
    lost = !_connection->_socket.IsConnected();
  }
  for (const Datagram &datagram : received) {
    handle_datagram(datagram);
  }
  update();
  if (lost) {
    lost_connection();
  }
}

/**
 * Pushes buffered outgoing datagrams onto the socket now.
 */
void CAstronRepository::
flush() {
  if (!_connected || _pool != nullptr) {
    return;
  }
  std::lock_guard<std::mutex> guard(_connection->_socket_lock);
  _connection->_socket.Flush();
}

/**
 * Handles messages until stop() is called or the connection is lost.  For a
 * server process with nothing else to do on its main thread.
 */
void CAstronRepository::
run() {
  _running = true;
  while (_running && _connected) {
    if (_pool != nullptr) {
      std::this_thread::sleep_for(std::chrono::milliseconds(5));
    } else {
      poll();
      std::lock_guard<std::mutex> guard(_connection->_socket_lock);
      _connection->_socket.WaitForNetworkReadEvent((PN_stdfloat)astron_io_wait);
    }
  }
  _running = false;
}

/**
 * Makes run() return.  Safe from any thread, and from a handler.
 */
void CAstronRepository::
stop() {
  _running = false;
}

/**
 * Handles messages on num_threads worker threads, with a network thread for
 * the socket, from the next connect() on.  0 (the default, or the
 * astron-worker-threads config variable) runs everything on the thread that
 * calls poll().
 */
void CAstronRepository::
set_num_threads(int num_threads) {
  nassertv(!_connected);
  _num_threads = num_threads < 0 ? 0 : num_threads;
}

/**
 *
 */
int CAstronRepository::
get_num_threads() const {
  return _num_threads;
}

/**
 * How messages are ordered on the worker pool.  Set it before connecting.
 */
void CAstronRepository::
set_ordering(Ordering ordering) {
  nassertv(!_connected);
  _ordering = ordering;
}

/**
 *
 */
CAstronRepository::Ordering CAstronRepository::
get_ordering() const {
  return _ordering;
}

/**
 * Blocks until every message received so far has been handled, and every
 * datagram sent so far is on the socket.  Must not be called from a worker.
 */
void CAstronRepository::
wait_idle() {
  if (_pool != nullptr) {
    nassertv(!_pool->is_worker_thread());
    _pool->wait_idle();
    // Give the network thread a moment to take the queue.
    while (true) {
      {
        std::lock_guard<std::mutex> guard(_connection->_queue_lock);
        if (_connection->_outgoing.empty()) {
          break;
        }
      }
      std::this_thread::sleep_for(std::chrono::microseconds(200));
    }
  } else {
    flush();
  }
}

/**
 * Handles one complete datagram, as poll() does for each one received.  With
 * a worker pool, the datagram is queued on the strand of its object and true
 * is returned; otherwise it is handled now, and false is returned (and
 * nothing changed) if it was malformed.
 */
bool CAstronRepository::
handle_datagram(const Datagram &datagram) {
  if (_pool == nullptr) {
    size_t before = _num_malformed;
    dispatch(datagram);
    return _num_malformed == before;
  }

  CheckedDatagramIterator iter(datagram);
  if (_framing == F_internal) {
    uint8_t recipients = iter.get_uint8();
    iter.skip_bytes((size_t)recipients * sizeof(CHANNEL_TYPE));
    iter.get_channel();
  }
  uint16_t type = iter.get_uint16();
  uint64_t key = iter.is_valid() ? get_dispatch_key(type, iter) : 0;
  _pool->post(key, [this, datagram] { dispatch(datagram); });
  return true;
}

/**
 *
 */
void CAstronRepository::
dispatch(const Datagram &datagram) {
  CheckedDatagramIterator iter(datagram);
  CHANNEL_TYPE sender = 0;
  if (_framing == F_internal) {
    uint8_t recipients = iter.get_uint8();
    iter.skip_bytes((size_t)recipients * sizeof(CHANNEL_TYPE));
    sender = iter.get_channel();
  }
  uint16_t type = iter.get_uint16();
  if (iter.is_valid()) {
    handle_message(type, iter, sender);
  }
  if (!iter.is_valid()) {
    ++_num_malformed;
    log_error("dropped a malformed datagram of type " + std::to_string(type));
  }
}

/**
 * Sends a datagram as it is; it must already have its header.  Safe from any
 * thread.
 */
void CAstronRepository::
send(const Datagram &datagram) {
  {
    std::lock_guard<std::mutex> guard(_transport_lock);
    if (_transport) {
      _transport(datagram);
      return;
    }
  }
  if (!_connected) {
    return;
  }
  if (_pool != nullptr) {
    std::lock_guard<std::mutex> guard(_connection->_queue_lock);
    _connection->_outgoing.push_back(datagram);
  } else {
    std::lock_guard<std::mutex> guard(_connection->_socket_lock);
    _connection->_socket.SendMessage(datagram);
  }
}

/**
 *
 */
PT(CDistributedObject) CAstronRepository::
find_object(DOID_TYPE do_id) const {
  return _objects.find(do_id);
}

/**
 *
 */
size_t CAstronRepository::
get_num_objects() const {
  return _objects.size();
}

/**
 * How many datagrams were dropped because they were malformed.
 */
size_t CAstronRepository::
get_num_malformed() const {
  return _num_malformed;
}

/**
 *
 */
std::string CAstronRepository::
get_last_error() const {
  std::lock_guard<std::mutex> guard(_error_lock);
  return _last_error;
}

/**
 *
 */
void CAstronRepository::
log_error(const std::string &message) const {
  distributed_cat.warning() << message << "\n";
  std::lock_guard<std::mutex> guard(_error_lock);
  _last_error = message;
}

/**
 *
 */
void CAstronRepository::
set_transport(std::function<void(const Datagram &)> transport) {
  std::lock_guard<std::mutex> guard(_transport_lock);
  _transport = std::move(transport);
}

/**
 *
 */
void CAstronRepository::
set_disconnect_callback(std::function<void()> callback) {
  _disconnect_callback = std::move(callback);
}

/**
 *
 */
void CAstronRepository::
post(uint64_t key, std::function<void()> function) {
  if (_pool != nullptr) {
    _pool->post(key, std::move(function));
  } else {
    function();
  }
}

/**
 *
 */
void CAstronRepository::
post_to_object(CDistributedObject *object, std::function<void()> function) {
  post(get_object_key(object), std::move(function));
}

/**
 * The strand an object's messages run on.
 */
uint64_t CAstronRepository::
get_object_key(const CDistributedObject *object) const {
  return get_key_for(object->_do_id, object->_parent_id, object->_zone_id);
}

/**
 *
 */
uint64_t CAstronRepository::
get_key_for(DOID_TYPE do_id, DOID_TYPE parent, ZONEID_TYPE zone) const {
  if (_ordering == O_zone) {
    // Keep the location keys apart from the doId keys and from 0.
    return AstronProtocol::get_location_channel(parent, zone) | ((uint64_t)1 << 63);
  }
  return do_id;
}

/**
 *
 */
void CAstronRepository::
start_threads() {
  _pool.reset(new AstronWorkerPool(_num_threads));
  _connection->_stop_io = false;
  _connection->_io_thread = std::thread([this] { io_thread_main(); });
}

/**
 *
 */
void CAstronRepository::
stop_threads() {
  if (_connection->_io_thread.joinable()) {
    _connection->_stop_io = true;
    if (_connection->_io_thread.get_id() == std::this_thread::get_id()) {
      _connection->_io_thread.detach();
    } else {
      _connection->_io_thread.join();
    }
  }
  if (_pool != nullptr && !_pool->is_worker_thread()) {
    // Runs what is still queued, then joins the workers.
    _pool.reset();
  }
}

/**
 * The network thread: moves queued datagrams onto the socket and received
 * ones onto the worker pool.
 */
void CAstronRepository::
io_thread_main() {
  Connection &connection = *_connection;
  pvector<Datagram> outgoing;
  while (!connection._stop_io) {
    {
      std::lock_guard<std::mutex> guard(connection._queue_lock);
      outgoing.swap(connection._outgoing);
    }
    bool busy = !outgoing.empty();
    bool lost = false;
    {
      std::lock_guard<std::mutex> guard(connection._socket_lock);
      for (const Datagram &message : outgoing) {
        connection._socket.SendMessage(message);
      }
      connection._socket.Flush();
      while (true) {
        // A fresh datagram each time, since the worker keeps it.
        Datagram datagram;
        if (!connection._socket.GetMessage(datagram)) {
          break;
        }
        handle_datagram(datagram);
        busy = true;
      }
      lost = !connection._socket.IsConnected();
      if (!busy && !lost) {
        connection._socket.WaitForNetworkReadEvent((PN_stdfloat)astron_io_wait);
      }
    }
    outgoing.clear();
    update();
    if (lost) {
      post(0, [this] { lost_connection(); });
      break;
    }
  }
  // Send what was queued while we were stopping.
  std::lock_guard<std::mutex> guard(connection._queue_lock);
  std::lock_guard<std::mutex> socket_guard(connection._socket_lock);
  for (const Datagram &message : connection._outgoing) {
    connection._socket.SendMessage(message);
  }
  connection._outgoing.clear();
  connection._socket.Flush();
}

/**
 *
 */
void CAstronRepository::
lost_connection() {
  if (_connected.exchange(false)) {
    distributed_cat.info() << "Lost the connection.\n";
    _running = false;
    if (_disconnect_callback) {
      _disconnect_callback();
    }
  }
}

/**
 *
 */
std::string CAstronRepository::
pack_field(const CDistributedObject *object, int field) const {
  const DCField *dc_field = object->_dclass != nullptr ? object->_dclass->get_field_by_index(field) : nullptr;
  nassertr(dc_field != nullptr, std::string());
  DCPacker packer;
  packer.begin_pack(dc_field);
  bool packed = object->pack_field(field, packer);
  if (!packer.end_pack() || !packed) {
    log_error("could not pack " + dc_field->get_name());
    return std::string();
  }
  return std::string(packer.get_data(), packer.get_length());
}

/**
 *
 */
bool CAstronRepository::
carries(const DCField *field, Audience audience) {
  if (!field->is_required() || field->as_molecular_field() != nullptr) {
    return false;
  }
  switch (audience) {
  case A_server:
    return true;
  case A_client:
    return field->is_broadcast() || field->is_clrecv();
  case A_owner:
    return field->is_broadcast() || field->is_clrecv() || field->is_ownrecv();
  }
  return false;
}

/**
 *
 */
std::string CAstronRepository::
pack_required(const CDistributedObject *object, Audience audience) const {
  std::string bytes;
  const DCClass *dclass = object->_dclass;
  for (int i = 0; i < dclass->get_num_inherited_fields(); ++i) {
    const DCField *field = dclass->get_inherited_field(i);
    if (carries(field, audience)) {
      bytes += pack_field(object, field->get_number());
    }
  }
  return bytes;
}

/**
 *
 */
std::string CAstronRepository::
pack_fields(const CDistributedObject *object, const pvector<int> &fields) const {
  Datagram datagram;
  datagram.add_uint16((uint16_t)fields.size());
  for (int field : fields) {
    datagram.add_uint16((uint16_t)field);
    std::string value = pack_field(object, field);
    datagram.append_data(value.data(), value.size());
  }
  return std::string((const char *)datagram.get_data(), datagram.get_length());
}

/**
 *
 */
pvector<CAstronRepository::FieldValue> CAstronRepository::
pack_values(const CDistributedObject *object, const pvector<int> &fields) const {
  pvector<FieldValue> values;
  values.reserve(fields.size());
  for (int field : fields) {
    values.push_back({field, pack_field(object, field)});
  }
  return values;
}

/**
 * Measures one value of the field with DCPacker, so a short or malformed one
 * is refused before anything is written into an object.
 */
bool CAstronRepository::
read_value(const DCField *field, CheckedDatagramIterator &iter, FieldUpdate &update) const {
  const unsigned char *rest = iter.get_remaining_ptr();
  size_t rest_size = iter.get_remaining_size();
  DCPacker packer;
  packer.set_unpack_data((const char *)rest, rest_size, false);
  packer.begin_unpack(field);
  packer.unpack_skip();
  if (!packer.end_unpack()) {
    iter.set_invalid();
    return false;
  }
  size_t length = packer.get_num_unpacked_bytes();
  iter.skip_bytes(length);
  update = {field, rest, length};
  return iter.is_valid();
}

/**
 *
 */
bool CAstronRepository::
read_update(const CDistributedObject *object, int field, CheckedDatagramIterator &iter,
            FieldUpdate &update) const {
  const DCField *dc_field = object->_dclass != nullptr ? object->_dclass->get_field_by_index(field) : nullptr;
  if (dc_field == nullptr) {
    iter.set_invalid();
    return false;
  }
  return read_value(dc_field, iter, update);
}

/**
 *
 */
bool CAstronRepository::
read_updates(const CDistributedObject *object, CheckedDatagramIterator &iter,
             pvector<FieldUpdate> &updates) const {
  uint16_t count = iter.get_uint16();
  updates.reserve(updates.size() + count);
  for (uint16_t i = 0; i < count && iter.is_valid(); ++i) {
    uint16_t field = iter.get_uint16();
    FieldUpdate update;
    if (read_update(object, field, iter, update)) {
      updates.push_back(update);
    }
  }
  return iter.is_valid();
}

/**
 * Writes a measured value into the object and runs its handle_ function.
 */
bool CAstronRepository::
apply_update(CDistributedObject *object, const FieldUpdate &update) const {
  DCPacker packer;
  packer.set_unpack_data((const char *)update.data, update.size, false);
  packer.begin_unpack(update.field);
  bool unpacked = object->unpack_field(update.field->get_number(), packer);
  bool complete = packer.end_unpack();
  if (!unpacked || !complete) {
    // The bytes were measured against the same field, so only a generated
    // class out of step with the .dc gets here.
    log_error("could not apply " + update.field->get_name());
    return false;
  }
  return true;
}

/**
 *
 */
bool CAstronRepository::
unpack_field(CDistributedObject *object, int field, CheckedDatagramIterator &iter) const {
  FieldUpdate update;
  return read_update(object, field, iter, update) && apply_update(object, update);
}

/**
 * Reads every required field the audience gets, then applies them.
 */
bool CAstronRepository::
unpack_required(CDistributedObject *object, CheckedDatagramIterator &iter, Audience audience) const {
  const DCClass *dclass = object->_dclass;
  pvector<FieldUpdate> updates;
  for (int i = 0; i < dclass->get_num_inherited_fields() && iter.is_valid(); ++i) {
    const DCField *field = dclass->get_inherited_field(i);
    if (carries(field, audience)) {
      FieldUpdate update;
      if (read_value(field, iter, update)) {
        updates.push_back(update);
      }
    }
  }
  if (!iter.is_valid()) {
    return false;
  }
  for (const FieldUpdate &update : updates) {
    if (!apply_update(object, update)) {
      return false;
    }
  }
  return true;
}

/**
 *
 */
bool CAstronRepository::
unpack_other(CDistributedObject *object, CheckedDatagramIterator &iter) const {
  pvector<FieldUpdate> updates;
  if (!read_updates(object, iter, updates)) {
    return false;
  }
  for (const FieldUpdate &update : updates) {
    if (!apply_update(object, update)) {
      return false;
    }
  }
  return true;
}

/**
 * Unpacks stored values (from the database) into an object.
 */
bool CAstronRepository::
unpack_values(CDistributedObject *object, const pvector<FieldValue> &values) const {
  for (const FieldValue &value : values) {
    CheckedDatagramIterator iter(value.bytes.data(), value.bytes.size());
    if (!unpack_field(object, value.field, iter) || iter.get_remaining_size() != 0) {
      return false;
    }
  }
  return true;
}

/**
 *
 */
PT(CDistributedObject) CAstronRepository::
make_object(uint16_t dclass_number) const {
  auto it = _factories.find(dclass_number);
  if (it == _factories.end()) {
    return nullptr;
  }
  return it->second();
}

/**
 *
 */
void CAstronRepository::
describe(CDistributedObject *object, int dclass_number, DOID_TYPE do_id,
         DOID_TYPE parent, ZONEID_TYPE zone) const {
  object->_repository = (CAstronRepository *)this;
  object->_dclass = _dc_file.get_class(dclass_number);
  object->_do_id = do_id;
  object->_parent_id = parent;
  object->_zone_id = zone;
}

/**
 *
 */
void CAstronRepository::
mark_generated(CDistributedObject *object) {
  object->_generated = true;
  object->announce_generate();
}

/**
 *
 */
void CAstronRepository::
move_object(CDistributedObject *object, DOID_TYPE parent, ZONEID_TYPE zone) {
  object->_parent_id = parent;
  object->_zone_id = zone;
  object->location_changed(parent, zone);
}

/**
 * Takes an object out of a table and disables it.
 */
PT(CDistributedObject) CAstronRepository::
remove_object(ObjectTable &table, DOID_TYPE do_id) {
  PT(CDistributedObject) object = table.remove(do_id);
  if (object != nullptr) {
    object->_generated = false;
    object->disable();
  }
  return object;
}

/**
 *
 */
PT(CDistributedObject) CAstronRepository::
enter_object(CheckedDatagramIterator &iter, bool with_other, ObjectTable &table,
             Audience audience, bool &is_new) {
  is_new = false;
  DOID_TYPE do_id = iter.get_doid();
  DOID_TYPE parent = iter.get_doid();
  ZONEID_TYPE zone = iter.get_zone();
  uint16_t dclass_number = iter.get_uint16();
  if (!iter.is_valid()) {
    return nullptr;
  }
  if (dclass_number >= _dc_file.get_num_classes()) {
    iter.set_invalid();
    return nullptr;
  }
  PT(CDistributedObject) existing = table.find(do_id);
  if (existing != nullptr) {
    // Already known; an object this process created, for instance.
    return existing;
  }
  PT(CDistributedObject) object = make_object(dclass_number);
  if (object == nullptr) {
    // There is no class for it here, and its fields cannot be skipped
    // without one, so the rest of the message is ignored.
    if (distributed_cat.is_debug()) {
      distributed_cat.debug()
        << "No class registered for " << _dc_file.get_class(dclass_number)->get_name()
        << "; ignoring object " << do_id << "\n";
    }
    return nullptr;
  }
  describe(object, dclass_number, do_id, parent, zone);
  object->_owner_view = (audience == A_owner);
  // Unpack before the object goes into the table, so a malformed message
  // leaves nothing behind.
  if (!unpack_required(object, iter, audience)) {
    return nullptr;
  }
  if (with_other && !unpack_other(object, iter)) {
    return nullptr;
  }
  table.insert(object);
  is_new = true;
  mark_generated(object);
  return object;
}

/**
 *
 */
PT(CDistributedObject) CAstronRepository::ObjectTable::
find(DOID_TYPE do_id) const {
  std::shared_lock<std::shared_mutex> guard(_lock);
  auto it = _objects.find(do_id);
  return it != _objects.end() ? it->second : nullptr;
}

/**
 * Adds an object; returns false if one with that doId is already there.
 */
bool CAstronRepository::ObjectTable::
insert(PT(CDistributedObject) object) {
  std::unique_lock<std::shared_mutex> guard(_lock);
  return _objects.emplace(object->get_do_id(), std::move(object)).second;
}

/**
 *
 */
PT(CDistributedObject) CAstronRepository::ObjectTable::
remove(DOID_TYPE do_id) {
  std::unique_lock<std::shared_mutex> guard(_lock);
  auto it = _objects.find(do_id);
  if (it == _objects.end()) {
    return nullptr;
  }
  PT(CDistributedObject) object = std::move(it->second);
  _objects.erase(it);
  return object;
}

/**
 *
 */
size_t CAstronRepository::ObjectTable::
size() const {
  std::shared_lock<std::shared_mutex> guard(_lock);
  return _objects.size();
}

/**
 *
 */
pvector<PT(CDistributedObject)> CAstronRepository::ObjectTable::
get_all() const {
  std::shared_lock<std::shared_mutex> guard(_lock);
  pvector<PT(CDistributedObject)> all;
  all.reserve(_objects.size());
  for (const auto &entry : _objects) {
    all.push_back(entry.second);
  }
  return all;
}
