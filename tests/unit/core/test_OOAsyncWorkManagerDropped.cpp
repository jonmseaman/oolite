/*	test_OOAsyncWorkManagerDropped.cpp
        Unit tests for OOAsyncWorkManager after shutdown()
   (src/Core/OOAsyncWorkManager.h): the tasks shutdown() leaves queued.

        Pins: waitForTaskToComplete() on a task that was still queued when
   shutdown() joined the workers returns, having performed and completed the
   task on the calling thread, instead of waiting for a worker that is gone; and
   addTask() after shutdown() refuses the task. Its own executable, because
   shutdown() stops the one shared manager for the rest of the process.
   Run: tests/run.sh unit
*/

#include <atomic>
#include <chrono>
#include <thread>
#include <vector>

#include <gtest/gtest.h>

#include "AsyncWorkManager.h"

// OOLogging.mm would link the game's log file and resource manager in; the
// abstract base class's subclass-responsibility message it defines is never
// reached by these tests.
namespace oo {

void LogGenericSubclassResponsibilityForFunction(const char*) {}

}  // namespace oo


namespace {

class SlowTask : public oo::AsyncWorkTask {
 public:
  void performAsyncTask() override {
    std::this_thread::sleep_for(std::chrono::milliseconds(200));
  }
};

class CompletableTask : public oo::AsyncWorkTask {
 public:
  void performAsyncTask() override { performed++; }
  bool hasCompleteAsyncTask() const override { return true; }
  void completeAsyncTask() override { completed++; }

  std::atomic<int> performed = 0;
  std::atomic<int> completed = 0;
};

}  // namespace

TEST(OOAsyncWorkManagerDropped, aTaskDroppedByShutdownCanStillBeWaitedFor) {
  oo::AsyncWorkManager* manager = oo::AsyncWorkManager::sharedAsyncWorkManager();

  // More slow tasks than there are work threads (at most eight), at a higher
  // priority, so the completable task is still queued when shutdown() joins.
  std::vector<std::shared_ptr<SlowTask>> slow;
  for (int i = 0; i < 16; i++) {
    slow.push_back(oo::makeShared<SlowTask>());
    EXPECT_TRUE(manager->addTask(slow.back().get(), oo::AsyncWorkPriority::kHigh));
  }
  const std::shared_ptr<CompletableTask> task =
      oo::makeShared<CompletableTask>();
  EXPECT_TRUE(manager->addTask(task.get(), oo::AsyncWorkPriority::kLow));

  manager->shutdown();
  EXPECT_TRUE(task->performed == 0);  // dropped: no worker reached it

  manager->waitForTaskToComplete(task.get());  // must not wait for a worker
  EXPECT_TRUE(task->performed == 1);
  EXPECT_TRUE(task->completed == 1);
}

TEST(OOAsyncWorkManagerDropped, addTaskAfterShutdownRefusesTheTask) {
  oo::AsyncWorkManager* manager = oo::AsyncWorkManager::sharedAsyncWorkManager();
  manager->shutdown();  // harmless if the test above already stopped it

  const std::shared_ptr<CompletableTask> late =
      oo::makeShared<CompletableTask>();
  EXPECT_TRUE(!manager->addTask(late.get(), oo::AsyncWorkPriority::kHigh));
  manager->waitForTaskToComplete(late.get());  // not queued: returns at once
  EXPECT_TRUE(late->performed == 0);
  EXPECT_TRUE(late->completed == 0);
}
