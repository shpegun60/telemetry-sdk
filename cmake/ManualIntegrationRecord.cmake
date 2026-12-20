# What a project without CMake needs, recorded where CMake builds the components.
# Included by Modules.cmake; ManualIntegration.cmake turns the record into files. MIT.
#
# Two facts are recorded per component, and both come from the calls that make
# the CMake target, so a component cannot be changed in one place only:
#   - the include root a staged header set has in the source tree, taken from
#     the same telemetry_header(s) call that stages it;
#   - the source files its target compiles, taken from the target itself.

# The include root of a staged header set in the source tree: `path` (relative to
# the SDK root) minus the `prefix` the header has under the staged include
# directory. lib/telemetry + telemetry -> lib; lib/magic_enum/magic_enum.hpp +
# magic_enum.hpp -> lib/magic_enum.
function(_telemetry_manual_include_root module path prefix)
    if(path STREQUAL prefix)
        set(_root ".")
    elseif(path MATCHES "^(.+)/${prefix}$")
        set(_root "${CMAKE_MATCH_1}")
    else()
        message(FATAL_ERROR "Manual integration: ${path} does not end with its staged name ${prefix} (${module})")
    endif()
    set_property(GLOBAL APPEND PROPERTY TELEMETRY_MI_INCLUDES_${module} "${_root}")
endfunction()

# The compiled sources of a target, relative to the SDK root. A source outside
# the tree (the COBS checkout of the Qt serial transport) is recorded as such:
# that component is for a computer, not a microcontroller.
function(_telemetry_manual_record_sources module target)
    get_target_property(_type ${target} TYPE)
    if(_type STREQUAL "INTERFACE_LIBRARY")
        return()
    endif()
    get_target_property(_sources ${target} SOURCES)
    foreach(_source IN LISTS _sources)
        if(NOT _source MATCHES "\\.(c|cc|cpp|cxx)$")
            continue()
        endif()
        if(IS_ABSOLUTE "${_source}")
            file(RELATIVE_PATH _relative "${PROJECT_SOURCE_DIR}" "${_source}")
            if(_relative MATCHES "^\\.\\.")
                set_property(GLOBAL APPEND PROPERTY TELEMETRY_MI_EXTERNAL_${module} "${_source}")
                continue()
            endif()
            set(_source "${_relative}")
        endif()
        set_property(GLOBAL APPEND PROPERTY TELEMETRY_MI_SOURCES_${module} "${_source}")
    endforeach()
endfunction()
