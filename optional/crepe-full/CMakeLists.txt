cmake_minimum_required(VERSION 3.20)
project(FretworkPitch LANGUAGES CXX)
# Use the headers and dynamic libraries shipped with an installed LibTorch
# distribution or PyTorch wheel. Building this CPU host needs no CUDA compiler.
set(TORCH_ROOT "" CACHE PATH "LibTorch directory containing include/ and lib/")
if(NOT EXISTS "${TORCH_ROOT}/include/ATen/ATen.h")
  message(FATAL_ERROR "Set TORCH_ROOT to an installed LibTorch or torch package directory")
endif()
add_executable(fretwork-crepe-full main.cpp)
target_compile_features(fretwork-crepe-full PRIVATE cxx_std_20)
target_compile_options(fretwork-crepe-full PRIVATE -Wall -Wextra -Wpedantic)
target_include_directories(fretwork-crepe-full SYSTEM PRIVATE
  "${TORCH_ROOT}/include" "${TORCH_ROOT}/include/torch/csrc/api/include")
# Keep the optional accelerator's registration code even though all operations
# use the same ATen API. The DAW itself never links against these libraries.
target_link_options(fretwork-crepe-full PRIVATE "LINKER:--no-as-needed")
foreach(lib IN ITEMS torch torch_cpu c10 torch_cuda torch_hip)
  set(path "${TORCH_ROOT}/lib/lib${lib}.so")
  if(EXISTS "${path}")
    target_link_libraries(fretwork-crepe-full PRIVATE "${path}")
  endif()
endforeach()
set_target_properties(fretwork-crepe-full PROPERTIES INSTALL_RPATH "${TORCH_ROOT}/lib")
install(TARGETS fretwork-crepe-full RUNTIME DESTINATION libexec/fretwork)
install(FILES "${CMAKE_CURRENT_BINARY_DIR}/crepe-full.f32" DESTINATION libexec/fretwork)
