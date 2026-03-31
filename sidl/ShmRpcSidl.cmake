include_guard(GLOBAL)



find_package(Python3 COMPONENTS Interpreter REQUIRED)



set(SHMRPC_SIDLC "${CMAKE_CURRENT_LIST_DIR}/sidlc.py")

set(SHMRPC_LIST_SIDL_FBS "${CMAKE_CURRENT_LIST_DIR}/list_sidl_fbs_imports.py")

set(SHMRPC_SYNC_FB_GENERATED "${CMAKE_CURRENT_LIST_DIR}/../tools/sync_fb_generated_version.py")

set(SHMRPC_FLATC_USE_BUNDLED ON CACHE BOOL "Use bundled flatc when system flatc is unavailable")

set(SHMRPC_FLATC_BUNDLED_ROOT "${CMAKE_CURRENT_LIST_DIR}/../tools/flatc/linux" CACHE PATH "Bundled Linux flatc directory")



function(_shmrpc_resolve_flatc out_var explicit_flatc)

    if(explicit_flatc)

        set(${out_var} "${explicit_flatc}" PARENT_SCOPE)

        return()

    endif()



    if(SHMRPC_FLATC_USE_BUNDLED)

        set(_candidates

            "${SHMRPC_FLATC_BUNDLED_ROOT}/flatc"

            "${SHMRPC_FLATC_BUNDLED_ROOT}/flatc.exe"

        )

        foreach(_candidate IN LISTS _candidates)

            if(EXISTS "${_candidate}")

                set(${out_var} "${_candidate}" PARENT_SCOPE)

                return()

            endif()

        endforeach()

    endif()



    find_program(_flatc_from_path flatc)

    if(_flatc_from_path)

        set(${out_var} "${_flatc_from_path}" PARENT_SCOPE)

        return()

    endif()



    set(${out_var} "" PARENT_SCOPE)

endfunction()



# Parse import_fbs "path.fbs" from .sidl (paths relative to .sidl directory), return absolute .fbs paths.

function(_shmrpc_sidl_imported_fbs_files sidl_file out_list)

    if(NOT EXISTS "${sidl_file}")

        message(FATAL_ERROR "_shmrpc_sidl_imported_fbs_files: not found: ${sidl_file}")

    endif()

    execute_process(

        COMMAND ${Python3_EXECUTABLE} "${SHMRPC_LIST_SIDL_FBS}" "${sidl_file}"

        OUTPUT_VARIABLE _lines

        OUTPUT_STRIP_TRAILING_WHITESPACE

        RESULT_VARIABLE _rc

    )

    if(NOT _rc EQUAL 0)

        message(FATAL_ERROR "_shmrpc_sidl_imported_fbs_files: failed to parse ${sidl_file}")

    endif()

    if(_lines STREQUAL "")

        set(${out_list} "" PARENT_SCOPE)

        return()

    endif()

    string(REPLACE "\n" ";" _list "${_lines}")

    set(${out_list} "${_list}" PARENT_SCOPE)

endfunction()



function(shmrpc_generate_sidl)

    # Default: write *.gen.hpp and *_generated.h directly under OUT_DIR.

    # Pass NESTED_OUTPUT_DIRS to use OUT_DIR/sidl and OUT_DIR/flatbuffers instead.

    set(options NESTED_OUTPUT_DIRS)

    set(one_value_args TARGET_NAME SIDL_FILE OUT_DIR OUTPUT_HPP FLATC_EXECUTABLE)

    set(multi_value_args FBS_FILES)

    cmake_parse_arguments(SHMRPC "${options}" "${one_value_args}" "${multi_value_args}" ${ARGN})



    if(NOT SHMRPC_TARGET_NAME)

        message(FATAL_ERROR "shmrpc_generate_sidl: TARGET_NAME is required")

    endif()

    if(NOT SHMRPC_SIDL_FILE)

        message(FATAL_ERROR "shmrpc_generate_sidl: SIDL_FILE is required")

    endif()

    if(NOT SHMRPC_OUT_DIR)

        message(FATAL_ERROR "shmrpc_generate_sidl: OUT_DIR is required")

    endif()

    if(NOT SHMRPC_OUTPUT_HPP)

        message(FATAL_ERROR "shmrpc_generate_sidl: OUTPUT_HPP is required")

    endif()



    _shmrpc_resolve_flatc(_flatc "${SHMRPC_FLATC_EXECUTABLE}")



    _shmrpc_sidl_imported_fbs_files("${SHMRPC_SIDL_FILE}" _fbs_from_sidl)

    set(_fbs_all "${_fbs_from_sidl}")

    if(SHMRPC_FBS_FILES)

        list(APPEND _fbs_all ${SHMRPC_FBS_FILES})

    endif()

    if(_fbs_all)

        list(REMOVE_DUPLICATES _fbs_all)

    endif()



    if(SHMRPC_NESTED_OUTPUT_DIRS)

        set(_sidl_out_dir "${SHMRPC_OUT_DIR}/sidl")

        set(_fbs_out_dir "${SHMRPC_OUT_DIR}/flatbuffers")

    else()

        set(_sidl_out_dir "${SHMRPC_OUT_DIR}")

        set(_fbs_out_dir "${SHMRPC_OUT_DIR}")

    endif()

    set(_sidl_gen_guess "${_sidl_out_dir}/${SHMRPC_OUTPUT_HPP}")



    set(_fbs_generated_headers "")

    foreach(_fbs IN LISTS _fbs_all)

        if(NOT _flatc)

            message(FATAL_ERROR

                "shmrpc_generate_sidl: flatc not found but .sidl imports .fbs. "

                "Provide FLATC_EXECUTABLE, install flatc, or place bundled flatc under "

                "${SHMRPC_FLATC_BUNDLED_ROOT}/"

            )

        endif()

        if(NOT EXISTS "${_fbs}")

            message(FATAL_ERROR "shmrpc_generate_sidl: missing schema file: ${_fbs}")

        endif()

        get_filename_component(_fbs_stem "${_fbs}" NAME_WE)

        set(_generated_header "${_fbs_out_dir}/${_fbs_stem}_generated.h")

        add_custom_command(

            OUTPUT "${_generated_header}"

            COMMAND ${CMAKE_COMMAND} -E make_directory "${_fbs_out_dir}"

            COMMAND "${_flatc}" --cpp -o "${_fbs_out_dir}" "${_fbs}"

            COMMAND ${Python3_EXECUTABLE} "${SHMRPC_SYNC_FB_GENERATED}" "${_generated_header}"

            DEPENDS

                "${_fbs}"

                "${SHMRPC_SYNC_FB_GENERATED}"

                "${CMAKE_SOURCE_DIR}/include/flatbuffers/base.h"

            COMMENT "Generating FlatBuffers header from ${_fbs}"

            VERBATIM

        )

        list(APPEND _fbs_generated_headers "${_generated_header}")

    endforeach()



    add_custom_command(

        OUTPUT "${_sidl_gen_guess}"

        COMMAND ${CMAKE_COMMAND} -E make_directory "${_sidl_out_dir}"

        COMMAND ${Python3_EXECUTABLE} "${SHMRPC_SIDLC}"

                "${SHMRPC_SIDL_FILE}" --cpp-out "${_sidl_out_dir}"

        DEPENDS

            "${SHMRPC_SIDL_FILE}"

            "${SHMRPC_SIDLC}"

            ${_fbs_generated_headers}

        COMMENT "Generating SIDL header from ${SHMRPC_SIDL_FILE}"

        VERBATIM

    )



    add_custom_target("${SHMRPC_TARGET_NAME}"

        DEPENDS

            "${_sidl_gen_guess}"

            ${_fbs_generated_headers}

    )



    set(${SHMRPC_TARGET_NAME}_SIDL_HEADER "${_sidl_gen_guess}" PARENT_SCOPE)

    set(${SHMRPC_TARGET_NAME}_FBS_HEADERS "${_fbs_generated_headers}" PARENT_SCOPE)

    set(${SHMRPC_TARGET_NAME}_SIDL_INCLUDE_DIR "${_sidl_out_dir}" PARENT_SCOPE)

    set(${SHMRPC_TARGET_NAME}_FBS_INCLUDE_DIR "${_fbs_out_dir}" PARENT_SCOPE)

endfunction()


