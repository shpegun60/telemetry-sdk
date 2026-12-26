# The types of the device a program is for, made by the build from the device's description. MIT.
#
#   telemetry_device_types(<target> [FOLDER <folder>] [NAME <name>])
#
# FOLDER is `device` beside the CMakeLists.txt when it is not said. A description in it,
# device/descriptor.bin, gives the program <target>::Device in <target>/Device.hpp, and from then
# on every connection of a ConnectionSession is compared with it. Several devices have a folder
# each, device/kitchen/descriptor.bin, and give kitchen::Device; they may also have a call each,
# FOLDER device/kitchen. NAME calls the one set of a folder otherwise. Without a description the
# program uses its device by name: nothing is made, and nothing is asked for.
#
# The types stand in the build folder and are made anew when the description changes. That
# takes Python 3.10 or newer, no device and no network. The build also holds the names in the
# program's QML, C++ and JavaScript files against the description (<target>_names): warnings.
# The line goes after the one that makes the target. Where another command has it in it already, it
# may be written once more: one description under one name is taken once. May still change.
include_guard(GLOBAL)

function(telemetry_device_types target)
    cmake_parse_arguments(PARSE_ARGV 1 _types "" "FOLDER;NAME" "")
    set(_call "telemetry_device_types(${target})")
    if(_types_UNPARSED_ARGUMENTS OR _types_KEYWORDS_MISSING_VALUES)
        message(FATAL_ERROR "${_call}: not understood: ${_types_UNPARSED_ARGUMENTS}${_types_KEYWORDS_MISSING_VALUES}. "
            "It takes: telemetry_device_types(${target} FOLDER device NAME ${target})")
    endif()
    if(NOT TARGET ${target})
        message(FATAL_ERROR "${_call}: there is no such target yet. The line goes after qt_add_executable(${target} ...)")
    endif()
    get_target_property(_directory ${target} SOURCE_DIR)
    get_target_property(_kind ${target} TYPE)
    if(NOT _directory STREQUAL CMAKE_CURRENT_SOURCE_DIR OR _kind STREQUAL "INTERFACE_LIBRARY")
        message(FATAL_ERROR "${_call}: the line goes into the CMakeLists.txt that makes ${target}, "
            "a program or a library with sources of its own")
    endif()
    if(NOT _types_FOLDER)
        set(_types_FOLDER device)
    endif()
    cmake_path(ABSOLUTE_PATH _types_FOLDER BASE_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}" NORMALIZE OUTPUT_VARIABLE _folder)
    string(REGEX REPLACE "/$" "" _folder "${_folder}")
    # Looked for again at every build: put in or taken away, the project configures itself.
    file(GLOB _found CONFIGURE_DEPENDS "${_folder}/descriptor.bin" "${_folder}/*/descriptor.bin")
    if(NOT _found)
        message(STATUS "${target}: no ${_types_FOLDER}/descriptor.bin, so values are used by name")
        return()
    endif()
    list(LENGTH _found _count)
    list(GET _found 0 _first)
    if(_types_NAME AND _count GREATER 1)
        message(FATAL_ERROR "${_call}: NAME is for one description, and ${_folder} has ${_count}. "
            "Each is called after its own folder")
    endif()
    if(NOT TARGET Telemetry::qt_connection)
        message(FATAL_ERROR "${_call}: the types are used over a connection of the SDK, and it was not looked for: "
            "find_package(Telemetry REQUIRED COMPONENTS qt_connection)")
    endif()

    get_property(_generator GLOBAL PROPERTY TELEMETRY_CODE_GENERATOR)
    if(NOT EXISTS "${_generator}/__main__.py")
        message(FATAL_ERROR "${_call}: the SDK here has no code generator, ${_generator}. "
            "Take the SDK's folder whole, with its tools, and install it again")
    endif()
    find_package(Python3 3.10 QUIET COMPONENTS Interpreter)
    if(NOT Python3_Interpreter_FOUND)
        message(FATAL_ERROR "The types of the device are made from ${_first} with Python 3.10 or newer, and none was "
            "found.\n"
            "Install it from https://www.python.org/downloads/ and configure again; or say where it is: "
            "-DPython3_EXECUTABLE=<path>.\n"
            "Or build without types, with the values used by name: take ${_folder} out of the project. C++ that "
            "includes a Device.hpp needs the types; all the rest works as it is.")
    endif()

    file(GLOB _parts CONFIGURE_DEPENDS "${_generator}/*.py" "${_generator}/generators/*.py")
    foreach(_descriptor IN LISTS _found)
        cmake_path(GET _descriptor PARENT_PATH _place)
        # A set is called after the folder of its description; `device` itself says nothing.
        cmake_path(GET _place FILENAME _wanted)
        if(_types_NAME)
            set(_wanted "${_types_NAME}")
        elseif(_place STREQUAL _folder AND _wanted STREQUAL "device")
            set(_wanted "${target}")
        endif()
        # A namespace in C++: letters, numbers and single underscores.
        string(REGEX REPLACE "[^A-Za-z0-9]+" "_" _name "${_wanted}")
        string(REGEX REPLACE "^_|_$" "" _name "${_name}")
        if(_name MATCHES "^[0-9]")
            string(PREPEND _name "device_")
        endif()
        if(_name STREQUAL "" OR (_types_NAME AND NOT _name STREQUAL _types_NAME))
            message(FATAL_ERROR "${_call}: \"${_wanted}\" cannot be the name of a set of types. Letters, numbers and "
                "single underscores can, with a letter first")
        endif()
        _telemetry_device_types_set(${target} "${_name}" "${_descriptor}")
    endforeach()
endfunction()

# One set: the command that makes it, the description as a part of the program, and the folder
# the headers are found in.
function(_telemetry_device_types_set target name descriptor)
    get_property(_sets TARGET ${target} PROPERTY TELEMETRY_DEVICE_TYPES)
    foreach(_set IN LISTS _sets)
        if(_set MATCHES "^${name}=(.*)$")
            if("${CMAKE_MATCH_1}" STREQUAL "${descriptor}")
                return()
            endif()
            message(FATAL_ERROR "telemetry_device_types(${target}): two sets of types would be called ${name}, of "
                "${CMAKE_MATCH_1} and of ${descriptor}. Give one of the folders another name, or say NAME")
        endif()
    endforeach()
    set_property(TARGET ${target} APPEND PROPERTY TELEMETRY_DEVICE_TYPES "${name}=${descriptor}")
    message(STATUS "${target}: types ${name}::Device from ${descriptor}")

    # The generator's folder, and beside it what is not its own.
    set(_out "${CMAKE_CURRENT_BINARY_DIR}/telemetry-types/${target}/${name}")
    set(_cpp "${_out}/cpp/${name}")
    set(_made "${_cpp}/Device.hpp" "${_cpp}/Description.cpp")
    add_custom_command(OUTPUT ${_made}
        BYPRODUCTS "${_cpp}/Codec.hpp" "${_cpp}/Endpoints.hpp" "${_cpp}/Schema.hpp" "${_cpp}/Types.hpp"
        COMMAND "${Python3_EXECUTABLE}" -B -I "${_generator}" generate "${descriptor}" --targets cpp --qt-session
            --namespace "${name}" --output "${_out}" --keep-changed
        # What did not change is left as it is by the generator, and has to be newer than the description.
        COMMAND "${CMAKE_COMMAND}" -E touch ${_made}
        DEPENDS "${descriptor}" ${_parts}
        COMMENT "Types of the device: ${name}" VERBATIM)

    # The path of the project's file goes into a program that is worked on, and into no other. In a
    # file, since a command line may not keep every letter of it.
    string(REPLACE "\\" "\\\\" _path "${descriptor}")
    string(REPLACE "\"" "\\\"" _path "${_path}")
    file(GENERATE OUTPUT "${_out}.$<CONFIG>/ProjectFile.hpp"
        CONTENT "$<$<CONFIG:Debug>:#define TELEMETRY_TYPES_SOURCE \"${_path}\">\n")

    # The description as a part of the program. Of a library with types this is not a matter of course:
    # the linker takes out of it what is called, and nothing calls the description of a program that
    # works by name. Without it a connection would be compared with nothing, so:
    # - whoever links the library gets the object itself. It is a thing to link, not a source: CMake
    #   hands that on through every link, a PRIVATE one as well;
    # - it is in the library too, and Device.hpp calls it. Typed code that is linked in another way
    #   takes it along, or does not link;
    # - the code of the library knows that it was built with types (TELEMETRY_DEVICE_TYPES). If they are
    #   in no program all the same, the first connection is refused and says why.
    set(_description "${target}_${name}_types")
    add_library(${_description} OBJECT ${_made})
    set_target_properties(${_description} PROPERTIES AUTOMOC OFF AUTOUIC OFF AUTORCC OFF
        POSITION_INDEPENDENT_CODE ON UNITY_BUILD OFF)
    target_link_libraries(${_description} PRIVATE Telemetry::qt_connection)
    target_include_directories(${_description} PRIVATE "${_out}.$<CONFIG>")
    add_dependencies(${target} ${_description})
    get_target_property(_kind ${target} TYPE)
    if(_kind STREQUAL "OBJECT_LIBRARY")
        # Its objects are those it compiles itself.
        target_sources(${target} PRIVATE "${_cpp}/Description.cpp")
        set_source_files_properties("${_cpp}/Description.cpp" PROPERTIES SKIP_AUTOGEN ON
            SKIP_UNITY_BUILD_INCLUSION ON SKIP_PRECOMPILE_HEADERS ON INCLUDE_DIRECTORIES "${_out}.$<CONFIG>")
    else()
        target_sources(${target} PRIVATE "$<TARGET_OBJECTS:${_description}>")
    endif()
    if(_kind STREQUAL "STATIC_LIBRARY")
        # As a property: target_link_libraries() would ask the project for the keywords as well.
        set_property(TARGET ${target} APPEND PROPERTY
            INTERFACE_LINK_LIBRARIES "$<BUILD_INTERFACE:$<TARGET_OBJECTS:${_description}>>")
    endif()
    if(_kind STREQUAL "EXECUTABLE")
        target_compile_definitions(${target} PRIVATE TELEMETRY_DEVICE_TYPES)
    else()
        target_compile_definitions(${target} PUBLIC TELEMETRY_DEVICE_TYPES)
    endif()
    # As a system folder: a warning in what nobody can edit is of no use.
    if(_kind STREQUAL "EXECUTABLE")
        target_include_directories(${target} SYSTEM PRIVATE "${_out}/cpp")
    else()
        target_include_directories(${target} SYSTEM PUBLIC "$<BUILD_INTERFACE:${_out}/cpp>")
    endif()

    if(NOT _kind STREQUAL "OBJECT_LIBRARY")
        # The description of the last program that was built, for what is otherwise in the next.
        add_custom_command(TARGET ${target} POST_BUILD
            COMMAND "${CMAKE_COMMAND}" -E copy_if_different "${descriptor}" "${_out}.last.bin" VERBATIM)
    endif()
    if(NOT _sets)
        # Files may join the target below this line.
        cmake_language(EVAL CODE "cmake_language(DEFER CALL _telemetry_device_types_names [[${target}]])")
    endif()
endfunction()

# The program's own files held against the descriptions, before it is linked: when one of them
# changed, and at every build while there is a changed value to tell of (names_in_code.py).
function(_telemetry_device_types_names target)
    set(_place "${CMAKE_CURRENT_BINARY_DIR}/telemetry-types/${target}")
    set(_stamp "${_place}/names.stamp")
    set(_list "stamp\t${_stamp}\n")
    set(_descriptors "")
    get_property(_sets TARGET ${target} PROPERTY TELEMETRY_DEVICE_TYPES)
    foreach(_set IN LISTS _sets)
        string(REGEX MATCH "^([^=]+)=(.*)$" _unused "${_set}")
        string(APPEND _list "types\t${CMAKE_MATCH_1}\t${CMAKE_MATCH_2}\t${_place}/${CMAKE_MATCH_1}.last.bin\n")
        list(APPEND _descriptors "${CMAKE_MATCH_2}")
    endforeach()
    get_target_property(_qml ${target} QT_QML_MODULE_QML_FILES)
    get_target_property(_sources ${target} SOURCES)
    set(_files "")
    foreach(_file IN LISTS _qml _sources)
        if(NOT _file MATCHES "\\.(qml|js|mjs|c\\+\\+|cc|cpp|cxx|h|hh|hpp|hxx|ipp|inl)$" OR _file MATCHES "\\$<")
            continue()
        endif()
        cmake_path(ABSOLUTE_PATH _file BASE_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}" NORMALIZE)
        cmake_path(IS_PREFIX CMAKE_CURRENT_BINARY_DIR "${_file}" NORMALIZE _generated)
        if(NOT _generated AND NOT _file IN_LIST _files)
            list(APPEND _files "${_file}")
            string(APPEND _list "file\t${_file}\n")
        endif()
    endforeach()
    file(GENERATE OUTPUT "${_place}/names.txt" CONTENT "${_list}")
    get_property(_generator GLOBAL PROPERTY TELEMETRY_CODE_GENERATOR)
    find_package(Python3 3.10 QUIET COMPONENTS Interpreter)
    file(GLOB _parts "${_generator}/*.py" "${_generator}/generators/*.py")
    add_custom_command(OUTPUT "${_stamp}"
        COMMAND "${Python3_EXECUTABLE}" -B -I "${_generator}" names "${_place}/names.txt"
        DEPENDS ${_descriptors} ${_files} "${_place}/names.txt" ${_parts}
        COMMENT "Names of the device in ${target}" VERBATIM)
    add_custom_target(${target}_names DEPENDS "${_stamp}")
    add_dependencies(${target} ${target}_names)
endfunction()
