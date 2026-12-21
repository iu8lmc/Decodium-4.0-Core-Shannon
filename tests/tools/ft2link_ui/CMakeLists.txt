# Standalone visual test. No radio, application build or user profile required.
cmake_minimum_required(VERSION 3.21)
project(ft2link_ui LANGUAGES CXX)
find_package(Qt6 REQUIRED COMPONENTS Quick QuickControls2 Concurrent Test)
get_filename_component(repo "${CMAKE_CURRENT_SOURCE_DIR}/../../.." ABSOLUTE)
file(GLOB core CONFIGURE_DEPENDS "${repo}/lib/ft2link/FT2Link*.cpp")
add_executable(test_ft2link_ui render.cpp ${core}
  "${repo}/controllers/FT2LinkQmlAdapter.cpp" "${repo}/controllers/FT2LinkQmlAdapter.hpp")
set_target_properties(test_ft2link_ui PROPERTIES AUTOMOC ON CXX_STANDARD 17)
target_compile_definitions(test_ft2link_ui PRIVATE DECODIUM_FT2LINK_QML_ADAPTER_STANDALONE=1)
target_include_directories(test_ft2link_ui PRIVATE "${repo}")
target_link_libraries(test_ft2link_ui PRIVATE Qt6::Quick Qt6::Concurrent Qt6::Test)
enable_testing()
add_test(NAME ft2link_ui COMMAND test_ft2link_ui "${repo}/qml/panels/FT2LinkPanel.qml"
  "${CMAKE_CURRENT_BINARY_DIR}/screenshots")
