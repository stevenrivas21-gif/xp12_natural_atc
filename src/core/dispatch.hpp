/*
 * Natural ATC for X-Plane 12
 * Copyright (C) 2026 Steven Rivas
 * Licensed under the GNU GPL-3.0-or-later. See LICENSE.
 */

#ifndef CORE_DISPATCH_HPP
#define CORE_DISPATCH_HPP

#include <functional>

// The whole plugin follows one rule about threads: network and audio
// codec work happens on a worker, and anything that touches the X-Plane
// SDK happens on the main thread. `dispatch` is the only bridge between
// the two.
//
//   dispatch::async([]{ ...slow work...
//                       dispatch::on_main([]{ ...SDK work... }); });
//
// `drain()` is called once per flight loop and runs whatever the workers
// have queued. Callbacks are invoked in the order they were posted.
namespace dispatch {

void init();
// Joins every worker. Must run before the modules a queued callback
// might touch are torn down.
void stop();

// Run `fn` on a background thread. Never blocks the caller.
void async(std::function<void()> fn);

// Queue `fn` to run on the X-Plane main thread at the next drain().
// Safe from any thread, including from inside another main-thread
// callback (it just runs on the following frame).
void on_main(std::function<void()> fn);

// Called from the flight loop. Runs the queued main-thread callbacks.
void drain();

// Number of worker tasks that have been submitted and not yet finished.
int pending_workers();

} // namespace dispatch

#endif // CORE_DISPATCH_HPP
