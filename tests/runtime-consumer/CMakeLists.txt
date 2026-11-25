cmake_minimum_required(VERSION 3.6)

project(BolideFitnessRuntimeConsumer LANGUAGES CXX)

find_package(BolideFitness 1 CONFIG REQUIRED)
find_package(Qt5 COMPONENTS Test REQUIRED)

add_executable(bolide-fitness-runtime-consumer main.cpp)
set_target_properties(bolide-fitness-runtime-consumer PROPERTIES
    CXX_STANDARD 14
    CXX_STANDARD_REQUIRED ON
)
file(COPY mock-qml
    DESTINATION ${CMAKE_CURRENT_BINARY_DIR})
target_compile_definitions(
    bolide-fitness-runtime-consumer
    PRIVATE
        BOLIDE_FITNESS_TEST_QML_DIR="${CMAKE_CURRENT_BINARY_DIR}/mock-qml")
target_link_libraries(bolide-fitness-runtime-consumer PRIVATE
    BolideFitness::FitnessRuntime
    Qt5::Test
)
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    set_property(TARGET bolide-fitness-runtime-consumer
        APPEND_STRING PROPERTY LINK_FLAGS
        " -Wl,--no-undefined")
endif()

enable_testing()
add_test(
    NAME test_bolide_fitness_runtime_consumer
    COMMAND bolide-fitness-runtime-consumer
)
add_test(
    NAME test_bolide_fitness_runtime_consumer_extra
    COMMAND bolide-fitness-runtime-consumer
)
set_tests_properties(
    test_bolide_fitness_runtime_consumer_extra
    PROPERTIES
        ENVIRONMENT
            "BOLIDE_FITNESS_UI_TEXT_SIZE=extra-large;BOLIDE_FITNESS_UI_CONTROL_SIZE=extra-large;BOLIDE_FITNESS_UI_FONT_FAMILY=Roboto Condensed"
)
add_test(
    NAME test_bolide_fitness_runtime_consumer_mixed_text
    COMMAND bolide-fitness-runtime-consumer
)
set_tests_properties(
    test_bolide_fitness_runtime_consumer_mixed_text
    PROPERTIES
        ENVIRONMENT
            "BOLIDE_FITNESS_UI_TEXT_SIZE=extra-large;BOLIDE_FITNESS_UI_CONTROL_SIZE=standard;BOLIDE_FITNESS_UI_FONT_FAMILY=Roboto Condensed"
)
add_test(
    NAME test_bolide_fitness_runtime_consumer_mixed_control
    COMMAND bolide-fitness-runtime-consumer
)
set_tests_properties(
    test_bolide_fitness_runtime_consumer_mixed_control
    PROPERTIES
        ENVIRONMENT
            "BOLIDE_FITNESS_UI_TEXT_SIZE=standard;BOLIDE_FITNESS_UI_CONTROL_SIZE=extra-large;BOLIDE_FITNESS_UI_FONT_FAMILY=Roboto Condensed"
)
add_test(
    NAME test_bolide_fitness_runtime_abi
    COMMAND ${CMAKE_COMMAND}
        -DNM=${CMAKE_NM}
        -DLIBRARY=$<TARGET_FILE:BolideFitness::FitnessRuntime>
        -P ${CMAKE_CURRENT_SOURCE_DIR}/check_runtime_abi.cmake
)
