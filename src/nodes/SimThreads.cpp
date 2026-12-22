#include "SimThreads.h"

#include <algorithm>
#include <atomic>
#include <condition_variable>
#include <cstdlib>
#include <mutex>
#include <thread>
#include <vector>
#if defined(__APPLE__)
#include <pthread.h>
#include <sys/sysctl.h>
#endif

namespace SimThreads
{
namespace
{
   std::atomic<int> sMaxThreads{ 0 };

   class Pool
   {
   public:
      ~Pool()
      {
         {
            std::lock_guard<std::mutex> lock(mMutex);
            mQuit = true;
            mGeneration++;
         }
         mWake.notify_all();
         for (std::thread& t : mWorkers)
            t.join();
      }

      // Slices are handed out from a shared counter; each slice is a fixed
      // range, so which thread runs it never changes what it computes.
      void Run(size_t n, size_t slices, const std::function<void(size_t, size_t)>& fn, int threads)
      {
         std::unique_lock<std::mutex> busy(mBusy, std::try_to_lock);
         if (!busy.owns_lock())
         {
            fn(0, n);   // another node is using the pool (a nested call): run here
            return;
         }
         Grow(threads - 1);
         {
            std::lock_guard<std::mutex> lock(mMutex);
            mFn = &fn;
            mN = n;
            mSlices = slices;
            mNext.store(0);
            mDone.store(0);
            mActive = std::min((size_t)threads - 1, mWorkers.size());
            mGeneration++;
         }
         mWake.notify_all();
         Work();
         // Wait for every slice, not just ours, and for every worker let into
         // this job to have left it: one still on its way out would otherwise
         // read the next job's counters while they are being set.
         std::unique_lock<std::mutex> lock(mMutex);
         mFinished.wait(lock, [&]() { return mDone.load() == mSlices && mInside == 0; });
         mFn = nullptr;
      }

      // All threads take part (ids 0..threads-1), each phase is split into
      // fixed slices by id, and a spinning barrier separates the phases.
      void RunPhases(int phases, const std::function<size_t(int)>& size,
                     const std::function<void(int, size_t, size_t)>& fn, int threads)
      {
         std::unique_lock<std::mutex> busy(mBusy, std::try_to_lock);
         if (!busy.owns_lock() || threads < 2)
         {
            for (int k = 0; k < phases; k++)
               fn(k, 0, size(k));
            return;
         }
         Grow(threads - 1);
         std::function<void(size_t, size_t)> body = [&](size_t id, size_t)
         {
            for (int k = 0; k < phases; k++)
            {
               const size_t n = size(k);
               const size_t chunk = (n + (size_t)threads - 1) / (size_t)threads;
               const size_t b = std::min(n, id * chunk), e = std::min(n, b + chunk);
               if (b < e)
                  fn(k, b, e);
               // Barrier: the last one in opens the next phase.
               const unsigned long long gen = mPhaseGen.load(std::memory_order_acquire);
               if (mPhaseArrived.fetch_add(1, std::memory_order_acq_rel) + 1 == (size_t)threads)
               {
                  mPhaseArrived.store(0, std::memory_order_relaxed);
                  mPhaseGen.fetch_add(1, std::memory_order_acq_rel);
               }
               else
                  while (mPhaseGen.load(std::memory_order_acquire) == gen)
                     std::this_thread::yield();
            }
         };
         mPhaseArrived.store(0);
         // One slice per thread, so each takes exactly one id.
         {
            std::lock_guard<std::mutex> lock(mMutex);
            mFn = &body;
            mN = (size_t)threads;
            mSlices = (size_t)threads;
            mNext.store(0);
            mDone.store(0);
            mActive = std::min((size_t)threads - 1, mWorkers.size());
            mGeneration++;
         }
         mWake.notify_all();
         Work();
         std::unique_lock<std::mutex> lock(mMutex);
         mFinished.wait(lock, [&]() { return mDone.load() == mSlices && mInside == 0; });
         mFn = nullptr;
      }

   private:
      std::atomic<size_t> mPhaseArrived{ 0 };
      std::atomic<unsigned long long> mPhaseGen{ 0 };

      void Grow(int want)
      {
         while ((int)mWorkers.size() < want)
            mWorkers.emplace_back([this, index = mWorkers.size()]() { Loop(index); });
      }

      void Work()
      {
         for (;;)
         {
            const size_t s = mNext.fetch_add(1);
            if (s >= mSlices)
               return;
            const size_t chunk = (mN + mSlices - 1) / mSlices;
            const size_t b = s * chunk, e = std::min(mN, b + chunk);
            if (b < e)
               (*mFn)(b, e);
            if (mDone.fetch_add(1) + 1 == mSlices)
            {
               std::lock_guard<std::mutex> lock(mMutex);
               mFinished.notify_all();
            }
         }
      }

      void Loop(size_t index)
      {
#if defined(__APPLE__)
         // The step waits on the slowest slice, so ask for the fast cores.
         pthread_set_qos_class_self_np(QOS_CLASS_USER_INITIATED, 0);
#endif
         unsigned long long seen = 0;
         for (;;)
         {
            {
               std::unique_lock<std::mutex> lock(mMutex);
               mWake.wait(lock, [&]() { return mGeneration != seen; });
               seen = mGeneration;
               if (mQuit)
                  return;
               if (index >= mActive || mFn == nullptr)
                  continue;
               mInside++;
            }
            Work();
            {
               std::lock_guard<std::mutex> lock(mMutex);
               if (--mInside == 0)
                  mFinished.notify_all();
            }
         }
      }

      std::mutex mBusy;
      std::mutex mMutex;
      std::condition_variable mWake, mFinished;
      std::vector<std::thread> mWorkers;
      const std::function<void(size_t, size_t)>* mFn = nullptr;
      size_t mN = 0, mSlices = 0, mActive = 0;
      std::atomic<size_t> mNext{ 0 }, mDone{ 0 };
      size_t mInside = 0;   // workers inside the current job; under mMutex
      unsigned long long mGeneration = 0;
      bool mQuit = false;
   };

   // Cores of the fastest kind. A phase ends when its last slice does, so
   // equal slices on a mix of fast and slow cores run at the slow ones' pace.
   int FastCores()
   {
      static const int cores = []() {
         int n = 0;
#if defined(__APPLE__)
         size_t len = sizeof n;
         if (sysctlbyname("hw.perflevel0.logicalcpu", &n, &len, nullptr, 0) != 0)
            n = 0;
#endif
         return n > 0 ? n : 8;
      }();
      return cores;
   }

   Pool& ThePool()
   {
      static Pool pool;
      return pool;
   }
}

int Threads()
{
   const int set = sMaxThreads.load();
   if (set > 0)
      return set;
   // INFINITE_SIM_THREADS=n pins the count (1 = one core), for A/B checks.
   static const int fromEnv = []() {
      const char* e = getenv("INFINITE_SIM_THREADS");
      return e ? std::max(0, atoi(e)) : 0;
   }();
   if (fromEnv > 0)
      return fromEnv;
   return (int)std::max(1u, std::min(8u, std::thread::hardware_concurrency()));
}

void SetMaxThreads(int threads) { sMaxThreads.store(std::max(0, threads)); }

void ParallelPhases(int phases, const std::function<size_t(int)>& size,
                    const std::function<void(int, size_t, size_t)>& fn)
{
   ThePool().RunPhases(phases, size, fn, FastTeam());
}

int FastTeam() { return std::min(Threads(), FastCores()); }

void Team(const std::function<void()>& fn)
{
   const int threads = FastTeam();
   if (threads < 2)
   {
      fn();
      return;
   }
   ThePool().Run((size_t)threads, (size_t)threads, [&](size_t, size_t) { fn(); }, threads);
}

void Pipeline(int passes, int kinds, const size_t* count, size_t block,
              const std::function<size_t(int, int, size_t)>& need,
              const std::function<void(int, size_t, size_t)>& work)
{
   const int stages = passes * kinds;
   if (stages <= 0)
      return;
   struct alignas(128) Progress { std::atomic<size_t> done{ 0 }; };
   std::vector<Progress> progress((size_t)stages);
   std::atomic<int> next{ 0 };
   // A thread takes the next stage (one list of one pass) and walks it,
   // staying behind the stages before it. One full round back is enough: a
   // stage only passes the one a round before it by waiting for it, and so on.
   Team([&]()
   {
      std::vector<size_t> seen((size_t)kinds);
      for (;;)
      {
         const int stage = next.fetch_add(1);
         if (stage >= stages)
            return;
         const int x = stage % kinds;
         std::fill(seen.begin(), seen.end(), (size_t)0);
         for (size_t b = 0, i = 0; i < count[x]; b++, i += block)
         {
            for (int back = 1; back <= kinds && back <= stage; back++)
            {
               const size_t want = need(x, (stage - back) % kinds, b);
               size_t& have = seen[(size_t)back - 1];
               for (int spins = 0; have < want; spins++)
               {
                  have = progress[(size_t)(stage - back)].done.load(std::memory_order_acquire);
                  if (spins > 200)
                     std::this_thread::yield();
               }
            }
            const size_t end = std::min(count[x], i + block);
            work(x, i, end);
            progress[(size_t)stage].done.store(end, std::memory_order_release);
         }
      }
   });
}

void ParallelFor(size_t n, size_t minPerSlice, const std::function<void(size_t, size_t)>& fn)
{
   const int threads = Threads();
   minPerSlice = std::max<size_t>(1, minPerSlice);
   if (threads < 2 || n < 2 * minPerSlice)
   {
      if (n > 0)
         fn(0, n);
      return;
   }
   const size_t slices = std::min<size_t>((size_t)threads * 2, n / minPerSlice);
   ThePool().Run(n, std::max<size_t>(2, slices), fn, threads);
}
}
