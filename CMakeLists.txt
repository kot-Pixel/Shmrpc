cmake_minimum_required(VERSION 3.14)

project(Shmrpc LANGUAGES CXX)

include(GNUInstallDirs)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

option(SHMRPC_ENABLE_SIDL "Enable SIDL / FlatBuffers codegen into include/" ON)
option(SHMRPC_GENERATE_RPC_IDL "Generate rpc/*.sidl + *.fbs into include/ on each build" ON)

set(TRANSPORT_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
set(TRANSPORT_BUILD_TESTS OFF CACHE BOOL "" FORCE)
set(TRANSPORT_EMBEDDED_IN_SHMRPC ON CACHE BOOL "Compile transport (shmipc) sources into libShmrpc (no separate libshmipc)" FORCE)

add_subdirectory(transport)
if(SHMRPC_ENABLE_SIDL)
    add_subdirectory(sidl)
    include("${CMAKE_CURRENT_SOURCE_DIR}/sidl/ShmRpcSidl.cmake")
endif()

set(TRANSPORT_DIR "${CMAKE_CURRENT_SOURCE_DIR}/transport")
set(TRANSPORT_SOURCES
    ${TRANSPORT_DIR}/src/ShmBufferManager.cpp
    ${TRANSPORT_DIR}/src/ShmProtocolHandler.cpp
    ${TRANSPORT_DIR}/src/ShmServer.cpp
    ${TRANSPORT_DIR}/src/ShmServerSession.cpp
    ${TRANSPORT_DIR}/src/ShmServerSessionManager.cpp
    ${TRANSPORT_DIR}/src/ShmBenchTester.cpp
    ${TRANSPORT_DIR}/src/ShmClientSession.cpp
    ${TRANSPORT_DIR}/src/ShmClient.cpp
    ${TRANSPORT_DIR}/src/ShareMemoryManager.cpp
    ${TRANSPORT_DIR}/src/shmipc_api.cpp
)

add_library(Shmrpc STATIC
    src/ShmRpcService.cpp
    src/ShmRpcProxy.cpp
    src/ShmRpcIpcSend.cpp
    ${TRANSPORT_SOURCES}
)

target_include_directories(Shmrpc
    PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/src
    PUBLIC
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
        $<BUILD_INTERFACE:${TRANSPORT_DIR}/include>
        $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>
)

set_target_properties(Shmrpc PROPERTIES POSITION_INDEPENDENT_CODE ON)

if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    target_compile_options(Shmrpc PRIVATE
        -fvisibility=hidden
        -fvisibility-inlines-hidden
    )
endif()

if(ANDROID)
    target_compile_options(Shmrpc PRIVATE
        -Os
        -g0
        -ffunction-sections
        -fdata-sections
        -fno-rtti
        -fno-unwind-tables
        -fno-asynchronous-unwind-tables
    )
endif()

if(NOT ANDROID)
    target_link_libraries(Shmrpc PRIVATE pthread)
endif()

set(SHMRPC_RPC_DIR "${CMAKE_CURRENT_SOURCE_DIR}/rpc")
set(SHMRPC_GENERATED_INCLUDE "${CMAKE_CURRENT_SOURCE_DIR}/include")

if(SHMRPC_ENABLE_SIDL AND SHMRPC_GENERATE_RPC_IDL)
    # sidlc writes {interface_name}.gen.hpp — resolve OUTPUT_HPP from each file's `interface` line.
    set(_SHMRPC_GET_IFACE "${CMAKE_CURRENT_SOURCE_DIR}/sidl/get_sidl_interface_name.py")
    file(GLOB _shmrpc_rpc_sidl_files CONFIGURE_DEPENDS "${SHMRPC_RPC_DIR}/*.sidl")
    list(SORT _shmrpc_rpc_sidl_files)
    set(_shmrpc_rpc_codegen_targets "")
    foreach(_sidl IN LISTS _shmrpc_rpc_sidl_files)
        get_filename_component(_sidl_stem "${_sidl}" NAME_WE)
        execute_process(
            COMMAND ${Python3_EXECUTABLE} "${_SHMRPC_GET_IFACE}" "${_sidl}"
            OUTPUT_VARIABLE _sidl_iface
            OUTPUT_STRIP_TRAILING_WHITESPACE
            RESULT_VARIABLE _sidl_iface_rc
        )
        if(NOT _sidl_iface_rc EQUAL 0)
            message(FATAL_ERROR "Could not read interface name from ${_sidl} (expected: interface Name { ... })")
        endif()
        set(_out_hpp "${_sidl_iface}.gen.hpp")
        set(_gen_tgt "shmrpc_gen_${_sidl_stem}")
        shmrpc_generate_sidl(
            TARGET_NAME ${_gen_tgt}
            SIDL_FILE "${_sidl}"
            OUTPUT_HPP "${_out_hpp}"
            OUT_DIR "${SHMRPC_GENERATED_INCLUDE}"
        )
        list(APPEND _shmrpc_rpc_codegen_targets ${_gen_tgt})
    endforeach()
    add_custom_target(shmrpc_rpc_codegen DEPENDS ${_shmrpc_rpc_codegen_targets})
    add_dependencies(Shmrpc shmrpc_rpc_codegen)
endif()

# -----------------------------------------------------------------------------
# Install: single library libShmrpc + public headers under include/ (same layout as repo)
# -----------------------------------------------------------------------------
install(TARGETS Shmrpc
    ARCHIVE DESTINATION "${CMAKE_INSTALL_LIBDIR}" COMPONENT Shmrpc_Runtime
    LIBRARY DESTINATION "${CMAKE_INSTALL_LIBDIR}" COMPONENT Shmrpc_Runtime
    RUNTIME DESTINATION "${CMAKE_INSTALL_BINDIR}" COMPONENT Shmrpc_Runtime
)

install(DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}/include/"
    DESTINATION "${CMAKE_INSTALL_INCLUDEDIR}"
    COMPONENT Shmrpc_Development
    FILES_MATCHING
    PATTERN "*.h"
    PATTERN "*.hpp"
)

install(DIRECTORY "${TRANSPORT_DIR}/include/shmipc/"
    DESTINATION "${CMAKE_INSTALL_INCLUDEDIR}/shmipc"
    COMPONENT Shmrpc_Development
    FILES_MATCHING PATTERN "*.h"
)

option(SHMRPC_BUILD_EXAMPLES "Build example programs (e.g. echo smoke test)" ON)
if(SHMRPC_BUILD_EXAMPLES AND SHMRPC_ENABLE_SIDL)
    add_executable(shmrpc_echo_smoke examples/echo_smoke_main.cpp)
    target_include_directories(shmrpc_echo_smoke PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/include")
    target_link_libraries(shmrpc_echo_smoke PRIVATE Shmrpc)
    if(NOT ANDROID)
        target_link_libraries(shmrpc_echo_smoke PRIVATE pthread)
    endif()
    if(SHMRPC_GENERATE_RPC_IDL)
        add_dependencies(shmrpc_echo_smoke shmrpc_rpc_codegen)
    endif()

    add_executable(shmrpc_callback_smoke examples/callback_smoke_main.cpp)
    target_include_directories(shmrpc_callback_smoke PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/include")
    target_link_libraries(shmrpc_callback_smoke PRIVATE Shmrpc)
    if(NOT ANDROID)
        target_link_libraries(shmrpc_callback_smoke PRIVATE pthread)
    endif()
    if(SHMRPC_GENERATE_RPC_IDL)
        add_dependencies(shmrpc_callback_smoke shmrpc_rpc_codegen)
    endif()
endif()

# -----------------------------------------------------------------------------
# Tests (CTest): RPC integration + sidlc codegen smoke tests
# -----------------------------------------------------------------------------
option(SHMRPC_BUILD_TESTS "Build RPC tests and register CTest targets" ON)
if(SHMRPC_BUILD_TESTS AND SHMRPC_ENABLE_SIDL AND NOT ANDROID)
    find_package(Python3 COMPONENTS Interpreter REQUIRED)
    enable_testing()

    add_executable(shmrpc_rpc_echo_integration tests/rpc_echo_integration.cpp)
    target_include_directories(shmrpc_rpc_echo_integration PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/include")
    target_link_libraries(shmrpc_rpc_echo_integration PRIVATE Shmrpc)
    if(NOT ANDROID)
        target_link_libraries(shmrpc_rpc_echo_integration PRIVATE pthread)
    endif()
    if(SHMRPC_GENERATE_RPC_IDL)
        add_dependencies(shmrpc_rpc_echo_integration shmrpc_rpc_codegen)
    endif()
    add_test(NAME rpc_echo_integration COMMAND shmrpc_rpc_echo_integration)

    add_executable(shmrpc_rpc_aggregate_integration tests/rpc_aggregate_integration.cpp)
    target_include_directories(shmrpc_rpc_aggregate_integration PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/include")
    target_link_libraries(shmrpc_rpc_aggregate_integration PRIVATE Shmrpc)
    if(NOT ANDROID)
        target_link_libraries(shmrpc_rpc_aggregate_integration PRIVATE pthread)
    endif()
    if(SHMRPC_GENERATE_RPC_IDL)
        add_dependencies(shmrpc_rpc_aggregate_integration shmrpc_rpc_codegen)
    endif()
    add_test(NAME rpc_aggregate_integration COMMAND shmrpc_rpc_aggregate_integration)

    add_executable(shmrpc_rpc_callback_integration tests/rpc_callback_integration.cpp)
    target_include_directories(shmrpc_rpc_callback_integration PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/include")
    target_link_libraries(shmrpc_rpc_callback_integration PRIVATE Shmrpc)
    if(NOT ANDROID)
        target_link_libraries(shmrpc_rpc_callback_integration PRIVATE pthread)
    endif()
    if(SHMRPC_GENERATE_RPC_IDL)
        add_dependencies(shmrpc_rpc_callback_integration shmrpc_rpc_codegen)
    endif()
    add_test(NAME rpc_callback_integration COMMAND shmrpc_rpc_callback_integration)

    add_test(
        NAME sidlc_codegen_smoke
        COMMAND ${Python3_EXECUTABLE} "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_sidlc_codegen.py"
        WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}"
    )
endif()

