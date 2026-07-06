cmake_minimum_required(VERSION 3.10.0)
set(CMAKE_CXX_STANDARD 20)
project(ConPtyShell VERSION 0.1.0 LANGUAGES C CXX)

include_directories(inc)
aux_source_directory(src SRC_DIR)
add_executable(${PROJECT_NAME} ${SRC_DIR})

