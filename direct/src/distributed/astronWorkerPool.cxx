/**
 * PANDA 3D SOFTWARE
 * Copyright (c) Carnegie Mellon University.  All rights reserved.
 *
 * All use of this software is subject to the terms of the revised BSD
 * license.  You should have received a copy of this license along
 * with this source code in a file named "LICENSE."
 *
 * @file astronWorkerPool.cxx
 * @author mghost99
 * @date 2026-12-15
 */

#include "astronWorkerPool.h"

namespace {
  // The pool whose thread this is, if any.
  thread_local const AstronWorkerPool *current_pool = nullptr;
  thread_local uint64_t current_key = 0;

  // How many queued functions of one strand a worker runs before giving the
  // strand back, so one busy object cannot starve the rest.
  constexpr size_t batch_size = 32;
}

/**
 * Starts num_threads worker threads (at least one).
 */
AstronWorkerPool::
AstronWorkerPool(int num_threads) {
  if (num_threads < 1) {
    num_threads = 1;
  }
  _threads.reserve(num_threads);
  for (int i = 0; i < num_threads; ++i) {
    _threads.emplace_back([this] { thread_main(); });
  }
}

/**
 * Runs what is still queued, then stops and joins the threads.
 */
AstronWorkerPool::
~AstronWorkerPool() {
  {
    std::lock_guard<std::mutex> guard(_lock);
    _stopping = true;
  }
  _wake.notify_all();
  for (std::thread &thread : _threads) {
    thread.join();
  }
}

/**
 *
 */
void AstronWorkerPool::
post(uint64_t key, std::function<void()> function) {
  {
    std::lock_guard<std::mutex> guard(_lock);
    Strand &strand = _strands[key];
    strand._queue.push_back(std::move(function));
    ++_pending;
    if (strand._scheduled) {
      // A worker already owns this strand and will get to it.
      return;
    }
    strand._scheduled = true;
    _ready.push_back(key);
  }
  _wake.notify_one();
}

/**
 *
 */
void AstronWorkerPool::
wait_idle() {
  std::unique_lock<std::mutex> guard(_lock);
  _idle.wait(guard, [this] { return _pending == 0; });
}

/**
 *
 */
uint64_t AstronWorkerPool::
get_num_run() const {
  std::lock_guard<std::mutex> guard(_lock);
  return _num_run;
}

/**
 *
 */
bool AstronWorkerPool::
is_worker_thread() const {
  return current_pool == this;
}

/**
 *
 */
uint64_t AstronWorkerPool::
get_current_key() {
  return current_key;
}

/**
 *
 */
void AstronWorkerPool::
thread_main() {
  current_pool = this;
  std::vector<std::function<void()>> batch;
  batch.reserve(batch_size);

  std::unique_lock<std::mutex> guard(_lock);
  while (true) {
    _wake.wait(guard, [this] { return _stopping || !_ready.empty(); });
    if (_ready.empty()) {
      // Stopping, and nothing is left to run.
      return;
    }
    uint64_t key = _ready.front();
    _ready.pop_front();

    // Take a batch from the strand.  It stays scheduled while we run it, so
    // no other worker picks up the same key meanwhile.
    Strand &strand = _strands[key];
    while (!strand._queue.empty() && batch.size() < batch_size) {
      batch.push_back(std::move(strand._queue.front()));
      strand._queue.pop_front();
    }
    guard.unlock();

    current_key = key;
    for (std::function<void()> &function : batch) {
      function();
    }
    current_key = 0;
    size_t ran = batch.size();
    batch.clear();

    guard.lock();
    _pending -= ran;
    _num_run += ran;
    auto it = _strands.find(key);
    if (!it->second._queue.empty()) {
      _ready.push_back(key);
      _wake.notify_one();
    } else {
      _strands.erase(it);
    }
    if (_pending == 0) {
      _idle.notify_all();
    }
  }
}
