wb_library(wb_simulation
  SOURCES
    src/liquid_flow.cpp
    src/reference_fields.cpp
    src/restart_codec.cpp
    src/run_stepper.cpp
    src/tracer_transport.cpp
    src/transfer.cpp
    src/virtual_scale.cpp
  PUBLIC wb_model
  PRIVATE Threads::Threads nlohmann_json::nlohmann_json
)
