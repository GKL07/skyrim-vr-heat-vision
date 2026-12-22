cmake_minimum_required(VERSION 3.20)
project(nifgen LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

include(FetchContent)
FetchContent_Declare(
    nifly
    GIT_REPOSITORY https://github.com/ousnius/nifly.git
    GIT_TAG main
    GIT_SHALLOW TRUE
)
set(NIFLY_BUILD_TESTS OFF CACHE BOOL "" FORCE)
FetchContent_MakeAvailable(nifly)

add_executable(nifgen main.cpp)
target_link_libraries(nifgen PRIVATE nifly)
