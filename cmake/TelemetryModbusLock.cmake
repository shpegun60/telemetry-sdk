# The Modbus map's optional lock (doc/ModbusMap.md, MB-1b). MIT.
#
#   telemetry_modbus_lock(<target> [LOCK <file>] [CHECK])
#
# After <target> links, tools/modbus_map/modbus_map.py records the lock from
# the image it built: telemetry_modbus_lock.hpp beside the target's sources
# unless LOCK names it. The lock trails the build by one step, which is
# harmless: build N serves the old lock plus the appended values, the record
# writes exactly that, and build N+1 serves the same addresses. With CHECK it
# changes nothing and fails the build when the lock would change - for a
# Release build or CI. Python 3.10 or newer; the standard library only.
include_guard(GLOBAL)

# The tool: in the source tree beside cmake/, or installed under share/.
foreach(_telemetry_tool_candidate
        "${CMAKE_CURRENT_LIST_DIR}/../tools/modbus_map/modbus_map.py"
        "${CMAKE_CURRENT_LIST_DIR}/../../../share/telemetry/tools/modbus_map/modbus_map.py")
    if(EXISTS "${_telemetry_tool_candidate}")
        get_filename_component(TELEMETRY_MODBUS_MAP_TOOL "${_telemetry_tool_candidate}" ABSOLUTE)
        break()
    endif()
endforeach()
unset(_telemetry_tool_candidate)

function(telemetry_modbus_lock target)
    cmake_parse_arguments(PARSE_ARGV 1 _lock "CHECK" "LOCK" "")
    if(_lock_UNPARSED_ARGUMENTS)
        message(FATAL_ERROR "telemetry_modbus_lock: unknown arguments ${_lock_UNPARSED_ARGUMENTS}")
    endif()
    if(NOT TARGET ${target})
        message(FATAL_ERROR "telemetry_modbus_lock: ${target} is not a target")
    endif()
    if(NOT TELEMETRY_MODBUS_MAP_TOOL)
        message(FATAL_ERROR "telemetry_modbus_lock: tools/modbus_map/modbus_map.py was not found beside the SDK")
    endif()
    if(NOT _lock_LOCK)
        get_target_property(_source ${target} SOURCE_DIR)
        set(_lock_LOCK "${_source}/telemetry_modbus_lock.hpp")
    endif()
    find_package(Python3 3.10 REQUIRED COMPONENTS Interpreter)
    set(_command record)
    if(_lock_CHECK)
        set(_command check)
    endif()
    add_custom_command(TARGET ${target} POST_BUILD
        COMMAND Python3::Interpreter -B "${TELEMETRY_MODBUS_MAP_TOOL}" ${_command} "$<TARGET_FILE:${target}>"
                --lock "${_lock_LOCK}"
        COMMENT "modbus_map.py ${_command} ${_lock_LOCK}"
        VERBATIM)
endfunction()
