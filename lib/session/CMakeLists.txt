wb_library(wb_session
  SOURCES
    src/run_session.cpp
    src/snapshot_mailbox.cpp
    src/study_session.cpp
  PUBLIC wb_model wb_analysis
  PRIVATE wb_simulation wb_storage Threads::Threads
)
