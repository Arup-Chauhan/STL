// ThreadExitLeaks_CaseyTest_ParkedWorkers.cpp
// Interleaved CRT dumps after each at_thread_exit setup, with workers parked to avoid shutdown asserts.

#include <crtdbg.h>
#include <condition_variable>
#include <future>
#include <mutex>
#include <thread>
#include <atomic>
#include <iostream>
#include <exception>

static void dump(const char* tag) {
    std::cout << "\n=== " << tag << " ===\n";
    _CrtDumpMemoryLeaks();
    std::cout << "\n";
}

int main() {
    // Enable CRT leak tracking + final auto check at exit.
    _CrtSetDbgFlag(_CRTDBG_ALLOC_MEM_DF | _CRTDBG_LEAK_CHECK_DF);

    dump("Baseline");

    // We'll "park" workers (keep them alive) so that allocations registered by *_at_thread_exit
    // are visible in the mid-run dumps. Then we let them exit at the end.
    std::atomic<bool> let_exit{ false };

    // 1) notify_all_at_thread_exit — lock/cv owned and used by THIS worker
    std::mutex m1;
    std::condition_variable cv1;
    std::thread w1([&] {
        std::unique_lock<std::mutex> lk(m1);
        std::notify_all_at_thread_exit(cv1, std::move(lk));
        // Park until main flips the flag.
        while (!let_exit.load(std::memory_order_acquire)) {
            std::this_thread::yield();
        }
        // Return -> fires the at_thread_exit action for this worker.
        });
    dump("After notify_all_at_thread_exit (worker parked)");

    // 2) set_value_at_thread_exit — deliver value when worker exits
    std::promise<int> pval;
    auto fval = pval.get_future();
    std::thread w2([&] {
        pval.set_value_at_thread_exit(42);
        while (!let_exit.load(std::memory_order_acquire)) {
            std::this_thread::yield();
        }
        });
    dump("After set_value_at_thread_exit (worker parked)");

    // 3) set_exception_at_thread_exit — deliver exception when worker exits
    std::promise<void> pexc;
    auto fexc = pexc.get_future();
    std::thread w3([&] {
        pexc.set_exception_at_thread_exit(std::make_exception_ptr(std::runtime_error("test")));
        while (!let_exit.load(std::memory_order_acquire)) {
            std::this_thread::yield();
        }
        });
    dump("After set_exception_at_thread_exit (worker parked)");

    // Keep futures alive (readiness occurs when workers exit).
    (void)fval; (void)fexc;

    // Now allow workers to exit -> their at_thread_exit actions fire, then join.
    let_exit.store(true, std::memory_order_release);
    w1.join();
    w2.join();
    w3.join();

    // No need for another manual dump; the CRT will run a final auto leak check at process exit.
    return 0;
}
