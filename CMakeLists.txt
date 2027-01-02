cmake_minimum_required(VERSION 3.20)
project(slipstream LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

find_package(Threads REQUIRED)
find_package(CLI11 CONFIG REQUIRED)

add_library(slipstream_codec STATIC
        lib/csv_reader.cpp
        lib/libslipstream_codec.cpp
        lib/networking.cpp
        clients/clients.cpp
)
target_compile_definitions(slipstream_codec PRIVATE
        SLIPSTREAM_CSV_PATH="${CMAKE_CURRENT_SOURCE_DIR}/data/QandT.csv"
)
target_link_libraries(slipstream_codec PUBLIC Threads::Threads)

add_library(slipstream_server STATIC server/server.cpp)
target_link_libraries(slipstream_server PUBLIC slipstream_codec)

add_executable(slipstream server/main.cpp)
target_link_libraries(slipstream PRIVATE slipstream_server CLI11::CLI11)

enable_testing()
find_package(GTest REQUIRED)

add_executable(codec_test
        tests/csv_reader_test.cpp
        tests/libslipstream_codec_test.cpp
        tests/networking_test.cpp
        tests/message_examples.cpp
        tests/l1_book_test.cpp
        tests/vwap_test.cpp
)
target_link_libraries(codec_test PRIVATE slipstream_server GTest::gtest_main)

include(GoogleTest)
gtest_discover_tests(codec_test)
