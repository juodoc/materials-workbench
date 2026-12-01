wb_library(wb_analysis
  SOURCES
    src/comparison.cpp
    src/elastic_test.cpp
    src/inspection.cpp
    src/sampling.cpp
    src/verification.cpp
  PUBLIC wb_model
  PRIVATE mfem
)
