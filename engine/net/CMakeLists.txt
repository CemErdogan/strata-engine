strata_add_module(net ENGINE
    SOURCES src/module_name.cpp src/virtual_network.cpp src/input_queue.cpp src/session_settings.cpp
            src/rollback_peer.cpp src/rollback_session.cpp src/rollback_report.cpp
    PUBLIC_DEPS strata::sim)
