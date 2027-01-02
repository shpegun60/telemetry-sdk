# A page that watches a device, and the device with its web server, over the installed SDK. MIT.
cmake_minimum_required(VERSION 3.21)
project(TelemetryWebWatch LANGUAGES CXX)
find_package(Telemetry REQUIRED COMPONENTS device_server resource_adapter)
find_package(Qt6 REQUIRED COMPONENTS Core Network)
add_executable(web_watch Device.cpp Page.hpp WebSocket.hpp)
target_link_libraries(web_watch PRIVATE Telemetry::device_server Telemetry::resource_adapter Qt6::Core Qt6::Network)
# Where the page and the SDK's JavaScript are: the folders of this checkout.
get_filename_component(SDK "${CMAKE_CURRENT_LIST_DIR}/../.." ABSOLUTE)
target_compile_definitions(web_watch PRIVATE QT_NO_KEYWORDS
    WEB_WATCH_PAGE="${CMAKE_CURRENT_LIST_DIR}/page"
    WEB_WATCH_SDK="${SDK}")
