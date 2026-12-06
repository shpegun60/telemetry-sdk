# telemetry-cli over an installed SDK's qt_connection component. MIT.
cmake_minimum_required(VERSION 3.21)
project(TelemetryCli LANGUAGES CXX)

find_package(Telemetry 0.1.0 CONFIG REQUIRED COMPONENTS qt_connection)
find_package(Qt6 6.12 REQUIRED COMPONENTS Core Network)

add_executable(telemetry-cli main.cpp)
target_link_libraries(telemetry-cli PRIVATE Telemetry::qt_connection Qt6::Core)
target_compile_features(telemetry-cli PRIVATE cxx_std_20)
target_compile_definitions(telemetry-cli PRIVATE QT_NO_KEYWORDS)
install(TARGETS telemetry-cli RUNTIME DESTINATION bin)
