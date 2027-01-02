# Module-specific include roots also apply to in-tree builds. MIT.
set(_telemetry_modules delegate common reflection codec core runtime resource resource_protocol wire
    client dynamic_client inspector workbench files_client files_workbench resource_adapter values_reader
    encoded_server batch_server rpc_server rpc_sessions tcp_wire tcp_server tcp_encoded_profile device_server modbus_server
    encoded_backend rpc_client rpc_backend link tcp_link
    qt_transport qt_serial_transport qt_tcp_transport qt_connection qt_device_server device host)
# Names a component had before it was folded into another one. A name here still
# works in TELEMETRY_COMPONENTS and in find_package(Telemetry COMPONENTS ...), and
# Telemetry::<old> is the same target as Telemetry::<new>. Nothing else uses them.
set(_telemetry_legacy
    read_many_client=dynamic_client batch_client=dynamic_client
    read_many_static_client=client batch_static_client=client
    read_many_workbench=workbench batch_workbench=workbench
    resource_wire=resource encoded_wire=wire rpc_wire=wire identity_wire=wire modbus_wire=wire values_wire=wire)
set(_telemetry_selected "")
foreach(_requested IN LISTS TELEMETRY_COMPONENTS)
    set(_canonical "${_requested}")
    foreach(_pair IN LISTS _telemetry_legacy)
        string(REGEX MATCH "^([a-z_]+)=([a-z_]+)$" _unused "${_pair}")
        if(_requested STREQUAL CMAKE_MATCH_1)
            set(_canonical "${CMAKE_MATCH_2}")
        endif()
    endforeach()
    list(APPEND _telemetry_selected "${_canonical}")
endforeach()
list(REMOVE_DUPLICATES _telemetry_selected)
set(_telemetry_deps_common delegate)
set(_telemetry_deps_codec common reflection)
set(_telemetry_deps_core common reflection)
# resource_wire (Wire.hpp, Packets.hpp) is part of resource: header-only, no code.
set(_telemetry_deps_resource_protocol resource)
# Typed ReadMany and Mixed Batch (header-only) are part of client; the TEQ1 wire is header-only too.
set(_telemetry_deps_client common wire)
# The runtime client, with its ReadMany and Mixed Batch and the Watch by paths.
set(_telemetry_deps_dynamic_client runtime client)
set(_telemetry_deps_inspector dynamic_client)
# The Workbench with its ReadMany and Mixed Batch bridges, over the one FIFO.
set(_telemetry_deps_workbench inspector)
# The files bridge stays apart: it needs files_client and so the Resource headers.
set(_telemetry_deps_files_workbench files_client workbench)
set(_telemetry_deps_batch_server core wire encoded_server)
set(_telemetry_deps_tcp_encoded_profile tcp_server batch_server)
set(_telemetry_deps_device_server tcp_encoded_profile resource_adapter)
# The Modbus server over a map of a Model, and its modbus.bin (doc/ModbusMap.md).
set(_telemetry_deps_modbus_server core resource)
set(_telemetry_deps_resource_adapter core resource wire)
set(_telemetry_deps_values_reader runtime wire)
set(_telemetry_deps_encoded_server core wire)
set(_telemetry_deps_rpc_server core resource wire)
set(_telemetry_deps_rpc_sessions rpc_server resource_protocol)
set(_telemetry_deps_encoded_backend client wire)
set(_telemetry_deps_rpc_client codec resource wire)
set(_telemetry_deps_rpc_backend client rpc_client)
set(_telemetry_deps_tcp_wire resource wire)
set(_telemetry_deps_tcp_server encoded_server resource_protocol tcp_wire)
set(_telemetry_deps_files_client client resource wire)
set(_telemetry_deps_link resource)
set(_telemetry_deps_tcp_link link tcp_wire)
set(_telemetry_deps_qt_transport client resource wire link files_client)
set(_telemetry_deps_qt_serial_transport qt_transport)
set(_telemetry_deps_qt_tcp_transport qt_transport tcp_link)
# A device served from a computer: DeviceServer and the TCP port in front of it.
set(_telemetry_deps_qt_device_server device_server)
# The two sets a newcomer asks for: a device on DeviceServer, and a portable
# C++ host without Qt. Each brings everything it needs and one header.
set(_telemetry_deps_device device_server)
set(_telemetry_deps_host encoded_backend dynamic_client files_client)
set(_telemetry_deps_qt_connection qt_tcp_transport workbench files_workbench encoded_backend values_reader)
foreach(_pass RANGE 1 8)
    foreach(_module IN LISTS _telemetry_selected)
        if(NOT _module IN_LIST _telemetry_modules)
            message(FATAL_ERROR "Unknown Telemetry component: ${_module}")
        endif()
        list(APPEND _telemetry_selected ${_telemetry_deps_${_module}})
    endforeach()
    list(REMOVE_DUPLICATES _telemetry_selected)
endforeach()

# Host transports are explicit opt-ins. Portable component selection never looks
# for Qt or a COBS checkout, even when both are available on the build machine.
if(qt_transport IN_LIST _telemetry_selected)
    find_package(Qt6 6.12 REQUIRED COMPONENTS Core)
endif()
if(qt_tcp_transport IN_LIST _telemetry_selected OR qt_device_server IN_LIST _telemetry_selected)
    find_package(Qt6 6.12 REQUIRED COMPONENTS Network)
endif()
if(qt_serial_transport IN_LIST _telemetry_selected)
    find_package(Qt6 6.12 REQUIRED COMPONENTS SerialPort)
    # A project may set COBS_ROOT as an ordinary variable before add_subdirectory(). Without this policy (CMake
    # 3.21) making the cache entry would drop that variable, and the empty entry would stand in its place.
    if(POLICY CMP0126)
        cmake_policy(SET CMP0126 NEW)
    endif()
    set(COBS_ROOT "" CACHE PATH "COBS source checkout used privately by the optional serial transport")
    foreach(_file src/cobs/Cobs.h src/cobs/Encoder.cpp src/cobs/Decoder.cpp LICENSE)
        if(NOT EXISTS "${COBS_ROOT}/${_file}")
            message(FATAL_ERROR "qt_serial_transport requires COBS_ROOT with ${_file}")
        endif()
    endforeach()
endif()

# Resolve existing ancestors too: REAL_PATH alone leaves a missing leaf's
# intermediate symlinks unresolved. Use the same guard during installation.
set(_telemetry_path_guard [=[
# These functions also run in CMake's generated install script. Capture modern
# empty-list semantics locally instead of inheriting that script's old policy.
cmake_policy(PUSH)
cmake_policy(SET CMP0007 NEW)
# Translate supported Windows link names without consulting a remote filesystem.
function(_telemetry_windows_link_target link parent result)
    string(REPLACE "\\" "/" _link "${link}")
    string(SUBSTRING "${_link}" 0 4 _lead)
    if(_lead STREQUAL "/??/" OR _lead STREQUAL "//?/")
        string(SUBSTRING "${_link}" 4 -1 _link)
        if(_link MATCHES "^UNC/")
            string(SUBSTRING "${_link}" 4 -1 _link)
            set(_link "//${_link}")
        elseif(NOT _link MATCHES "^[A-Za-z]:/")
            message(FATAL_ERROR "Module output must stay inside its owning directory; unsupported NT link target: ${link}")
        endif()
    elseif(_link MATCHES "^//[.]/" OR _link MATCHES "^[A-Za-z]:($|[^/])" OR
           (_link MATCHES "^/" AND NOT _link MATCHES "^//[^/]+/[^/]+"))
        message(FATAL_ERROR "Module output must stay inside its owning directory; unsupported link target: ${link}")
    endif()
    cmake_path(SET _link NORMALIZE "${_link}")
    cmake_path(ABSOLUTE_PATH _link BASE_DIRECTORY "${parent}" NORMALIZE OUTPUT_VARIABLE _resolved)
    set(${result} "${_resolved}" PARENT_SCOPE)
endfunction()

# CMake REAL_PATH does not expand Windows directory junctions on every supported
# host. Expand each link component explicitly, including before an existing leaf.
function(_telemetry_windows_links path result)
    cmake_path(SET _pending NORMALIZE "${path}")
    cmake_path(ABSOLUTE_PATH _pending NORMALIZE)
    set(_seen "")
    foreach(_expansion RANGE 0 63)
        list(FIND _seen "${_pending}" _previous)
        if(NOT _previous EQUAL -1 OR _pending MATCHES ";")
            message(FATAL_ERROR "Module output must stay inside its owning directory; cyclic or unsupported link path: ${path}")
        endif()
        list(APPEND _seen "${_pending}")
        cmake_path(GET _pending ROOT_PATH _prefix)
        cmake_path(GET _pending RELATIVE_PART _tail)
        string(REPLACE "/" ";" _components "${_tail}")
        set(_restart FALSE)
        while(NOT "${_components}" STREQUAL "")
            list(POP_FRONT _components _component)
            set(_parent "${_prefix}")
            cmake_path(APPEND _prefix "${_component}")
            if(IS_SYMLINK "${_prefix}")
                if(NOT EXISTS "${_prefix}")
                    message(FATAL_ERROR "Module output must stay inside its owning directory; dangling or cyclic link: ${_prefix}")
                endif()
                file(READ_SYMLINK "${_prefix}" _link)
                _telemetry_windows_link_target("${_link}" "${_parent}" _pending)
                foreach(_remaining IN LISTS _components)
                    cmake_path(APPEND _pending "${_remaining}")
                endforeach()
                set(_restart TRUE)
                break()
            endif()
        endwhile()
        if(NOT _restart)
            set(${result} "${_pending}" PARENT_SCOPE)
            return()
        endif()
    endforeach()
    message(FATAL_ERROR "Module output must stay inside its owning directory; too many link expansions: ${path}")
endfunction()

function(_telemetry_real_output path result)
    if(CMAKE_HOST_WIN32)
        _telemetry_windows_links("${path}" path)
    endif()
    cmake_path(ABSOLUTE_PATH path NORMALIZE OUTPUT_VARIABLE _ancestor)
    cmake_path(GET _ancestor ROOT_PATH _root)
    if(NOT _ancestor STREQUAL _root)
        string(REGEX REPLACE "/+$" "" _ancestor "${_ancestor}")
    endif()
    set(_suffix "")
    while(NOT EXISTS "${_ancestor}")
        if(IS_SYMLINK "${_ancestor}")
            message(FATAL_ERROR "Module output must stay inside its owning directory; dangling symlink: ${_ancestor}")
        endif()
        get_filename_component(_name "${_ancestor}" NAME)
        get_filename_component(_parent "${_ancestor}" DIRECTORY)
        if(_parent STREQUAL _ancestor)
            message(FATAL_ERROR "Cannot resolve module output directory: ${path}")
        endif()
        set(_suffix "/${_name}${_suffix}")
        set(_ancestor "${_parent}")
    endwhile()
    file(REAL_PATH "${_ancestor}" _resolved)
    set(${result} "${_resolved}${_suffix}" PARENT_SCOPE)
endfunction()

function(_telemetry_require_owned_path owner target description)
    _telemetry_real_output("${owner}" _owner_real)
    _telemetry_real_output("${target}" _target_real)
    cmake_path(IS_PREFIX _owner_real "${_target_real}" NORMALIZE _inside)
    if(NOT _inside OR _target_real STREQUAL _owner_real)
        message(FATAL_ERROR "${description} must stay inside its owning directory: ${owner}")
    endif()
endfunction()
cmake_policy(POP)
]=])
cmake_language(EVAL CODE "${_telemetry_path_guard}")
# CMake's generated preamble strips a trailing slash, including from root
# prefixes. Restore those sentinels before normalizing the actual variables
# consumed by every subsequent cleanup, file(INSTALL), export and license rule.
install(CODE [=[
    # Telemetry install-path normalization begin.
    if(CMAKE_INSTALL_PREFIX STREQUAL "")
        set(CMAKE_INSTALL_PREFIX "/")
    elseif(CMAKE_HOST_WIN32 AND CMAKE_INSTALL_PREFIX MATCHES "^[A-Za-z]:$")
        string(APPEND CMAKE_INSTALL_PREFIX "/")
    endif()
    cmake_path(SET CMAKE_INSTALL_PREFIX NORMALIZE "${CMAKE_INSTALL_PREFIX}")
    cmake_path(ABSOLUTE_PATH CMAKE_INSTALL_PREFIX NORMALIZE)
    # file(INSTALL) appends its own slash. Keep CMake's root representation
    # after normalization, otherwise "/" plus "/include" becomes a network path.
    string(REGEX REPLACE "/$" "" CMAKE_INSTALL_PREFIX "${CMAKE_INSTALL_PREFIX}")
    if(NOT "$ENV{DESTDIR}" STREQUAL "")
        cmake_path(SET _telemetry_destdir NORMALIZE "$ENV{DESTDIR}")
        cmake_path(ABSOLUTE_PATH _telemetry_destdir NORMALIZE)
        set(ENV{DESTDIR} "${_telemetry_destdir}")
    endif()
    # Telemetry install-path normalization end.
]=])
install(CODE "${_telemetry_path_guard}")

# What a project without CMake needs is read from the same calls that build
# the CMake targets: the include root a staged header set has in the source
# tree, and the sources a target compiles (ManualIntegration.cmake writes it).
include("${CMAKE_CURRENT_LIST_DIR}/ManualIntegrationRecord.cmake")

# The stage is made anew by every run of CMake, out of copies that are kept beside it: a
# header there has the time at which this build first saw its content. So nothing is built
# again that has not changed, and what has changed is, whatever time its file has: one
# unpacked from an archive has the time of its release, older than the objects of a project.
# Another version of the SDK starts with no copies, so all of it is built again, its sources
# too. configure_file() leaves an equal copy alone, and asks for CMake after a header is edited.
set(_telemetry_kept "${CMAKE_CURRENT_BINARY_DIR}/kept")
_telemetry_require_owned_path("${CMAKE_CURRENT_BINARY_DIR}" "${_telemetry_kept}" "Copies of the headers")
file(GLOB _telemetry_other_versions "${_telemetry_kept}/*")
list(REMOVE_ITEM _telemetry_other_versions "${_telemetry_kept}/${PROJECT_VERSION}")
if(_telemetry_other_versions)
    file(REMOVE_RECURSE ${_telemetry_other_versions})
endif()
# A release before 1.2.0, built here in between, made the stage without the copies, and newer
# than they are: they say nothing of its objects, and go.
file(GLOB_RECURSE _telemetry_staged RELATIVE "${CMAKE_CURRENT_BINARY_DIR}/module-headers"
    "${CMAKE_CURRENT_BINARY_DIR}/module-headers/*")
foreach(_name IN LISTS _telemetry_staged)
    set(_copy "${_telemetry_kept}/${PROJECT_VERSION}/${_name}")
    # True for equal times as well.
    if(EXISTS "${_copy}" AND NOT "${_copy}" IS_NEWER_THAN "${CMAKE_CURRENT_BINARY_DIR}/module-headers/${_name}")
        file(REMOVE_RECURSE "${_telemetry_kept}")
        break()
    endif()
endforeach()
function(_telemetry_stage source destination)
    file(RELATIVE_PATH _name "${CMAKE_CURRENT_BINARY_DIR}/module-headers" "${destination}")
    set(_kept "${_telemetry_kept}/${PROJECT_VERSION}/${_name}")
    configure_file("${source}" "${_kept}" COPYONLY)
    get_filename_component(_parent "${destination}" DIRECTORY)
    file(COPY "${_kept}" DESTINATION "${_parent}")
endfunction()

# Copy only a component's public headers; never export the repository's lib root.
# Each is a private source of its target as well: it is not compiled or exported, and
# an IDE shows the header under the module it belongs to, not among CMake's own inputs.
function(telemetry_headers target module prefix source)
    set(_stage "${CMAKE_CURRENT_BINARY_DIR}/module-headers/${module}")
    file(GLOB_RECURSE _headers CONFIGURE_DEPENDS RELATIVE "${source}"
        "${source}/*.hpp" "${source}/*.h")
    foreach(_header IN LISTS _headers)
        if(module STREQUAL "core" AND (_header MATCHES "^runtime/" OR _header STREQUAL "encoded/Batch.hpp"))
            continue()
        endif()
        # The umbrella headers of the device and host components include their own closures;
        # those components install them (below), `core` must not, or they could not compile there.
        if(module STREQUAL "core" AND (_header STREQUAL "Device.hpp" OR _header STREQUAL "Host.hpp"))
            continue()
        endif()
        if(module STREQUAL "resource" AND _header STREQUAL "protocol/Protocol.hpp")
            continue()
        endif()
        _telemetry_stage("${source}/${_header}" "${_stage}/${prefix}/${_header}")
        target_sources(${target} PRIVATE "${source}/${_header}")
    endforeach()
    file(RELATIVE_PATH _source_relative "${PROJECT_SOURCE_DIR}" "${source}")
    _telemetry_manual_include_root(${module} "${_source_relative}" "${prefix}")
    target_include_directories(${target} INTERFACE
        $<BUILD_INTERFACE:${_stage}>
        $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}/telemetry-${module}>)
    install(DIRECTORY "${_stage}/" DESTINATION "${CMAKE_INSTALL_INCLUDEDIR}/telemetry-${module}")
endfunction()

function(telemetry_header target module path relative)
    set(_stage "${CMAKE_CURRENT_BINARY_DIR}/module-headers/${module}")
    _telemetry_stage("${PROJECT_SOURCE_DIR}/${path}" "${_stage}/${relative}")
    target_sources(${target} PRIVATE "${PROJECT_SOURCE_DIR}/${path}")
    _telemetry_manual_include_root(${module} "${path}" "${relative}")
    target_include_directories(${target} INTERFACE
        $<BUILD_INTERFACE:${_stage}>
        $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}/telemetry-${module}>)
    get_filename_component(_relative_parent "${relative}" DIRECTORY)
    install(FILES "${_stage}/${relative}" DESTINATION "${CMAKE_INSTALL_INCLUDEDIR}/telemetry-${module}/${_relative_parent}")
endfunction()

function(telemetry_integration_header target module header)
    telemetry_header(${target} ${module} lib/integration/telemetry/v3/${header} integration/telemetry/v3/${header})
endfunction()

foreach(_module IN LISTS _telemetry_modules)
    if(NOT _module IN_LIST _telemetry_selected)
        continue()
    endif()
    set(_target telemetry_${_module})
    set(_stage "${CMAKE_CURRENT_BINARY_DIR}/module-headers/${_module}")
    get_filename_component(_stage_absolute "${_stage}" ABSOLUTE)
    _telemetry_require_owned_path("${CMAKE_CURRENT_BINARY_DIR}" "${_stage_absolute}" "Module header staging")
    file(REMOVE_RECURSE "${_stage_absolute}")
    # Each module exclusively owns this install subdirectory. An upgrade must
    # not retain removed public headers from an earlier version.
    install(CODE "
        set(_module_prefix \"\$ENV{DESTDIR}\${CMAKE_INSTALL_PREFIX}/\")
        set(_module_headers \"\$ENV{DESTDIR}\${CMAKE_INSTALL_PREFIX}/${CMAKE_INSTALL_INCLUDEDIR}/telemetry-${_module}\")
        cmake_path(ABSOLUTE_PATH _module_prefix NORMALIZE OUTPUT_VARIABLE _module_prefix)
        cmake_path(ABSOLUTE_PATH _module_headers NORMALIZE OUTPUT_VARIABLE _module_headers)
        _telemetry_require_owned_path(\"\${_module_prefix}\" \"\${_module_headers}\" \"Module headers\")
        file(REMOVE_RECURSE \"\${_module_headers}\")
    ")
    if(_module STREQUAL "core")
        add_library(${_target} STATIC lib/telemetry/abi/StructuredAbi.cpp lib/telemetry/model/Adapter.cpp
            lib/telemetry/encoded/ReadMany.cpp)
    elseif(_module STREQUAL "resource_protocol")
        add_library(${_target} STATIC lib/resource/protocol/Protocol.cpp)
    elseif(_module STREQUAL "resource_adapter")
        add_library(${_target} STATIC lib/integration/telemetry/v3/detail/Values.cpp)
    elseif(_module STREQUAL "encoded_server")
        add_library(${_target} STATIC lib/integration/encoded/Dispatcher.cpp
            lib/integration/encoded/ReadManyDispatcher.cpp)
    elseif(_module STREQUAL "batch_server")
        add_library(${_target} STATIC lib/telemetry/encoded/Batch.cpp
            lib/integration/encoded/BatchDispatcher.cpp)
    elseif(_module STREQUAL "rpc_server")
        add_library(${_target} STATIC lib/integration/telemetry/v3/RpcMailbox.cpp)
    elseif(_module STREQUAL "rpc_client")
        add_library(${_target} STATIC lib/client/rpc/RpcClient.cpp)
    elseif(_module STREQUAL "qt_transport")
        add_library(${_target} STATIC lib/integration/qt/DeviceTransport.hpp lib/integration/qt/SessionTransport.hpp lib/integration/qt/Link.hpp
            lib/integration/qt/LinkTransport.cpp lib/integration/qt/LinkTransport.hpp)
        set_target_properties(${_target} PROPERTIES AUTOMOC ON LINKER_LANGUAGE CXX)
        target_link_libraries(${_target} PUBLIC Qt6::Core)
    elseif(_module STREQUAL "qt_serial_transport")
        add_library(${_target} STATIC lib/integration/qt/SerialTransport.cpp lib/integration/qt/SerialLink.cpp
            lib/integration/qt/SerialLink.hpp lib/integration/qt/SerialPort.cpp lib/integration/qt/SerialPort.hpp
            lib/integration/qt/SerialPorts.cpp lib/integration/qt/SerialPorts.hpp
            lib/integration/qt/SerialWords.cpp lib/integration/qt/SerialWords.hpp
            lib/integration/serial/LineFramer.cpp lib/integration/serial/LineFramer.hpp
            lib/integration/serial/CobsFramer.hpp
            "${COBS_ROOT}/src/cobs/Encoder.cpp" "${COBS_ROOT}/src/cobs/Decoder.cpp")
        set_target_properties(${_target} PROPERTIES AUTOMOC ON)
        target_include_directories(${_target} PRIVATE "${COBS_ROOT}/src" "${PROJECT_SOURCE_DIR}/lib/delegate")
        target_link_libraries(${_target} PUBLIC Qt6::SerialPort)
    elseif(_module STREQUAL "qt_tcp_transport")
        add_library(${_target} STATIC lib/integration/qt/TcpTransport.cpp
            lib/integration/qt/TcpTransport.hpp lib/integration/qt/TcpLink.cpp lib/integration/qt/TcpLink.hpp)
        set_target_properties(${_target} PROPERTIES AUTOMOC ON)
        target_link_libraries(${_target} PUBLIC Qt6::Network)
    elseif(_module STREQUAL "qt_device_server")
        add_library(${_target} STATIC lib/integration/qt/DeviceListener.cpp lib/integration/qt/DeviceListener.hpp)
        set_target_properties(${_target} PROPERTIES AUTOMOC ON)
        target_link_libraries(${_target} PUBLIC Qt6::Network)
    elseif(_module STREQUAL "qt_connection")
        add_library(${_target} STATIC lib/integration/qt/ConnectionStorage.cpp
            lib/integration/qt/ConnectionStorage.hpp lib/integration/qt/ConnectionSession.cpp
            lib/integration/qt/ConnectionSession.hpp lib/integration/qt/Values.cpp
            lib/integration/qt/Values.hpp lib/integration/qt/Answer.cpp lib/integration/qt/Answer.hpp
            lib/integration/qt/DescriptionChanges.cpp lib/integration/qt/DescriptionChanges.hpp
            lib/integration/qt/DeviceTypes.cpp lib/integration/qt/DeviceTypes.hpp
            lib/integration/qt/detail/Answering.hpp lib/integration/qt/detail/TypedDevice.hpp)
        set_target_properties(${_target} PROPERTIES AUTOMOC ON)
        target_link_libraries(${_target} PUBLIC Qt6::Core)
    else()
        add_library(${_target} INTERFACE)
    endif()
    set_target_properties(${_target} PROPERTIES EXPORT_NAME ${_module})
    add_library(Telemetry::${_module} ALIAS ${_target})
    foreach(_pair IN LISTS _telemetry_legacy)
        string(REGEX MATCH "^([a-z_]+)=([a-z_]+)$" _unused "${_pair}")
        if(_module STREQUAL CMAKE_MATCH_2)
            add_library(Telemetry::${CMAKE_MATCH_1} ALIAS ${_target})
        endif()
    endforeach()
    target_compile_features(${_target} INTERFACE cxx_std_20)
    foreach(_dependency IN LISTS _telemetry_deps_${_module})
        target_link_libraries(${_target} INTERFACE telemetry_${_dependency})
    endforeach()
    get_target_property(_type ${_target} TYPE)
    if(NOT _type STREQUAL "INTERFACE_LIBRARY")
        target_compile_features(${_target} PRIVATE cxx_std_20)
        # Consume exactly the same public include roots used by downstreams.
        target_include_directories(${_target} PRIVATE $<TARGET_PROPERTY:${_target},INTERFACE_INCLUDE_DIRECTORIES>)
        foreach(_dependency IN LISTS _telemetry_deps_${_module})
            target_link_libraries(${_target} PRIVATE telemetry_${_dependency})
        endforeach()
    endif()
    if(_module MATCHES "^qt_")
        target_compile_definitions(${_target} PRIVATE QT_NO_KEYWORDS QT_NO_FOREACH)
    endif()
    if(_module STREQUAL "delegate")
        telemetry_header(${_target} ${_module} lib/delegate/tiny_delegate.hpp delegate/tiny_delegate.hpp)
    elseif(_module STREQUAL "common")
        telemetry_headers(${_target} ${_module} common "${PROJECT_SOURCE_DIR}/lib/common")
    elseif(_module STREQUAL "reflection")
        telemetry_headers(${_target} ${_module} boost "${PROJECT_SOURCE_DIR}/lib/boost_pfr/include/boost")
        telemetry_header(${_target} ${_module} lib/magic_enum/magic_enum.hpp magic_enum.hpp)
    elseif(_module STREQUAL "core")
        telemetry_headers(${_target} ${_module} telemetry "${PROJECT_SOURCE_DIR}/lib/telemetry")
    elseif(_module STREQUAL "runtime")
        telemetry_headers(${_target} ${_module} telemetry/runtime "${PROJECT_SOURCE_DIR}/lib/telemetry/runtime")
        foreach(_header descriptor/Format.hpp type/WireTypes.hpp)
            telemetry_header(${_target} ${_module} lib/telemetry/${_header} telemetry/${_header})
        endforeach()
    elseif(_module STREQUAL "dynamic_client")
        telemetry_headers(${_target} ${_module} integration/dynamic "${PROJECT_SOURCE_DIR}/lib/integration/dynamic")
        # ReadMany with the Watch by paths, and Mixed Batch: header-only, over the same FIFO.
        foreach(_header read_many/Client.hpp read_many/Watch.hpp batch/Client.hpp)
            telemetry_header(${_target} ${_module} lib/integration/${_header} integration/${_header})
        endforeach()
    elseif(_module STREQUAL "batch_server")
        telemetry_header(${_target} ${_module} lib/telemetry/encoded/Batch.hpp telemetry/encoded/Batch.hpp)
        telemetry_header(${_target} ${_module} lib/integration/encoded/BatchDispatcher.hpp integration/encoded/BatchDispatcher.hpp)
    elseif(_module STREQUAL "inspector")
        telemetry_headers(${_target} ${_module} integration/inspector "${PROJECT_SOURCE_DIR}/lib/integration/inspector")
    elseif(_module STREQUAL "workbench")
        telemetry_headers(${_target} ${_module} integration/workbench "${PROJECT_SOURCE_DIR}/lib/integration/workbench")
        # The bridges that put ReadMany and Mixed Batch on the Workbench's FIFO.
        foreach(_header read_many/Workbench.hpp batch/Workbench.hpp)
            telemetry_header(${_target} ${_module} lib/integration/${_header} integration/${_header})
        endforeach()
    elseif(_module STREQUAL "tcp_server")
        telemetry_header(${_target} ${_module} lib/integration/tcp/Server.hpp integration/tcp/Server.hpp)
        telemetry_header(${_target} ${_module} lib/integration/tcp/ReadManyProfile.hpp integration/tcp/ReadManyProfile.hpp)
    elseif(_module STREQUAL "tcp_encoded_profile")
        telemetry_header(${_target} ${_module} lib/integration/tcp/EncodedProfile.hpp integration/tcp/EncodedProfile.hpp)
    elseif(_module STREQUAL "device_server")
        telemetry_header(${_target} ${_module} lib/integration/tcp/DeviceServer.hpp integration/tcp/DeviceServer.hpp)
    elseif(_module STREQUAL "modbus_server")
        telemetry_headers(${_target} ${_module} integration/modbus "${PROJECT_SOURCE_DIR}/lib/integration/modbus")
        # The optional lock (MB-1b): telemetry_modbus_lock() and the one host
        # tool it runs, with the descriptor parser the tool reads images with.
        include("${CMAKE_CURRENT_LIST_DIR}/TelemetryModbusLock.cmake")
        install(FILES "${CMAKE_CURRENT_LIST_DIR}/TelemetryModbusLock.cmake"
            DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/Telemetry)
        install(FILES tools/modbus_map/modbus_map.py tools/modbus_map/README.md
            DESTINATION ${CMAKE_INSTALL_DATADIR}/telemetry/tools/modbus_map)
        install(FILES tools/telemetry_codegen/parser.py
            DESTINATION ${CMAKE_INSTALL_DATADIR}/telemetry/tools/telemetry_codegen)
    elseif(_module STREQUAL "tcp_wire")
        telemetry_header(${_target} ${_module} lib/integration/tcp/Framing.hpp integration/tcp/Framing.hpp)
    elseif(_module STREQUAL "files_client")
        telemetry_header(${_target} ${_module} lib/integration/files/Client.hpp integration/files/Client.hpp)
        telemetry_header(${_target} ${_module} lib/integration/files/Discovery.hpp integration/files/Discovery.hpp)
        telemetry_header(${_target} ${_module} lib/telemetry/type/WireTypes.hpp telemetry/type/WireTypes.hpp)
        telemetry_header(${_target} ${_module} lib/integration/encoded/Subscriber.hpp integration/encoded/Subscriber.hpp)
        telemetry_header(${_target} ${_module} lib/integration/encoded/ListSubscriber.hpp integration/encoded/ListSubscriber.hpp)
    elseif(_module STREQUAL "files_workbench")
        telemetry_header(${_target} ${_module} lib/integration/files/Workbench.hpp integration/files/Workbench.hpp)
    elseif(_module STREQUAL "link")
        telemetry_header(${_target} ${_module} lib/integration/link/Framer.hpp integration/link/Framer.hpp)
    elseif(_module STREQUAL "tcp_link")
        telemetry_header(${_target} ${_module} lib/integration/tcp/ProfileFramer.hpp integration/tcp/ProfileFramer.hpp)
    elseif(_module STREQUAL "qt_transport")
        foreach(_header DeviceTransport.hpp DescriptorBootstrap.hpp Link.hpp LinkTransport.hpp SessionTransport.hpp)
            telemetry_header(${_target} ${_module} lib/integration/qt/${_header} integration/qt/${_header})
        endforeach()
        telemetry_header(${_target} ${_module} lib/telemetry/type/WireTypes.hpp telemetry/type/WireTypes.hpp)
    elseif(_module STREQUAL "qt_serial_transport")
        telemetry_header(${_target} ${_module} lib/integration/qt/SerialTransport.hpp integration/qt/SerialTransport.hpp)
        telemetry_header(${_target} ${_module} lib/integration/qt/SerialPorts.hpp integration/qt/SerialPorts.hpp)
    elseif(_module STREQUAL "qt_tcp_transport")
        foreach(_header TcpTransport.hpp TcpLink.hpp)
            telemetry_header(${_target} ${_module} lib/integration/qt/${_header} integration/qt/${_header})
        endforeach()
    elseif(_module STREQUAL "qt_device_server")
        telemetry_header(${_target} ${_module} lib/integration/qt/DeviceListener.hpp integration/qt/DeviceListener.hpp)
    elseif(_module STREQUAL "qt_connection")
        foreach(_header ConnectionStorage.hpp ConnectionSession.hpp Values.hpp Answer.hpp DescriptionChanges.hpp
                DeviceTypes.hpp detail/Answering.hpp detail/TypedDevice.hpp)
            telemetry_header(${_target} ${_module} lib/integration/qt/${_header} integration/qt/${_header})
        endforeach()
        # The types of a device: telemetry_device_types() and the code generator it runs, whole, so that
        # an installed SDK also reads a device's description (fetch, over TCP or a serial port). A project
        # that took lib and cmake alone goes on without: the command says then what is missing.
        set_property(GLOBAL PROPERTY TELEMETRY_CODE_GENERATOR "${PROJECT_SOURCE_DIR}/tools/telemetry_codegen")
        include("${CMAKE_CURRENT_LIST_DIR}/TelemetryDeviceTypes.cmake")
        install(FILES "${CMAKE_CURRENT_LIST_DIR}/TelemetryDeviceTypes.cmake"
            DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/Telemetry)
        if(EXISTS "${PROJECT_SOURCE_DIR}/tools/telemetry_codegen" AND EXISTS "${PROJECT_SOURCE_DIR}/tools/pyserial")
            install(DIRECTORY tools/telemetry_codegen DESTINATION ${CMAKE_INSTALL_DATADIR}/telemetry/tools
                FILES_MATCHING PATTERN "*.py" PATTERN __pycache__ EXCLUDE)
            install(FILES lib/client/web/Client.ts lib/client/web/Client.js lib/client/web/Client.d.ts
                DESTINATION ${CMAKE_INSTALL_DATADIR}/telemetry/tools/telemetry_codegen/_runtime)
            install(DIRECTORY tools/pyserial DESTINATION ${CMAKE_INSTALL_DATADIR}/telemetry/tools)
        endif()
    elseif(_module STREQUAL "codec")
        foreach(_part codec reflection result)
            telemetry_headers(${_target} ${_module} telemetry/${_part} "${PROJECT_SOURCE_DIR}/lib/telemetry/${_part}")
        endforeach()
        # codec/StoragePolicy.hpp includes ../Config.hpp.
        foreach(_header Config.hpp type/Traits.hpp type/WireTypes.hpp)
            telemetry_header(${_target} ${_module} lib/telemetry/${_header} telemetry/${_header})
        endforeach()
    elseif(_module STREQUAL "resource")
        telemetry_headers(${_target} ${_module} resource "${PROJECT_SOURCE_DIR}/lib/resource")
    elseif(_module STREQUAL "resource_protocol")
        telemetry_header(${_target} ${_module} lib/resource/protocol/Protocol.hpp resource/protocol/Protocol.hpp)
    elseif(_module STREQUAL "client")
        foreach(_header Backend.hpp ClientResult.hpp DeviceClient.hpp RequestQueue.hpp ThreadSafeClient.hpp)
            telemetry_header(${_target} ${_module} lib/client/${_header} client/${_header})
        endforeach()
        # Typed ReadMany and Mixed Batch: header-only, over generated or handwritten Codec policies.
        telemetry_header(${_target} ${_module} lib/integration/read_many/StaticClient.hpp integration/read_many/StaticClient.hpp)
        telemetry_header(${_target} ${_module} lib/integration/batch/StaticClient.hpp integration/batch/StaticClient.hpp)
    elseif(_module STREQUAL "wire")
        # The byte contracts: TEQ1 with its ReadMany, Batch and Subscribe, RPC, the identity file,
        # the Modbus map and the values file layout. Header-only, no dependencies.
        foreach(_header EncodedWire.hpp ReadManyWire.hpp BatchWire.hpp SubscribeWire.hpp ListWire.hpp RpcWire.hpp IdentityWire.hpp ModbusMapWire.hpp)
            telemetry_header(${_target} ${_module} lib/wire/${_header} wire/${_header})
        endforeach()
        telemetry_integration_header(${_target} ${_module} ValuesFormat.hpp)
    elseif(_module STREQUAL "values_reader")
        telemetry_integration_header(${_target} ${_module} ValuesReader.hpp)
    elseif(_module STREQUAL "encoded_backend")
        telemetry_header(${_target} ${_module} lib/integration/encoded/Backend.hpp integration/encoded/Backend.hpp)
        telemetry_header(${_target} ${_module} lib/integration/encoded/RetryingBackend.hpp integration/encoded/RetryingBackend.hpp)
    elseif(_module STREQUAL "rpc_backend")
        telemetry_header(${_target} ${_module} lib/integration/rpc/Backend.hpp integration/rpc/Backend.hpp)
    elseif(_module STREQUAL "rpc_client")
        telemetry_headers(${_target} ${_module} client/rpc "${PROJECT_SOURCE_DIR}/lib/client/rpc")
    elseif(_module STREQUAL "encoded_server")
        telemetry_header(${_target} ${_module} lib/integration/encoded/Dispatcher.hpp integration/encoded/Dispatcher.hpp)
    elseif(_module STREQUAL "rpc_server")
        telemetry_integration_header(${_target} ${_module} RpcMailbox.hpp)
    elseif(_module STREQUAL "rpc_sessions")
        telemetry_integration_header(${_target} ${_module} RpcSessionPool.hpp)
    elseif(_module STREQUAL "resource_adapter")
        foreach(_header DescriptorFile.hpp IdentityFile.hpp ValuesFile.hpp detail/Values.hpp detail/DescriptorRead.hpp)
            telemetry_integration_header(${_target} ${_module} ${_header})
        endforeach()
        telemetry_header(${_target} ${_module} lib/integration/encoded/Subscription.hpp integration/encoded/Subscription.hpp)
        telemetry_header(${_target} ${_module} lib/integration/encoded/ListEndpoint.hpp integration/encoded/ListEndpoint.hpp)
    elseif(_module STREQUAL "device")
        telemetry_header(${_target} ${_module} lib/telemetry/Device.hpp telemetry/Device.hpp)
    elseif(_module STREQUAL "host")
        telemetry_header(${_target} ${_module} lib/telemetry/Host.hpp telemetry/Host.hpp)
    endif()
    _telemetry_manual_record_sources(${_module} ${_target})
    install(TARGETS ${_target} EXPORT TelemetryTargets ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR})
endforeach()
# The file list for a project without CMake, written from what the loop above
# just recorded (doc/ManualIntegration.md). Never edited by hand.
include("${CMAKE_CURRENT_LIST_DIR}/ManualIntegration.cmake")
if(qt_serial_transport IN_LIST _telemetry_selected)
    install(FILES "${COBS_ROOT}/LICENSE" DESTINATION ${CMAKE_INSTALL_DATADIR}/telemetry/dependencies/cobs)
endif()
