cmake_minimum_required(VERSION 3.14)

project(ShmRpcSidlTools LANGUAGES NONE)

find_package(Python3 COMPONENTS Interpreter REQUIRED)

set(SIDL_COMPILER "${CMAKE_CURRENT_SOURCE_DIR}/sidlc.py")
set(SHMRPC_SIDL_CMAKE_MODULE "${CMAKE_CURRENT_SOURCE_DIR}/ShmRpcSidl.cmake" CACHE INTERNAL "")

add_custom_target(sidlc_help
    COMMAND ${Python3_EXECUTABLE} ${SIDL_COMPILER} --help
    WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}
    COMMENT "Show sidlc help"
)
