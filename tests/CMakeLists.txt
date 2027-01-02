find_package(Qt5 COMPONENTS Test REQUIRED)

# ── RingBuffer tests ─────────────────────────────────────────────────────────
add_executable(test_ringbuffer test_ringbuffer.cpp)
target_include_directories(test_ringbuffer PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_ringbuffer Qt5::Test)
add_test(NAME test_ringbuffer COMMAND test_ringbuffer)

# ── HillScore tests ──────────────────────────────────────────────────────────
add_executable(test_hillscore test_hillscore.cpp
    ${CMAKE_SOURCE_DIR}/src/metrics/hillscore.cpp)
target_include_directories(test_hillscore PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_hillscore Qt5::Core Qt5::Test)
add_test(NAME test_hillscore COMMAND test_hillscore)

# ── GlanceMetrics tests ──────────────────────────────────────────────────────
add_executable(test_glancemetrics test_glancemetrics.cpp
    ${CMAKE_SOURCE_DIR}/src/metrics/glancemetrics.cpp)
target_include_directories(test_glancemetrics PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_glancemetrics Qt5::Core Qt5::Test)
add_test(NAME test_glancemetrics COMMAND test_glancemetrics)

# ── GlanceInsights tests ─────────────────────────────────────────────────────
add_executable(test_glanceinsights test_glanceinsights.cpp
    ${CMAKE_SOURCE_DIR}/src/metrics/glanceinsights.cpp
    ${CMAKE_SOURCE_DIR}/src/metrics/glancemetrics.cpp)
target_include_directories(test_glanceinsights PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_glanceinsights Qt5::Core Qt5::Test)
add_test(NAME test_glanceinsights COMMAND test_glanceinsights)

# ── GlanceDaily tests ────────────────────────────────────────────────────────
add_executable(test_glancedaily test_glancedaily.cpp
    ${CMAKE_SOURCE_DIR}/src/metrics/glancedaily.cpp
    ${CMAKE_SOURCE_DIR}/src/metrics/glanceinsights.cpp
    ${CMAKE_SOURCE_DIR}/src/metrics/glancemetrics.cpp)
target_include_directories(test_glancedaily PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_glancedaily Qt5::Core Qt5::Test)
add_test(NAME test_glancedaily COMMAND test_glancedaily)

# ── GlanceRecords tests ──────────────────────────────────────────────────────
add_executable(test_glancerecords test_glancerecords.cpp
    ${CMAKE_SOURCE_DIR}/src/metrics/glancerecords.cpp
    ${CMAKE_SOURCE_DIR}/src/metrics/glanceinsights.cpp
    ${CMAKE_SOURCE_DIR}/src/metrics/glancemetrics.cpp)
target_include_directories(test_glancerecords PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_glancerecords Qt5::Core Qt5::Test)
add_test(NAME test_glancerecords COMMAND test_glancerecords)

# ── GlanceModel tests ────────────────────────────────────────────────────────
add_executable(test_glancemodel test_glancemodel.cpp
    ${CMAKE_SOURCE_DIR}/src/domain/glancemodel.cpp)
target_include_directories(test_glancemodel PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_glancemodel Qt5::Core Qt5::Test)
add_test(NAME test_glancemodel COMMAND test_glancemodel)

# ── DataPipeline tests ───────────────────────────────────────────────────────
add_executable(test_datapipeline test_datapipeline.cpp
    ${CMAKE_SOURCE_DIR}/src/core/datapipeline.cpp
    ${CMAKE_SOURCE_DIR}/src/core/sensorservice.cpp)
target_include_directories(test_datapipeline PRIVATE ${CMAKE_SOURCE_DIR}/src)
pkg_check_modules(SQLITE3 REQUIRED sqlite3)
target_link_libraries(test_datapipeline
    Qt5::Core Qt5::DBus Qt5::Test ${SQLITE3_LIBRARIES})
add_test(NAME test_datapipeline COMMAND test_datapipeline)

# ── SleepTracker tests ───────────────────────────────────────────────────────
add_executable(test_sleeptracker test_sleeptracker.cpp
    ${CMAKE_SOURCE_DIR}/src/domain/sleeptracker.cpp
    ${CMAKE_SOURCE_DIR}/src/core/database.cpp
    ${CMAKE_SOURCE_DIR}/src/core/sensorservice.cpp
    ${CMAKE_SOURCE_DIR}/src/core/healthrecordmanager.cpp
    ${CMAKE_SOURCE_DIR}/src/core/healthrecordspool.cpp
    ${CMAKE_SOURCE_DIR}/src/core/workoutbackend.cpp)
target_include_directories(test_sleeptracker PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_sleeptracker
    Qt5::Core Qt5::DBus Qt5::Test ${SQLITE3_LIBRARIES})
add_test(NAME test_sleeptracker COMMAND test_sleeptracker)

# ── ReadinessScore tests ─────────────────────────────────────────────────────
add_executable(test_readiness test_readiness.cpp
    ${CMAKE_SOURCE_DIR}/src/domain/readinessscore.cpp
    ${CMAKE_SOURCE_DIR}/src/core/database.cpp
    ${CMAKE_SOURCE_DIR}/src/core/healthrecordmanager.cpp
    ${CMAKE_SOURCE_DIR}/src/core/healthrecordspool.cpp
    ${CMAKE_SOURCE_DIR}/src/core/workoutbackend.cpp)
target_include_directories(test_readiness PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_readiness
    Qt5::Core Qt5::DBus Qt5::Test ${SQLITE3_LIBRARIES})
add_test(NAME test_readiness COMMAND test_readiness)

# ── BodyMetrics tests ────────────────────────────────────────────────────────
add_executable(test_bodymetrics test_bodymetrics.cpp
    ${CMAKE_SOURCE_DIR}/src/domain/bodymetrics.cpp
    ${CMAKE_SOURCE_DIR}/src/core/database.cpp
    ${CMAKE_SOURCE_DIR}/src/core/sensorservice.cpp
    ${CMAKE_SOURCE_DIR}/src/core/healthrecordmanager.cpp
    ${CMAKE_SOURCE_DIR}/src/core/healthrecordspool.cpp
    ${CMAKE_SOURCE_DIR}/src/core/workoutbackend.cpp)
target_include_directories(test_bodymetrics PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_bodymetrics
    Qt5::Core Qt5::DBus Qt5::Test ${SQLITE3_LIBRARIES})
add_test(NAME test_bodymetrics COMMAND test_bodymetrics)

# ── Read-only health glance summary ─────────────────────────────────────
add_executable(test_healthsummarymanager
    test_healthsummarymanager.cpp
    ${CMAKE_SOURCE_DIR}/src/core/workoutbackend.cpp
    ${CMAKE_SOURCE_DIR}/src/domain/healthsummarymanager.cpp)
target_include_directories(test_healthsummarymanager
    PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_healthsummarymanager
    Qt5::Core Qt5::DBus Qt5::Test)
add_test(
    NAME test_healthsummarymanager
    COMMAND test_healthsummarymanager)

# ── TrendsManager tests ─────────────────────────────────────────────────────
add_executable(test_trendsmanager test_trendsmanager.cpp
    ${CMAKE_SOURCE_DIR}/src/domain/trendsmanager.cpp
    ${CMAKE_SOURCE_DIR}/src/core/database.cpp
    ${CMAKE_SOURCE_DIR}/src/core/healthrecordmanager.cpp
    ${CMAKE_SOURCE_DIR}/src/core/healthrecordspool.cpp
    ${CMAKE_SOURCE_DIR}/src/core/workoutbackend.cpp)
target_include_directories(test_trendsmanager PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_trendsmanager
    Qt5::Core Qt5::DBus Qt5::Test ${SQLITE3_LIBRARIES})
add_test(NAME test_trendsmanager COMMAND test_trendsmanager)

# ── Export format tests ──────────────────────────────────────────────────────
add_executable(test_export test_export.cpp
    ${CMAKE_SOURCE_DIR}/src/export/fitexporter.cpp
    ${CMAKE_SOURCE_DIR}/src/export/tcxexporter.cpp
    ${CMAKE_SOURCE_DIR}/src/export/gpxexporter.cpp
    ${CMAKE_SOURCE_DIR}/src/export/exportmanager.cpp
    ${CMAKE_SOURCE_DIR}/src/export/bletransport.cpp
    ${CMAKE_SOURCE_DIR}/src/core/database.cpp)
target_include_directories(test_export PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_export
    Qt5::Core Qt5::DBus Qt5::Xml Qt5::Test ${SQLITE3_LIBRARIES})
add_test(NAME test_export COMMAND test_export)

# ── ML Registry tests ───────────────────────────────────────────────────────
add_executable(test_mlregistry test_mlregistry.cpp
    ${CMAKE_SOURCE_DIR}/src/ml/mlregistry.cpp
    ${CMAKE_SOURCE_DIR}/src/ml/builtinmodels.cpp)
target_include_directories(test_mlregistry PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_mlregistry Qt5::Core Qt5::Test)
add_test(NAME test_mlregistry COMMAND test_mlregistry)

# ── SensorsLab tests ────────────────────────────────────────────────────────
set(SENSORSLAB_SOURCES
    ${CMAKE_SOURCE_DIR}/src/domain/sensorslabmanager.cpp
    ${CMAKE_SOURCE_DIR}/src/sensors/sensorlabbackend.cpp
    ${CMAKE_SOURCE_DIR}/src/sensors/sensorlabmodel.cpp
    ${CMAKE_SOURCE_DIR}/src/sensors/simulatedsensorlabbackend.cpp
    ${CMAKE_SOURCE_DIR}/src/sensors/powerdsensorlabbackend.cpp)
add_executable(test_sensorslab test_sensorslab.cpp ${SENSORSLAB_SOURCES})
target_include_directories(test_sensorslab PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_sensorslab Qt5::Core Qt5::DBus Qt5::Test)
add_test(NAME test_sensorslab COMMAND test_sensorslab)

# ── Wellness check tests ────────────────────────────────────────────────────
set(WELLNESS_SOURCES
    ${CMAKE_SOURCE_DIR}/src/domain/wellnesscheck.cpp
    ${CMAKE_SOURCE_DIR}/src/metrics/wellnessmetrics.cpp
    ${CMAKE_SOURCE_DIR}/src/sensors/sensorlabbackend.cpp
    ${CMAKE_SOURCE_DIR}/src/sensors/sensorlabmodel.cpp
    ${CMAKE_SOURCE_DIR}/src/sensors/simulatedsensorlabbackend.cpp)
set(WELLNESS_RECORD_SOURCES
    ${CMAKE_SOURCE_DIR}/src/core/healthrecordmanager.cpp
    ${CMAKE_SOURCE_DIR}/src/core/healthrecordspool.cpp
    ${CMAKE_SOURCE_DIR}/src/core/workoutbackend.cpp)
add_executable(test_wellnesscheck test_wellnesscheck.cpp
    ${WELLNESS_SOURCES} ${WELLNESS_RECORD_SOURCES})
target_include_directories(test_wellnesscheck PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_wellnesscheck Qt5::Core Qt5::DBus Qt5::Test)
add_test(NAME test_wellnesscheck COMMAND test_wellnesscheck)

# The powerd backend talks to fake powerd/SensorFW services on a private bus.
find_program(DBUS_RUN_SESSION dbus-run-session)
add_executable(test_sensorslab_powerd test_sensorslab_powerd.cpp
    ${SENSORSLAB_SOURCES})
target_include_directories(test_sensorslab_powerd PRIVATE
    ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_sensorslab_powerd Qt5::Core Qt5::DBus Qt5::Test)
if(DBUS_RUN_SESSION)
    add_test(NAME test_sensorslab_powerd
        COMMAND ${DBUS_RUN_SESSION} --
            ${CMAKE_CROSSCOMPILING_EMULATOR}
            $<TARGET_FILE:test_sensorslab_powerd>)
else()
    message(WARNING
        "dbus-run-session not found; "
        "the sensors lab powerd backend test is not registered")
endif()

# ── CompanionService tests ──────────────────────────────────────────────────
find_program(DBUS_RUN_SESSION dbus-run-session)
add_executable(test_companion test_companion.cpp
    ${CMAKE_SOURCE_DIR}/src/companion/companionservice.cpp
    ${CMAKE_SOURCE_DIR}/src/companion/metricsbroadcaster.cpp
    ${CMAKE_SOURCE_DIR}/src/companion/gadgetbridgesync.cpp
    ${CMAKE_SOURCE_DIR}/src/core/database.cpp
    ${CMAKE_SOURCE_DIR}/src/core/sensorservice.cpp
    ${CMAKE_SOURCE_DIR}/src/core/workoutbackend.cpp
    ${CMAKE_SOURCE_DIR}/src/core/workoutimportmanager.cpp
    ${CMAKE_SOURCE_DIR}/src/core/workoutimportspool.cpp
    ${CMAKE_SOURCE_DIR}/src/core/healthrecordmanager.cpp
    ${CMAKE_SOURCE_DIR}/src/core/healthrecordspool.cpp
    ${CMAKE_SOURCE_DIR}/src/domain/legacymigrationmanager.cpp
    ${CMAKE_SOURCE_DIR}/src/domain/bodymetrics.cpp
    ${CMAKE_SOURCE_DIR}/src/domain/readinessscore.cpp
    ${CMAKE_SOURCE_DIR}/src/domain/sleeptracker.cpp
    ${CMAKE_SOURCE_DIR}/src/domain/trendsmanager.cpp
    ${CMAKE_SOURCE_DIR}/src/export/exportmanager.cpp
    ${CMAKE_SOURCE_DIR}/src/export/fitexporter.cpp
    ${CMAKE_SOURCE_DIR}/src/export/tcxexporter.cpp
    ${CMAKE_SOURCE_DIR}/src/export/gpxexporter.cpp
    ${CMAKE_SOURCE_DIR}/src/export/bletransport.cpp
    ${WELLNESS_SOURCES})
target_include_directories(test_companion PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_companion
    Qt5::Core Qt5::DBus Qt5::Xml Qt5::Test ${SQLITE3_LIBRARIES})
if(DBUS_RUN_SESSION)
    add_test(
        NAME test_companion
        COMMAND ${DBUS_RUN_SESSION} -- ${CMAKE_CROSSCOMPILING_EMULATOR}
            $<TARGET_FILE:test_companion>)
else()
    message(WARNING
        "dbus-run-session not found; "
        "the companion BLE timer test is not registered")
endif()

# ── FitnessView direct-landing tests ─────────────────────────────────────
# Loads the real FitnessView.qml/DetailView.qml next to stub leaf pages and
# stub QML modules; the sources are copied (and re-copied when they change)
# so the test always exercises the shipped QML.
find_package(Qt5 COMPONENTS Qml Quick REQUIRED)
set(FITNESSVIEW_TEST_VIEW_DIR ${CMAKE_CURRENT_BINARY_DIR}/fitnessview-view)
foreach(qml_file main.qml FitnessView.qml DetailView.qml)
    configure_file(
        ${CMAKE_SOURCE_DIR}/src/qml/${qml_file}
        ${FITNESSVIEW_TEST_VIEW_DIR}/${qml_file}
        COPYONLY)
endforeach()
foreach(stub_file
        WorkoutFolderPage.qml FolderGlance.qml WorkoutActivePage.qml
        AllWorkoutsPage.qml WorkoutStartPage.qml Screen.qml
        components/AdaptiveLabel.qml)
    configure_file(
        ${CMAKE_CURRENT_SOURCE_DIR}/fitnessview/view/${stub_file}
        ${FITNESSVIEW_TEST_VIEW_DIR}/${stub_file}
        COPYONLY)
endforeach()
configure_file(
    ${CMAKE_SOURCE_DIR}/src/qml/WorkoutFolderPage.qml
    ${FITNESSVIEW_TEST_VIEW_DIR}/ShippedWorkoutFolderPage.qml
    COPYONLY)
configure_file(
    ${CMAKE_SOURCE_DIR}/src/qml/components/WorkoutTile.qml
    ${FITNESSVIEW_TEST_VIEW_DIR}/components/WorkoutTile.qml
    COPYONLY)
add_executable(test_fitnessview_navigation
    fitnessview/test_fitnessview_navigation.cpp)
target_compile_definitions(test_fitnessview_navigation PRIVATE
    FITNESSVIEW_TEST_STUB_DIR="${CMAKE_CURRENT_SOURCE_DIR}/fitnessview/stubs"
    FITNESSVIEW_TEST_THEME_DIR="${CMAKE_CURRENT_SOURCE_DIR}/stubs"
    FITNESSVIEW_TEST_VIEW_DIR="${FITNESSVIEW_TEST_VIEW_DIR}"
    FITNESSVIEW_TEST_HOST_QML="${CMAKE_CURRENT_SOURCE_DIR}/fitnessview/host.qml")
target_link_libraries(test_fitnessview_navigation
    Qt5::Core Qt5::Qml Qt5::Quick Qt5::Test)
add_test(NAME test_fitnessview_navigation
    COMMAND test_fitnessview_navigation)
set_tests_properties(test_fitnessview_navigation PROPERTIES
    ENVIRONMENT "QT_QPA_PLATFORM=offscreen")

# ── Sensors Lab offscreen QML load test ──────────────────────────────────
# Loads the shipped SensorsLabPage.qml and its components at 320 x 360 against
# stub platform modules and the real SensorsLabManager + simulated backend.
set(SENSORSLAB_TEST_VIEW_DIR ${CMAKE_CURRENT_BINARY_DIR}/sensorslab-view)
foreach(qml_file
        SensorsLabPage.qml
        WellnessPage.qml
        components/AdaptiveLabel.qml
        components/SensorsLabButton.qml
        components/SensorsLabCalibration.qml
        components/SensorsLabDetail.qml
        components/SensorsLabList.qml
        components/SensorsLabSection.qml
        components/SensorsLabValueRow.qml)
    configure_file(
        ${CMAKE_SOURCE_DIR}/src/qml/${qml_file}
        ${SENSORSLAB_TEST_VIEW_DIR}/${qml_file}
        COPYONLY)
endforeach()
add_executable(test_sensorslab_qml
    sensorslab/test_sensorslab_qml.cpp ${SENSORSLAB_SOURCES})
target_include_directories(test_sensorslab_qml PRIVATE
    ${CMAKE_SOURCE_DIR}/src)
target_compile_definitions(test_sensorslab_qml PRIVATE
    SENSORSLAB_TEST_STUB_DIR="${CMAKE_CURRENT_SOURCE_DIR}/sensorslab/stubs"
    SENSORSLAB_TEST_THEME_DIR="${CMAKE_CURRENT_SOURCE_DIR}/stubs"
    SENSORSLAB_TEST_VIEW_DIR="${SENSORSLAB_TEST_VIEW_DIR}"
    SENSORSLAB_TEST_HOST_QML="${CMAKE_CURRENT_SOURCE_DIR}/sensorslab/host.qml")
target_link_libraries(test_sensorslab_qml
    Qt5::Core Qt5::DBus Qt5::Qml Qt5::Quick Qt5::Test)
add_test(NAME test_sensorslab_qml COMMAND test_sensorslab_qml)
set_tests_properties(test_sensorslab_qml PROPERTIES
    ENVIRONMENT "QT_QPA_PLATFORM=offscreen")

# The wellness page, in the same host with the same stubs.
add_executable(test_wellness_qml wellness/test_wellness_qml.cpp
    ${WELLNESS_SOURCES} ${WELLNESS_RECORD_SOURCES})
target_include_directories(test_wellness_qml PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_compile_definitions(test_wellness_qml PRIVATE
    SENSORSLAB_TEST_STUB_DIR="${CMAKE_CURRENT_SOURCE_DIR}/sensorslab/stubs"
    SENSORSLAB_TEST_THEME_DIR="${CMAKE_CURRENT_SOURCE_DIR}/stubs"
    SENSORSLAB_TEST_VIEW_DIR="${SENSORSLAB_TEST_VIEW_DIR}"
    SENSORSLAB_TEST_HOST_QML="${CMAKE_CURRENT_SOURCE_DIR}/sensorslab/host.qml"
    WELLNESS_TEST_TS="${CMAKE_SOURCE_DIR}/i18n/bolide-fitness.en_GB.ts")
target_link_libraries(test_wellness_qml
    Qt5::Core Qt5::DBus Qt5::Qml Qt5::Quick Qt5::Test)
add_test(NAME test_wellness_qml COMMAND test_wellness_qml)
set_tests_properties(test_wellness_qml PROPERTIES
    ENVIRONMENT "QT_QPA_PLATFORM=offscreen")

# ── Workout authority / Phase 2 ownership tests ──────────────────────────
pkg_check_modules(MLITE5 QUIET mlite5)
if(NOT MLITE5_FOUND)
    message(WARNING
        "mlite5 not found; skipping the host-only "
        "workoutmanager authority test")
    return()
endif()
add_executable(test_workoutmanager
    test_workoutmanager.cpp
    ${CMAKE_SOURCE_DIR}/src/core/workoutbackend.cpp
    ${CMAKE_SOURCE_DIR}/src/core/workoutimportmanager.cpp
    ${CMAKE_SOURCE_DIR}/src/core/workoutimportspool.cpp
    ${CMAKE_SOURCE_DIR}/src/core/healthrecordmanager.cpp
    ${CMAKE_SOURCE_DIR}/src/core/healthrecordspool.cpp
    ${CMAKE_SOURCE_DIR}/src/domain/legacymigrationmanager.cpp
    ${CMAKE_SOURCE_DIR}/src/core/sensorservice.cpp
    ${CMAKE_SOURCE_DIR}/src/core/database.cpp
    ${CMAKE_SOURCE_DIR}/src/core/metricsengine.cpp
    ${CMAKE_SOURCE_DIR}/src/core/pluginregistry.cpp
    ${CMAKE_SOURCE_DIR}/src/core/screenregistry.cpp
    ${CMAKE_SOURCE_DIR}/src/domain/workoutmanager.cpp
    ${CMAKE_SOURCE_DIR}/src/domain/readinessscore.cpp
    ${CMAKE_SOURCE_DIR}/src/domain/healthhistorymanager.cpp
    ${CMAKE_SOURCE_DIR}/src/domain/healthsummarymanager.cpp
    ${CMAKE_SOURCE_DIR}/src/export/fitexporter.cpp
    ${CMAKE_SOURCE_DIR}/src/metrics/hillscore.cpp
    ${CMAKE_SOURCE_DIR}/src/metrics/calorieestimate.cpp
    ${CMAKE_SOURCE_DIR}/src/metrics/hrvmetrics.cpp
    ${CMAKE_SOURCE_DIR}/src/metrics/vo2maxestimate.cpp)
target_include_directories(test_workoutmanager PRIVATE
    ${CMAKE_SOURCE_DIR}/src
    ${MLITE5_INCLUDE_DIRS}
    ${SQLITE3_INCLUDE_DIRS})
target_compile_definitions(test_workoutmanager PRIVATE
    BOLIDE_FITNESS_SOURCE_DIR="${CMAKE_SOURCE_DIR}")
target_link_libraries(test_workoutmanager
    Qt5::Core
    Qt5::DBus
    Qt5::Qml
    Qt5::Test
    ${MLITE5_LIBRARIES}
    ${SQLITE3_LIBRARIES})
if(DBUS_RUN_SESSION)
    add_test(
        NAME test_workoutmanager
        COMMAND ${DBUS_RUN_SESSION} -- sh
            ${CMAKE_CURRENT_SOURCE_DIR}/run-with-dbus-system.sh
            ${CMAKE_CROSSCOMPILING_EMULATOR}
            $<TARGET_FILE:test_workoutmanager>)
else()
    message(WARNING
        "dbus-run-session not found; "
        "the workout reopen D-Bus test will be skipped")
    add_test(NAME test_workoutmanager COMMAND test_workoutmanager)
endif()
