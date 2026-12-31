# Glue between QPM2 (qpm2.json + the toolchain.json written by `qpm2 restore`) and CMake.
# Include before project() so that the NDK toolchain is picked up, then call
# qpm2_link_dependencies(<target>) once the target exists.
include_guard(GLOBAL)

file(READ "${CMAKE_CURRENT_SOURCE_DIR}/qpm2.json" QPM2_CONFIG)
string(JSON MOD_ID GET "${QPM2_CONFIG}" id)
string(JSON MOD_VERSION GET "${QPM2_CONFIG}" version)

# build/lib<name>.so -> <name>
string(JSON _out_binary GET "${QPM2_CONFIG}" workspace outBinaries 0)
get_filename_component(COMPILE_ID "${_out_binary}" NAME_WE)
string(REGEX REPLACE "^lib" "" COMPILE_ID "${COMPILE_ID}")

set(SHARED_DIR "${CMAKE_CURRENT_SOURCE_DIR}/shared")
set(EXTERN_DIR "${CMAKE_CURRENT_SOURCE_DIR}/extern")

if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/ndkpath.txt")
    file(STRINGS "${CMAKE_CURRENT_SOURCE_DIR}/ndkpath.txt" _ndk_path LIMIT_COUNT 1)
elseif(DEFINED ENV{ANDROID_NDK_HOME})
    set(_ndk_path "$ENV{ANDROID_NDK_HOME}")
else()
    message(FATAL_ERROR "No NDK found: run `qpm2 ndk resolve` or set ANDROID_NDK_HOME")
endif()
file(TO_CMAKE_PATH "${_ndk_path}" _ndk_path)

set(ANDROID_PLATFORM 24)
set(ANDROID_ABI arm64-v8a)
set(ANDROID_STL c++_static)
set(ANDROID_USE_LEGACY_TOOLCHAIN_FILE OFF)
set(CMAKE_TOOLCHAIN_FILE "${_ndk_path}/build/cmake/android.toolchain.cmake")

macro(RECURSE_FILES output glob)
    file(GLOB_RECURSE ${output} CONFIGURE_DEPENDS ${glob})
endmacro()

# Reads the JSON string array at the given path into a list. A missing array gives an empty list.
function(_qpm2_json_list output json)
    set(_result)
    string(JSON _length ERROR_VARIABLE _error LENGTH "${json}" ${ARGN})
    if(NOT _error AND _length GREATER 0)
        math(EXPR _last "${_length} - 1")
        foreach(_i RANGE ${_last})
            string(JSON _value GET "${json}" ${ARGN} ${_i})
            list(APPEND _result "${_value}")
        endforeach()
    endif()
    set(${output} "${_result}" PARENT_SCOPE)
endfunction()

function(qpm2_link_dependencies target)
    set(_file "${CMAKE_CURRENT_SOURCE_DIR}/toolchain.json")
    if(NOT EXISTS "${_file}")
        message(FATAL_ERROR "${_file} not found: run `qpm2 restore`")
    endif()
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${_file}")
    file(READ "${_file}" _toolchain)

    _qpm2_json_list(_includes "${_toolchain}" compileOptions includePaths)
    _qpm2_json_list(_system_includes "${_toolchain}" compileOptions systemIncludes)
    _qpm2_json_list(_cpp_flags "${_toolchain}" compileOptions cppFlags)
    _qpm2_json_list(_c_flags "${_toolchain}" compileOptions cFlags)
    list(TRANSFORM _includes PREPEND "${CMAKE_CURRENT_SOURCE_DIR}/")
    list(TRANSFORM _system_includes PREPEND "${CMAKE_CURRENT_SOURCE_DIR}/")

    # Dependency headers are <package>/<header>. They are system includes to keep their warnings out.
    target_include_directories(${target} SYSTEM PRIVATE
        "${EXTERN_DIR}/includes" ${_includes} ${_system_includes})
    target_compile_options(${target} PRIVATE
        "$<$<COMPILE_LANGUAGE:CXX>:${_cpp_flags}>"
        "$<$<COMPILE_LANGUAGE:C>:${_c_flags}>")

    # toolchain.json also lists transitive binaries. Only link what qpm2.json asks for, so that
    # the mod does not get a hard load-time dependency on something it never uses.
    foreach(_section dependencies devDependencies)
        string(JSON _count ERROR_VARIABLE _error LENGTH "${QPM2_CONFIG}" ${_section})
        if(_error OR _count EQUAL 0)
            continue()
        endif()
        math(EXPR _last "${_count} - 1")
        foreach(_i RANGE ${_last})
            string(JSON _id MEMBER "${QPM2_CONFIG}" ${_section} ${_i})
            _qpm2_json_list(_binaries "${_toolchain}" linkedBinaries "${_id}")
            foreach(_binary IN LISTS _binaries)
                target_link_libraries(${target} PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/${_binary}")
            endforeach()
        endforeach()
    endforeach()
endfunction()
