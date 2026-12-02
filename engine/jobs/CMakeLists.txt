strata_add_module(jobs ENGINE
    SOURCES src/module_name.cpp src/timing_ring.cpp src/join_counter.cpp src/work_deque.cpp
            src/idle_gate.cpp src/scheduler.cpp src/task_group.cpp src/thread_pool.cpp
    PUBLIC_DEPS strata::core)
