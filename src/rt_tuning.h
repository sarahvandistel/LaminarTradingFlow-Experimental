#pragma once
#include <cstdint>
#include <cstdlib>

#if defined(__linux__)
  #include <pthread.h>
  #include <sys/mman.h>
  #include <sched.h>
  #include <unistd.h>
#endif

#if defined(__SSE__)
  #include <xmmintrin.h>
#endif
#if defined(__SSE3__) || defined(__SSE2__)
  #include <pmmintrin.h>
#endif

inline void ltf_enable_ftz_daz() {
#if defined(__SSE__)
    _MM_SET_FLUSH_ZERO_MODE(_MM_FLUSH_ZERO_ON);
#endif
#if defined(__SSE3__) || defined(__SSE2__)
    _MM_SET_DENORMALS_ZERO_MODE(_MM_DENORMALS_ZERO_ON);
#endif
}

inline void ltf_lock_process_memory() {
#if defined(__linux__)
    (void)mlockall(MCL_CURRENT | MCL_FUTURE);
    constexpr size_t N = 2 * 1024 * 1024;
    static thread_local char pre[N];
    for (size_t i = 0; i < N; i += 4096) pre[i] = 0;
#endif
}

inline int ltf_getenv_int(const char* name, int defv) {
    const char* v = std::getenv(name);
    if (!v || !*v) return defv;
    return std::strtol(v, nullptr, 10);
}

inline void ltf_set_current_thread_affinity_from_env(const char* env_name) {
#if defined(__linux__)
    int core = ltf_getenv_int(env_name, -1);
    if (core < 0) return;
    cpu_set_t set; CPU_ZERO(&set); CPU_SET(core, &set);
    pthread_setaffinity_np(pthread_self(), sizeof(set), &set);
#endif
}

inline void ltf_set_current_thread_rt_from_env() {
#if defined(__linux__)
    const char* pol = std::getenv("LTF_RT_POLICY"); // "FIFO" or "RR"
    if (!pol) return;
    int sched = (std::string(pol) == "FIFO") ? SCHED_FIFO : SCHED_RR;
    int prio  = ltf_getenv_int("LTF_RT_PRIO", 60);
    sched_param sp{}; sp.sched_priority = prio;
    pthread_setschedparam(pthread_self(), sched, &sp); // best-effort
#endif
}
