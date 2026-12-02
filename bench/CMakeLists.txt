add_executable(bench_probe bench_probe.cpp)
target_link_libraries(bench_probe PRIVATE strata_options benchmark::benchmark_main strata::core)

add_executable(bench_jobs bench_jobs.cpp)
target_link_libraries(bench_jobs PRIVATE strata_options benchmark::benchmark_main strata::jobs)

add_executable(bench_contacts bench_contacts.cpp)
target_link_libraries(bench_contacts PRIVATE strata_options benchmark::benchmark_main strata::sim)

add_executable(bench_contact_merge bench_contact_merge.cpp)
target_link_libraries(bench_contact_merge PRIVATE strata_options strata::sim)
