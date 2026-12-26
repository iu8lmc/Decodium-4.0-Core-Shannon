cmake_minimum_required(VERSION 3.19)
project(DecodiumPanadapterShaderAB LANGUAGES CXX)

find_package(Qt6 REQUIRED COMPONENTS Core Gui GuiPrivate ShaderTools)

set(DECODIUM_BASELINE_SHADER "" CACHE FILEPATH "Original panadapter FFT compute shader")
set(candidate_shader "${CMAKE_CURRENT_SOURCE_DIR}/../../../shaders/panadapter_fft_direct.comp")
if(NOT EXISTS "${DECODIUM_BASELINE_SHADER}")
  message(FATAL_ERROR "Set DECODIUM_BASELINE_SHADER to the baseline .comp file")
endif()

function(bake_shader name source)
  add_custom_command(
    OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/${name}.qsb"
    COMMAND Qt6::qsb --glsl "310 es,420,430,440" --hlsl 50 --msl 12
            -o "${CMAKE_CURRENT_BINARY_DIR}/${name}.qsb" "${source}"
    DEPENDS Qt6::qsb "${source}"
    VERBATIM
  )
endfunction()
bake_shader(baseline "${DECODIUM_BASELINE_SHADER}")
bake_shader(candidate "${candidate_shader}")
add_custom_target(panadapter_shaders DEPENDS baseline.qsb candidate.qsb)

add_executable(panadapter_shader_ab main.cpp)
target_compile_features(panadapter_shader_ab PRIVATE cxx_std_17)
target_link_libraries(panadapter_shader_ab PRIVATE Qt6::Core Qt6::Gui Qt6::GuiPrivate)
add_dependencies(panadapter_shader_ab panadapter_shaders)

enable_testing()
add_test(NAME panadapter_shader_ab COMMAND panadapter_shader_ab)
