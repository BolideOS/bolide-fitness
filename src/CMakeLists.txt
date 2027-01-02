# ── Source files ─────────────────────────────────────────────────────────────
set(CORE_SRC
    core/workoutbackend.cpp
    core/workoutimportmanager.cpp
    core/workoutimportspool.cpp
    core/healthrecordmanager.cpp
    core/healthrecordspool.cpp
    core/sensorservice.cpp
    core/datapipeline.cpp
    core/database.cpp
    core/metricsengine.cpp
    core/pluginregistry.cpp
    core/screenregistry.cpp
    core/glanceprovider.cpp
    core/screenhold.cpp
)

set(CORE_HEADERS
    core/workoutbackend.h
    core/workoutimportmanager.h
    core/workoutimportspool.h
    core/healthrecordmanager.h
    core/healthrecordspool.h
    core/ringbuffer.h
    core/sensorservice.h
    core/datapipeline.h
    core/database.h
    core/metricsengine.h
    core/pluginregistry.h
    core/screenregistry.h
    core/glanceprovider.h
    core/screenhold.h
    core/variantclean.h
)

set(METRICS_SRC
    metrics/hillscore.cpp
    metrics/glancemetrics.cpp
    metrics/glanceinsights.cpp
    metrics/glancedaily.cpp
    metrics/glancerecords.cpp
    metrics/wellnessmetrics.cpp
    metrics/hrvmetrics.cpp
    metrics/calorieestimate.cpp
    metrics/vo2maxestimate.cpp
)

set(METRICS_HEADERS
    metrics/metricplugin.h
    metrics/hillscore.h
    metrics/glancemetrics.h
    metrics/glanceinsights.h
    metrics/glancedaily.h
    metrics/glancerecords.h
    metrics/wellnessmetrics.h
    metrics/hrvmetrics.h
    metrics/calorieestimate.h
    metrics/vo2maxestimate.h
)

set(DOMAIN_SRC
    domain/workoutmanager.cpp
    domain/legacymigrationmanager.cpp
    domain/sleeptracker.cpp
    domain/readinessscore.cpp
    domain/bodymetrics.cpp
    domain/trendsmanager.cpp
    domain/sensorslabmanager.cpp
    domain/wellnesscheck.cpp
    domain/healthhistorymanager.cpp
    domain/healthsummarymanager.cpp
    domain/glancemodel.cpp
)

set(DOMAIN_HEADERS
    domain/workoutmanager.h
    domain/legacymigrationmanager.h
    domain/sleeptracker.h
    domain/readinessscore.h
    domain/bodymetrics.h
    domain/trendsmanager.h
    domain/sensorslabmanager.h
    domain/wellnesscheck.h
    domain/healthhistorymanager.h
    domain/healthsummarymanager.h
    domain/glancemodel.h
)

set(EXPORT_SRC
    export/fitexporter.cpp
    export/tcxexporter.cpp
    export/gpxexporter.cpp
    export/exportmanager.cpp
    export/bletransport.cpp
)

set(EXPORT_HEADERS
    export/exportplugin.h
    export/fitexporter.h
    export/tcxexporter.h
    export/gpxexporter.h
    export/exportmanager.h
    export/bletransport.h
)

set(ML_SRC
    ml/mlregistry.cpp
    ml/builtinmodels.cpp
)

set(ML_HEADERS
    ml/mlplugin.h
    ml/mlregistry.h
    ml/builtinmodels.h
)

set(COMPANION_SRC
    companion/companionservice.cpp
    companion/gadgetbridgesync.cpp
    companion/metricsbroadcaster.cpp
)

set(COMPANION_HEADERS
    companion/companionservice.h
    companion/gadgetbridgesync.h
    companion/metricsbroadcaster.h
)

set(SENSORS_SRC
    sensors/sensorlabbackend.cpp
    sensors/sensorlabmodel.cpp
    sensors/simulatedsensorlabbackend.cpp
    sensors/powerdsensorlabbackend.cpp
)

set(SENSORS_HEADERS
    sensors/sensorlabmodel.h
    sensors/sensorlabbackend.h
    sensors/simulatedsensorlabbackend.h
    sensors/powerdsensorlabbackend.h
)

set(RUNTIME_SRC
    fitnessruntime.cpp
    ${CORE_SRC}
    ${SENSORS_SRC}
    ${METRICS_SRC}
    ${DOMAIN_SRC}
    ${EXPORT_SRC}
    ${ML_SRC}
    ${COMPANION_SRC}
)

set(RUNTIME_HEADERS
    fitnessruntime.h
    ${CORE_HEADERS}
    ${SENSORS_HEADERS}
    ${METRICS_HEADERS}
    ${DOMAIN_HEADERS}
    ${EXPORT_HEADERS}
    ${ML_HEADERS}
    ${COMPANION_HEADERS}
)

# ── Target ───────────────────────────────────────────────────────────────────
find_package(Qt5QuickCompiler)
if(Qt5QuickCompiler_FOUND)
    qtquick_compiler_add_resources(
        RESOURCES fitness_resources.qrc)
else()
    qt5_add_resources(RESOURCES fitness_resources.qrc)
endif()

find_package(PkgConfig REQUIRED)
pkg_check_modules(MLITE5 REQUIRED mlite5)
pkg_check_modules(SQLITE3 REQUIRED sqlite3)

add_library(bolide-fitness SHARED
    ${RUNTIME_SRC} ${RUNTIME_HEADERS} ${RESOURCES})
add_library(BolideFitness::FitnessRuntime ALIAS bolide-fitness)
set_target_properties(bolide-fitness PROPERTIES
    EXPORT_NAME FitnessRuntime
    VERSION ${PROJECT_VERSION}
    SOVERSION ${PROJECT_VERSION_MAJOR}
)
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    # Keep public runtime dependencies resident for embedded hosts and
    # reject accidental missing symbols in the exported shared object.
    set_property(TARGET bolide-fitness APPEND_STRING
        PROPERTY LINK_FLAGS " -Wl,--no-as-needed -Wl,--no-undefined")
endif()

target_include_directories(bolide-fitness
    PUBLIC
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}>
        $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>
        $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}/bolide-fitness>
    PRIVATE
        ${MLITE5_INCLUDE_DIRS}
        ${SQLITE3_INCLUDE_DIRS}
)

target_link_libraries(bolide-fitness PUBLIC
    Qt5::Core
    Qt5::Qml
    Qt5::Quick
    Qt5::DBus
    Qt5::Xml
    AsteroidApp
    ${MLITE5_LIBRARIES}
    ${SQLITE3_LIBRARIES}
)

add_library(bolide-fitness-main MODULE main.cpp)
target_link_libraries(bolide-fitness-main PRIVATE
    BolideFitness::FitnessRuntime
)
set_target_properties(bolide-fitness-main PROPERTIES
    PREFIX ""
    OUTPUT_NAME bolide-fitness
)

if(BUILD_STARTUP_BENCHMARK)
    add_executable(bolide-fitness-startup-benchmark
        main.cpp)
    target_link_libraries(bolide-fitness-startup-benchmark PRIVATE
        BolideFitness::FitnessRuntime
    )
endif()

install(TARGETS bolide-fitness
    EXPORT BolideFitnessTargets
    LIBRARY DESTINATION ${CMAKE_INSTALL_LIBDIR}
    ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR}
)
install(TARGETS bolide-fitness-main
    LIBRARY DESTINATION ${CMAKE_INSTALL_LIBDIR}
)
install(FILES fitnessruntime.h
    DESTINATION ${CMAKE_INSTALL_INCLUDEDIR}/bolide-fitness
)
install(EXPORT BolideFitnessTargets
    FILE BolideFitnessTargets.cmake
    NAMESPACE BolideFitness::
    DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/BolideFitness
)

configure_file(
    ${CMAKE_CURRENT_SOURCE_DIR}/bolide-fitness.pc.in
    ${CMAKE_CURRENT_BINARY_DIR}/bolide-fitness.pc
    @ONLY
)
install(FILES ${CMAKE_CURRENT_BINARY_DIR}/bolide-fitness.pc
    DESTINATION ${CMAKE_INSTALL_LIBDIR}/pkgconfig
)

include(CMakePackageConfigHelpers)
configure_package_config_file(
    ${CMAKE_CURRENT_SOURCE_DIR}/BolideFitnessConfig.cmake.in
    ${CMAKE_CURRENT_BINARY_DIR}/BolideFitnessConfig.cmake
    INSTALL_DESTINATION
        ${CMAKE_INSTALL_LIBDIR}/cmake/BolideFitness
)
write_basic_package_version_file(
    ${CMAKE_CURRENT_BINARY_DIR}/BolideFitnessConfigVersion.cmake
    VERSION ${PROJECT_VERSION}
    COMPATIBILITY SameMajorVersion
)
install(FILES
    ${CMAKE_CURRENT_BINARY_DIR}/BolideFitnessConfig.cmake
    ${CMAKE_CURRENT_BINARY_DIR}/BolideFitnessConfigVersion.cmake
    DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/BolideFitness
)

# ── BolideMetrics QML plugin (standalone D-Bus consumer) ─────────────────────
add_subdirectory(metrics-plugin)
