#pragma once

#include <cstddef>
#include <functional>

// A small pool of worker threads the simulation nodes share, so a step can
// split a loop over its points across the CPU cores without starting threads
// every step (starting one costs about as much as a small cloth's whole step).
//
// Only for loops whose items are independent: each item reads shared data and
// writes its own slot. Then the answer is the same, to the bit, for any split
// and any thread count, which is what keeps a patch playing back the same way
// on every machine.
namespace SimThreads
{
   // Runs fn(begin, end) over [0, n) in contiguous slices. Runs inline when
   // the loop is too small to be worth waking the pool (n < 2 * minPerSlice),
   // or when the pool is busy with another caller.
   void ParallelFor(size_t n, size_t minPerSlice, const std::function<void(size_t, size_t)>& fn);

   // Runs `phases` loops one after another, each split across the threads,
   // with every thread finishing phase k before any starts phase k + 1, all in
   // one wake of the pool (a wake per phase would cost more than a small
   // phase). Phase k covers [0, size(k)) and calls fn(k, begin, end). Slices
   // are fixed per thread. Runs inline when the pool is busy or there is one
   // thread.
   void ParallelPhases(int phases, const std::function<size_t(int)>& size,
                       const std::function<void(int, size_t, size_t)>& fn);

   // Runs fn() on up to FastTeam() threads at once and returns when all have.
   // For loops that share out their own work; runs fn() once, here, when the
   // pool is busy, so fn must be able to do all of it alone.
   void Team(const std::function<void()>& fn);
   int FastTeam();

   // An in-order sweep repeated `passes` times, with later passes started
   // before earlier ones end. A pass walks `kinds` lists one after another,
   // list x having count[x] items in blocks of `block`. need(x, y, b) says how
   // many items of list y must be done before block b of list x may run: past
   // the last item sharing data with x's items up to the end of block b. The
   // answer is then the plain loop's, to the bit.
   void Pipeline(int passes, int kinds, const size_t* count, size_t block,
                 const std::function<size_t(int, int, size_t)>& need,
                 const std::function<void(int, size_t, size_t)>& work);

   // Worker count the pool will use (cores, at most 8). Tests set it: 1 runs
   // everything inline, 0 picks from the machine.
   int Threads();
   void SetMaxThreads(int threads);
}
