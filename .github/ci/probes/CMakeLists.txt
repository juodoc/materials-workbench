cmake_minimum_required(VERSION 3.25)
project(WorkbenchCIProbes LANGUAGES C CXX)
enable_testing()
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

find_package(MFEM 4.10 CONFIG REQUIRED)
find_package(SQLite3 REQUIRED)
add_executable(numerical_probe numerical_probe.cpp)
target_link_libraries(numerical_probe PRIVATE mfem SQLite::SQLite3)
set(WB_CI_EXPECTED_DOT 11 CACHE STRING "Controlled CI oracle for the MFEM dot product")
add_test(NAME ci_mfem_sqlite COMMAND numerical_probe "${WB_CI_EXPECTED_DOT}")
set_tests_properties(ci_mfem_sqlite PROPERTIES LABELS headless)

# Exercise CTest/JUnit's optional-data status with a deliberately empty fixture.
# The future external benchmark reports its own result in the product test suite.
add_test(NAME ci_external_skip_control COMMAND numerical_probe --empty-external-fixture)
set_tests_properties(ci_external_skip_control PROPERTIES
  LABELS "external-data;ci-control" SKIP_RETURN_CODE 77)

if(WB_DESKTOP)
  find_package(Qt6 6.8 CONFIG REQUIRED COMPONENTS Widgets OpenGLWidgets)
  find_package(VTK 9.3 CONFIG REQUIRED COMPONENTS GUISupportQt RenderingOpenGL2)
  add_executable(widget_probe widget_probe.cpp)
  target_link_libraries(widget_probe PRIVATE Qt6::Widgets Qt6::OpenGLWidgets
    VTK::GUISupportQt VTK::RenderingOpenGL2)
  vtk_module_autoinit(TARGETS widget_probe MODULES VTK::GUISupportQt VTK::RenderingOpenGL2)
  add_test(NAME ci_qt_vtk_widget COMMAND widget_probe)
  set_tests_properties(ci_qt_vtk_widget PROPERTIES LABELS desktop)
endif()
