/**
 * PANDA 3D SOFTWARE
 * Copyright (c) Carnegie Mellon University.  All rights reserved.
 *
 * All use of this software is subject to the terms of the revised BSD
 * license.  You should have received a copy of this license along
 * with this source code in a file named "LICENSE."
 *
 * @file config_distributed.cxx
 * @author drose
 * @date 2004-05-19
 */

#include "config_distributed.h"
#include "dconfig.h"
#include "cDistributedObject.h"

#if !defined(CPPPARSER) && !defined(LINK_ALL_STATIC) && !defined(BUILDING_DIRECT_DISTRIBUTED)
  #error Buildsystem error: BUILDING_DIRECT_DISTRIBUTED not defined
#endif

Configure(config_distributed);
NotifyCategoryDef(distributed, "");

ConfigureFn(config_distributed) {
  init_libdistributed();
}

ConfigVariableInt game_server_timeout_ms
("game-server-timeout-ms", 20000,
 PRC_DESC("This represents the amount of time to block waiting for the TCP "
          "connection to the game server.  It is only used when the connection "
          "method is NSPR."));

ConfigVariableDouble min_lag
("min-lag", 0.0,
 PRC_DESC("This represents the time in seconds by which to artificially lag "
          "inbound messages.  It is useful to test a game's tolerance of "
          "network latency."));

ConfigVariableDouble max_lag
("max-lag", 0.0,
 PRC_DESC("This represents the time in seconds by which to artificially lag "
          "inbound messages.  It is useful to test a game's tolerance of "
          "network latency."));

ConfigVariableBool handle_datagrams_internally
("handle-datagrams-internally", true,
 PRC_DESC("When this is true, certain datagram types can be handled "
          "directly by the C++ cConnectionRepository implementation, "
          "for performance reasons.  When it is false, all datagrams "
          "are handled by the Python implementation."));

ConfigVariableInt astron_worker_threads
("astron-worker-threads", 0,
 PRC_DESC("The number of worker threads a C++ Astron repository (an AI, an "
          "UberDOG or a client) handles messages on, with a network thread "
          "for the socket.  0 handles everything on the thread that calls "
          "poll()."));

ConfigVariableString astron_ordering
("astron-ordering", "object",
 PRC_DESC("How a C++ Astron repository with worker threads orders messages: "
          "\"object\" handles the messages of each object in order, one at a "
          "time; \"zone\" does that for each location (parent and zone) "
          "instead, so the objects in one zone can touch each other without "
          "locking."));

ConfigVariableDouble astron_io_wait
("astron-io-wait", 0.001,
 PRC_DESC("The longest time, in seconds, a C++ Astron repository's network "
          "thread waits for incoming data before it sends what is queued."));

ConfigVariableString astron_hello_format
("astron-hello-format", "standard",
 PRC_DESC("The CLIENT_HELLO a C++ Astron client sends: \"standard\" for a "
          "stock Astron, or \"resumable\" for a client agent that can resume "
          "dropped sessions (resuming flag and connection id first)."));

ConfigVariableDouble astron_heartbeat_interval
("astron-heartbeat-interval", 10.0,
 PRC_DESC("How often, in seconds, a C++ Astron client sends a heartbeat once "
          "its hello is accepted.  0 sends none."));

ConfigVariableInt astron_max_interests
("astron-max-interests", 256,
 PRC_DESC("The most interests a C++ Astron client opens at once.  Set it to "
          "what the client agent allows (a stock Astron allows 64)."));

/**
 * Initializes the library.  This must be called at least once before any of
 * the functions or classes in this library can be used.  Normally it will be
 * called by the static initializers and need not be called explicitly, but
 * special cases exist.
 */
void
init_libdistributed() {
  static bool initialized = false;
  if (initialized) {
    return;
  }
  initialized = true;

  CDistributedObject::init_type();
}
