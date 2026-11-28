

include_directories(BEFORE ${PROJECT_SOURCE_DIR}/mobs GTest::include)

add_executable(test1 gtest_main.cc
        testObjtypes.cpp testObjgen.cpp testUnion.cpp testBlob.cpp testParser.cpp
        testUnixTime.cpp testObjpool.cpp testCharset.cpp testWriter.cpp testHelper.cpp testCrypt.cpp
        testStreamBuffer.cpp testMChrono.cpp testCache.cpp testMrpc.cpp testTcp.cpp)

target_link_libraries(test1 GTest::gtest mobs pthread)
if(WIN32)
    target_link_libraries(test1 ${EXTRA_LIBS} stdc++)
else()
    target_link_libraries(test1 ${OPENSSL_LIBRARIES})
endif()


gtest_discover_tests(test1
        # set a working directory so your project root so that you can find test data via paths relative to the project root
        WORKING_DIRECTORY ${PROJECT_DIR}
        PROPERTIES VS_DEBUGGER_WORKING_DIRECTORY "${PROJECT_DIR}"
        )

add_executable(logtest logmain.cpp)
if(WIN32)
    target_link_libraries(logtest mobs ${EXTRA_LIBS} stdc++)
else()
    target_link_libraries(logtest mobs ${OPENSSL_LIBRARIES})
endif()


# Eigenes Target für den Fuzzer erstellen
# Kommandozeilenparameter: $FileDir$/corpus_jsonparser -max_total_time=60
add_executable(fuzzJsonParser fuzzJsonParser.cpp)
target_link_libraries(fuzzJsonParser mobs ${OPENSSL_LIBRARIES})
# Compiler- und Linker-Flags für libFuzzer und AddressSanitizer setzen
target_compile_options(fuzzJsonParser PRIVATE -g -O1 -fsanitize=fuzzer,address)
target_link_options(fuzzJsonParser PRIVATE -fsanitize=fuzzer,address)

# Eigenes Target für den Fuzzer erstellen
# Kommandozeilenparameter: $FileDir$/corpus_xmlparser -max_total_time=60
add_executable(fuzzXmlParser fuzzXmlParser.cpp)
target_link_libraries(fuzzXmlParser mobs ${OPENSSL_LIBRARIES})
# Compiler- und Linker-Flags für libFuzzer und AddressSanitizer setzen
target_compile_options(fuzzXmlParser PRIVATE -g -O1 -fsanitize=fuzzer,address)
target_link_options(fuzzXmlParser PRIVATE -fsanitize=fuzzer,address)
