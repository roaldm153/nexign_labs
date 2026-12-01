#include <atomic>
#include <barrier>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <sched.h>
#include <thread>

#ifndef CACHE_LINE_SIZE
#define CACHE_LINE_SIZE 64
#endif

using Counter = std::atomic<std::uint64_t>;
struct alignas(CACHE_LINE_SIZE) Adjacent {
    Counter counters[2]{};
};
struct alignas(CACHE_LINE_SIZE) Padded {
    Counter counter{};
};
static Adjacent adjacent;
static Padded padded[2];

int main(int argc, char** argv) {
    bool separate = argc == 2 && std::strcmp(argv[1], "padded") == 0;
    if (argc != 1 && !separate) {
        std::fprintf(stderr, "usage: ./bench [padded]\n");
        return 1;
    }

    cpu_set_t allowed;
    if (sched_getaffinity(0, sizeof(allowed), &allowed) != 0) {
        std::perror("sched_getaffinity");
        return 1;
    }
    int cpus[2], count = 0;
    for (int i = 0; i < CPU_SETSIZE && count < 2; ++i) {
        if (CPU_ISSET(i, &allowed)) cpus[count++] = i;
    }
    if (count < 2) {
        std::fprintf(stderr, "need two CPUs in the affinity mask\n");
        return 1;
    }

    constexpr int n = 100'000'000;
    Counter* counters[2];
    int first_cpu[2], last_cpu[2];
    std::barrier start(2);
    auto work = [&](int i) {
        cpu_set_t one;
        CPU_ZERO(&one);
        CPU_SET(cpus[i], &one);
        if (sched_setaffinity(0, sizeof(one), &one) != 0) {
            std::perror("sched_setaffinity");
            std::exit(1);
        }
        Counter& counter = *counters[i];
        first_cpu[i] = sched_getcpu();
        start.arrive_and_wait();
        for (int j = 0; j < n; ++j) counter.fetch_add(1, std::memory_order_relaxed);
        last_cpu[i] = sched_getcpu();
    };

    for (int i = 0; i < 2; ++i)
        counters[i] = separate ? &padded[i].counter : &adjacent.counters[i];
    auto begin = std::chrono::steady_clock::now();
    std::thread a(work, 0), b(work, 1);
    a.join();
    b.join();
    const double ms = std::chrono::duration<double, std::milli>(
        std::chrono::steady_clock::now() - begin).count();
    std::printf("%s %.2f ms |", separate ? "padded" : "adjacent", ms);
    for (int i = 0; i < 2; ++i)
        std::printf(" cpu %d->%d %p=%llu", first_cpu[i], last_cpu[i],
                    static_cast<void*>(counters[i]),
                    static_cast<unsigned long long>(counters[i]->load()));
    std::puts("");
    return counters[0]->load() != n || counters[1]->load() != n;
}
