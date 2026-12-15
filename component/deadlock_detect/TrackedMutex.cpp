#include "TrackedMutex.h"

namespace deadlock {
  TrackedMutex::TrackedMutex(DeadlockDetector& detector, const std::string& name)
    : detector_(detector), lockId_(-1), name_(name) {
    lockId_ = detector_.registerLock(name_, [this] { wakeWaiters(); });
  }

  TrackedMutex::~TrackedMutex() {
    detector_.unregisterLock(lockId_);
  }

  bool TrackedMutex::lock() {
    const int threadId = detector_.ensureCurrentThread();

    std::unique_lock<std::mutex> lock(mutex_);
    if (detector_.isAborted()) {
      return false;
    }

    if (!locked_) {
      locked_ = true;
      detector_.onLockAcquired(threadId, lockId_);
      return true;
    }

    detector_.onLockWait(threadId, lockId_);
    cv_.wait(lock, [this] {
        return !locked_ || detector_.isAborted();
             });

    if (locked_ || detector_.isAborted()) {
      detector_.onLockWaitCancelled(threadId, lockId_);
      return false;
    }

    locked_ = true;
    detector_.onLockAcquired(threadId, lockId_);
    return true;
  }

  bool TrackedMutex::tryLock() {
    const int threadId = detector_.ensureCurrentThread();

    std::lock_guard<std::mutex> lock(mutex_);
    if (detector_.isAborted() || locked_) {
      return false;
    }

    locked_ = true;
    detector_.onLockAcquired(threadId, lockId_);
    return true;
  }

  void TrackedMutex::unlock() {
    const int threadId = detector_.ensureCurrentThread();

    {
      std::lock_guard<std::mutex> lock(mutex_);
      detector_.onLockReleased(threadId, lockId_);
      locked_ = false;
    }

    cv_.notify_one();
  }

  void TrackedMutex::wakeWaiters() {
    std::lock_guard<std::mutex> lock(mutex_);
    cv_.notify_all();
  }
}
