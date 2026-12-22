ladybird_test_suite(LibFetch)

set(TEST_SOURCES
    TestContentBlocker.cpp
    TestFetchBodyDeliveryGate.cpp
    TestFetchByteChannel.cpp
    TestFetchEngineMessages.cpp
    TestFetchEngineRecord.cpp
    TestFetchEventTypes.cpp
    TestFetchExecutor.cpp
    TestFetchWholeBodyRead.cpp
)

target_sources(TestLibFetch PRIVATE ${TEST_SOURCES})
target_compile_definitions(TestLibFetch PRIVATE WEB_SHIELD_FILTER_LIST="${LADYBIRD_SOURCE_DIR}/Base/res/ladybird/webShield.txt")
target_link_libraries(TestLibFetch PRIVATE LibFetch LibHTTP LibIPC LibRequests LibThreading LibURL LibWebCommon)
