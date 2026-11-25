if(NOT NM OR NOT LIBRARY)
    message(FATAL_ERROR
        "check_runtime_abi requires NM and LIBRARY")
endif()

execute_process(
    COMMAND "${NM}" -D -C "${LIBRARY}"
    RESULT_VARIABLE nm_result
    OUTPUT_VARIABLE exported_symbols
    ERROR_VARIABLE nm_error
)
if(NOT nm_result EQUAL 0)
    message(FATAL_ERROR
        "nm failed for ${LIBRARY}: ${nm_error}")
endif()

foreach(generic_symbol
        qInitResources_resources
        qCleanupResources_resources
        qInitResources_resources_qmlcache
        qCleanupResources_resources_qmlcache)
    string(FIND "${exported_symbols}"
        "${generic_symbol}()" generic_position)
    if(NOT generic_position EQUAL -1)
        message(FATAL_ERROR
            "generic resource export ${generic_symbol} "
            "would collide with the shell")
    endif()
endforeach()

foreach(fitness_symbol
        qInitResources_fitness_resources
        qCleanupResources_fitness_resources
        qInitResources_fitness_resources_qmlcache
        qCleanupResources_fitness_resources_qmlcache)
    string(FIND "${exported_symbols}"
        "${fitness_symbol}()" fitness_position)
    if(fitness_position EQUAL -1)
        message(FATAL_ERROR
            "missing fitness-scoped resource export "
            "${fitness_symbol}")
    endif()
endforeach()
