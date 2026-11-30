/* A few threads kept waiting for work, for the parts of a picture that can be made side by side
 * (the 2D planes' rows, the texture sheets): starting a thread for each, every frame, cost more
 * than some of the work itself. */
#pragma once
#include <algorithm>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <functional>
#include <mutex>
#include <thread>
#include <vector>

class Workers
{
public:
  /* the program's: as many threads as the PC has cores besides the caller's, 7 at most */
  static Workers &shared() { static Workers w(int(std::thread::hardware_concurrency()) - 1); return w; }

  explicit Workers(int threads)
  {
    for (int i = 0; i < std::clamp(threads, 1, 7); i++) m_threads.emplace_back([this] { serve(); });
  }
  ~Workers()
  {
    { std::lock_guard<std::mutex> lock(m_mutex); m_quit = true; }
    m_wake.notify_all();
    for (std::thread &t : m_threads) t.join();
  }
  Workers(const Workers &) = delete;
  Workers &operator=(const Workers &) = delete;

  /* how many pieces a job is worth cutting in: the threads and the caller */
  int parts() const { return int(m_threads.size()) + 1; }

  /* Jobs started together and waited for together; the caller's own work goes on meanwhile */
  class Group
  {
  public:
    explicit Group(Workers &w = Workers::shared()) : m_workers(w) {}
    ~Group() { wait(); }
    Group(const Group &) = delete;
    Group &operator=(const Group &) = delete;
    void start(std::function<void()> job)
    {
      { std::lock_guard<std::mutex> lock(m_workers.m_mutex); m_pending++; m_workers.m_jobs.push_back({std::move(job), this}); }
      m_workers.m_wake.notify_one();
    }
    /* until every job started is done (those not yet taken are done here, by the caller) */
    void wait()
    {
      std::unique_lock<std::mutex> lock(m_workers.m_mutex);
      while (m_pending > 0)
      {
        auto mine = std::find_if(m_workers.m_jobs.begin(), m_workers.m_jobs.end(), [this](const Job &j) { return j.group == this; });
        if (mine == m_workers.m_jobs.end()) { m_done.wait(lock); continue; }
        Job job = std::move(*mine);
        m_workers.m_jobs.erase(mine);
        lock.unlock();
        job.run();
        lock.lock();
        m_pending--;
      }
    }
  private:
    friend class Workers;
    Workers &m_workers;
    int m_pending = 0;                     /* (under the workers' mutex) */
    std::condition_variable m_done;
  };

  /* job(first, last) over [from, to) cut in pieces, one of them done by the caller; back when
   * all are done. Pieces of less than `least` are not worth a thread */
  template <typename F> void rows(int from, int to, int least, F &&job)
  {
    const int pieces = std::clamp((to - from) / std::max(least, 1), 1, parts());
    if (pieces == 1) { job(from, to); return; }
    Group group(*this);
    for (int i = 1; i < pieces; i++)
    {
      const int a = from + int(int64_t(to - from) * i / pieces), b = from + int(int64_t(to - from) * (i + 1) / pieces);
      group.start([&job, a, b] { job(a, b); });
    }
    job(from, from + int(int64_t(to - from) / pieces));
    group.wait();
  }

private:
  struct Job { std::function<void()> run; Group *group; };
  void serve()
  {
    std::unique_lock<std::mutex> lock(m_mutex);
    for (;;)
    {
      m_wake.wait(lock, [this] { return m_quit || !m_jobs.empty(); });
      if (m_quit) return;
      Job job = std::move(m_jobs.front());
      m_jobs.pop_front();
      lock.unlock();
      job.run();
      lock.lock();
      job.group->m_pending--;
      job.group->m_done.notify_all();
    }
  }
  std::mutex m_mutex;
  std::condition_variable m_wake;
  std::deque<Job> m_jobs;
  std::vector<std::thread> m_threads;
  bool m_quit = false;
};
