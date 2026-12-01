wb_library(wb_storage
  SOURCES
    src/field_chunks.cpp
    src/record_codec.cpp
    src/reference_io.cpp
    src/schema.cpp
    src/study_store.cpp
  PUBLIC wb_model
  PRIVATE SQLite::SQLite3 nlohmann_json::nlohmann_json OpenSSL::Crypto
)
