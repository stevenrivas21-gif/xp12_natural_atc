/*
 * Natural ATC for X-Plane 12
 * Copyright (C) 2026 Steven Rivas
 * Licensed under the GNU GPL-3.0-or-later. See LICENSE.
 */

#include "core/dispatch.hpp"

#include "core/logging.hpp"

#include <atomic>
#include <condition_variable>
#include <deque>
#include <mutex>
#include <thread>
#include <utility>
#include <vector>

namespace dispatch {
namespace {

// Two workers is enough for the shapes of work this plugin has: one
// pilot turn in flight (transcribe -> chat -> speak, strictly
// sequential) plus the occasional independent side task (SimBrief
// fetch, ATIS synthesis). More would only add contention on the
// network.
constexpr int kWorkerCount = 2;

std::vector<std::thread> workers_;
std::deque<std::function<void()>> work_;
std::mutex work_mutex_;
std::condition_variable work_cv_;
bool shutting_down_ = false;
std::atomic<int> pending_{0};

std::deque<std::function<void()>> main_queue_;
std::mutex main_mutex_;

void worker_loop() {
  for (;;) {
    std::function<void()> job;
    {
      std::unique_lock<std::mutex> lock(work_mutex_);
      work_cv_.wait(lock, [] { return shutting_down_ || !work_.empty(); });
      if (shutting_down_ && work_.empty())
        return;
      job = std::move(work_.front());
      work_.pop_front();
    }
    // A worker that throws would call std::terminate and take X-Plane
    // with it. Swallow and log instead — every caller has a fallback.
    try {
      job();
    } catch (const std::exception &e) {
      logging::error("dispatch: worker task threw: %s", e.what());
    } catch (...) {
      logging::error("dispatch: worker task threw an unknown exception");
    }
    pending_.fetch_sub(1);
  }
}

} // namespace

void init() {
  std::lock_guard<std::mutex> lock(work_mutex_);
  shutting_down_ = false;
  if (!workers_.empty())
    return;
  workers_.reserve(kWorkerCount);
  for (int i = 0; i < kWorkerCount; ++i)
    workers_.emplace_back(worker_loop);
}

void stop() {
  {
    std::lock_guard<std::mutex> lock(work_mutex_);
    shutting_down_ = true;
  }
  work_cv_.notify_all();
  for (auto &t : workers_)
    if (t.joinable())
      t.join();
  workers_.clear();
  {
    std::lock_guard<std::mutex> lock(work_mutex_);
    work_.clear();
  }
  // Drop anything the workers queued on their way out: the modules
  // those callbacks would touch are about to be destroyed.
  std::lock_guard<std::mutex> lock(main_mutex_);
  main_queue_.clear();
  pending_.store(0);
}

void async(std::function<void()> fn) {
  if (!fn)
    return;
  {
    std::lock_guard<std::mutex> lock(work_mutex_);
    if (shutting_down_)
      return;
    pending_.fetch_add(1);
    work_.push_back(std::move(fn));
  }
  work_cv_.notify_one();
}

void on_main(std::function<void()> fn) {
  if (!fn)
    return;
  std::lock_guard<std::mutex> lock(main_mutex_);
  main_queue_.push_back(std::move(fn));
}

void drain() {
  std::deque<std::function<void()>> batch;
  {
    std::lock_guard<std::mutex> lock(main_mutex_);
    batch.swap(main_queue_);
  }
  for (auto &fn : batch) {
    try {
      fn();
    } catch (const std::exception &e) {
      logging::error("dispatch: main-thread callback threw: %s", e.what());
    } catch (...) {
      logging::error("dispatch: main-thread callback threw an unknown "
                     "exception");
    }
  }
}

int pending_workers() { return pending_.load(); }

} // namespace dispatch
