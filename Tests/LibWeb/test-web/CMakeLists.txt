include(python_environment)

set(SOURCES
    Application.cpp
    CaptureFile.cpp
    Collection.cpp
    Debug.cpp
    Display.cpp
    Fixture.cpp
    Fuzzy.cpp
    TestRunCapture.cpp
    TestWebView.cpp
    Variants.cpp
    main.cpp
)

add_executable(test-web ${SOURCES})
target_compile_definitions(test-web PRIVATE HAS_PDFJS=$<BOOL:${PDFJS_FOUND}>)
target_compile_definitions(test-web PRIVATE LADYBIRD_PYTHON_EXECUTABLE="${LADYBIRD_TEST_PYTHON}")
add_dependencies(test-web ladybird_build_resource_files ladybird_python_environment ${ladybird_helper_processes})
target_link_libraries(test-web PRIVATE AK LibCore LibDatabase LibDiff LibFileSystem LibGfx LibImageDecoders LibImageDecoderClient LibGamepad LibIPC LibJS LibMain LibRequests LibThreading LibURL LibWeb LibWebView)

if (APPLE)
    target_compile_definitions(test-web PRIVATE LADYBIRD_BINARY_PATH="$<TARGET_FILE_DIR:ladybird>")
elseif (WIN32)
    target_link_libraries(test-web PRIVATE LibDevTools)
    ladybird_windows_bin(test-web CONSOLE)
endif()

if (BUILD_TESTING)
    if (LADYBIRD_ENABLE_CDM_SESSION_TESTS AND (APPLE OR (LINUX AND NOT ANDROID)))
        ladybird_python_test(test-cdm-session-ipc.py
            PYTHON_EXECUTABLE "${LADYBIRD_TEST_PYTHON}"
            ARGS $<TARGET_FILE:test-web> --results-dir "${CMAKE_BINARY_DIR}/test-dumps/cdm-session-ipc")
    endif()
    if (APPLE AND LADYBIRD_ENABLE_CDM_SESSION_TESTS)
        ladybird_python_test(test-cdm-window.py
            PYTHON_EXECUTABLE "${LADYBIRD_TEST_PYTHON}"
            ARGS $<TARGET_FILE:ladybird> --log "${CMAKE_BINARY_DIR}/test-dumps/cdm-window.log" TIMEOUT 45)
        ladybird_python_test(test-cdm-window.py
            NAME test-cdm-nested-window
            PYTHON_EXECUTABLE "${LADYBIRD_TEST_PYTHON}"
            ARGS $<TARGET_FILE:ladybird> --nested --log "${CMAKE_BINARY_DIR}/test-dumps/cdm-nested-window.log" TIMEOUT 45)
        ladybird_python_test(test-cdm-window.py
            NAME test-cdm-isolated-window
            PYTHON_EXECUTABLE "${LADYBIRD_TEST_PYTHON}"
            ARGS $<TARGET_FILE:ladybird> --isolated --log "${CMAKE_BINARY_DIR}/test-dumps/cdm-isolated-window.log" TIMEOUT 45)
        ladybird_python_test(test-cdm-window.py
            NAME test-cdm-composited-window
            PYTHON_EXECUTABLE "${LADYBIRD_TEST_PYTHON}"
            ARGS $<TARGET_FILE:ladybird> --composited --log "${CMAKE_BINARY_DIR}/test-dumps/cdm-composited-window.log" TIMEOUT 45)
        set_tests_properties(test-cdm-window test-cdm-nested-window test-cdm-isolated-window test-cdm-composited-window
            PROPERTIES RESOURCE_LOCK cdm-window)
    endif()
    ladybird_python_test(test-history-rate-limit-reset.py
        PYTHON_EXECUTABLE "${LADYBIRD_TEST_PYTHON}" ARGS $<TARGET_FILE:test-web>)
    ladybird_python_test(test-manual-rendering-reset.py
        PYTHON_EXECUTABLE "${LADYBIRD_TEST_PYTHON}" ARGS $<TARGET_FILE:test-web> TIMEOUT 240)
    ladybird_python_test(test-pointer-input-reset.py
        PYTHON_EXECUTABLE "${LADYBIRD_TEST_PYTHON}" ARGS $<TARGET_FILE:test-web> TIMEOUT 240)

    add_test(
        NAME LibWeb
        COMMAND $<TARGET_FILE:test-web> --per-test-timeout 120 -v -v
    )

    add_test(
        NAME LibWebUIProcessSessionHistory
        COMMAND $<TARGET_FILE:test-web> --per-test-timeout 120
            --temporary-profile --run-ui-process-session-history-tests -f "Text/input/navigation/*"
            --results-dir test-dumps/ui-process-session-history-results
    )

    add_test(
        NAME LibWebSelectPickerReset
        COMMAND $<TARGET_FILE:test-web> -j1 --repeat 2 -f Text/input/Internals/select-picker-reset.html
            --results-dir test-dumps/select-picker-reset-results
    )

    set_tests_properties(LibWeb LibWebUIProcessSessionHistory LibWebSelectPickerReset PROPERTIES
        ENVIRONMENT LADYBIRD_SOURCE_DIR=${LADYBIRD_SOURCE_DIR}
        RUN_SERIAL TRUE)
    # CTest refuses to run tests with a timeout signal on Windows.
    if (NOT WIN32)
        set_tests_properties(LibWeb LibWebUIProcessSessionHistory PROPERTIES TIMEOUT_SIGNAL_NAME SIGTERM)
    endif()
endif()
