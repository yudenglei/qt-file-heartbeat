cmake_minimum_required(VERSION 3.16)
project(FileHeartbeat VERSION 1.0.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)

# Find Qt6
find_package(Qt6 REQUIRED COMPONENTS Core)

# ---- Main executable (demo) ----
add_executable(file_heartbeat
    main.cpp
    FileHeartbeat.h
)
target_link_libraries(file_heartbeat PRIVATE Qt6::Core)

# ---- Test executable ----
enable_testing()
find_package(Qt6 REQUIRED COMPONENTS Test)

add_executable(test_fileheartbeat
    test_fileheartbeat.cpp
    FileHeartbeat.h
)
target_link_libraries(test_fileheartbeat PRIVATE Qt6::Core Qt6::Test)

add_test(NAME FileHeartbeatTest COMMAND test_fileheartbeat)
