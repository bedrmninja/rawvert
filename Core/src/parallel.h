// parallel.h - internal: split row loops across cores.
#ifndef RAWVERT_PARALLEL_H
#define RAWVERT_PARALLEL_H

#include <algorithm>
#include <thread>
#include <vector>

namespace rv {

// Runs fn(row_begin, row_end) over [0, rows) on all cores.
template <typename F>
void parallel_rows(int rows, F fn) {
  unsigned n = std::max(1u, std::thread::hardware_concurrency());
  n = std::min<unsigned>(n, (unsigned)std::max(1, rows / 16));
  if (n <= 1) {
    fn(0, rows);
    return;
  }
  std::vector<std::thread> pool;
  int chunk = (rows + (int)n - 1) / (int)n;
  for (unsigned t = 0; t < n; ++t) {
    int b = (int)t * chunk, e = std::min(rows, b + chunk);
    if (b >= e) break;
    pool.emplace_back([=] { fn(b, e); });
  }
  for (auto &th : pool) th.join();
}

}  // namespace rv

#endif  // RAWVERT_PARALLEL_H
