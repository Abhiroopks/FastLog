cmake_minimum_required(VERSION 3.20)
project(FastLog VERSION 1.0 LANGUAGES CXX)

# Set C++ standard
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# Options
option(BUILD_TESTING "Build tests" OFF)

# Add subdirectories
add_subdirectory(src)

# Testing configuration
if(BUILD_TESTING)
    include(CTest)
    add_subdirectory(test)
endif()
