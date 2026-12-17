/**
 * PANDA 3D SOFTWARE
 * Copyright (c) Carnegie Mellon University.  All rights reserved.
 *
 * All use of this software is subject to the terms of the revised BSD
 * license.  You should have received a copy of this license along
 * with this source code in a file named "LICENSE."
 *
 * @file astronWorkerPool.h
 * @author mghost99
 * @date 2026-12-15
 */

#ifndef ASTRONWORKERPOOL_H
#define ASTRONWORKERPOOL_H

#include "astronProtocol.h"

#ifndef CPPPARSER
#include <condition_variable>
#include <deque>
#include <functional>
#include <mutex>
#include <thread>
#include <unordered_map>
#include <vector>
#endif

/**
 * A fixed set of worker threads that run functions posted under a key.
 * Functions posted under the same key run one at a time, in the order they
 * were posted (a "strand"); different keys run in parallel.  The Astron
 * repositories use the doId or the location of an object as the key, so
 * every object is only ever touched by one thread at a time.
 *
 * Functions must not throw.
 */
class EXPCL_DIRECT_DISTRIBUTED AstronWorkerPool {
#ifndef CPPPARSER
public:
  explicit AstronWorkerPool(int num_threads);
  ~AstronWorkerPool();

  AstronWorkerPool(const AstronWorkerPool &copy) = delete;
  AstronWorkerPool &operator = (const AstronWorkerPool &copy) = delete;

  void post(uint64_t key, std::function<void()> function);
  // Blocks until every function posted so far has run.
  void wait_idle();

  int get_num_threads() const { return (int)_threads.size(); }
  uint64_t get_num_run() const;

  // True on one of this pool's threads.
  bool is_worker_thread() const;
  // The key of the strand the calling thread is running, or 0 when it is not
  // running one.
  static uint64_t get_current_key();

private:
  struct Strand {
    std::deque<std::function<void()>> _queue;
    bool _scheduled = false;
  };

  void thread_main();

  mutable std::mutex _lock;
  std::condition_variable _wake;
  std::condition_variable _idle;
  std::unordered_map<uint64_t, Strand> _strands;
  std::deque<uint64_t> _ready;
  std::vector<std::thread> _threads;
  size_t _pending = 0;
  uint64_t _num_run = 0;
  bool _stopping = false;
#endif  // CPPPARSER
};

#endif
