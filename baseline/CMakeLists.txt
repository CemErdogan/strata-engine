strata_add_module(baseline
    SOURCES src/module_name.cpp src/oop_workloads.cpp src/entt_workloads.cpp src/workload_factory.cpp
    PUBLIC_DEPS strata::sim
    PRIVATE_DEPS EnTT::EnTT)
