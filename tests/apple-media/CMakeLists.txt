cmake_minimum_required(VERSION 3.21)
project(AppleMediaTests LANGUAGES CXX)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_AUTOMOC ON)
find_package(Qt6 REQUIRED COMPONENTS Widgets Network Test)
find_package(ZLIB REQUIRED)
find_package(Python3 REQUIRED COMPONENTS Interpreter)
enable_testing()
set(core ../../src/core)
set(dialog ../../src/dialog)
add_executable(media-tests media.cpp
    ${core}/runtime-paths.cpp ${core}/package-catalog.cpp ${core}/package-store.cpp
    ${core}/android-content-store.cpp ${core}/android-zip-reader.cpp
    ${core}/update-transfer.cpp ${core}/update-catalog.cpp
    ${dialog}/android-content-dialog.cpp ${dialog}/update-dialog.cpp)
target_include_directories(media-tests PRIVATE ${core} ${dialog})
target_compile_definitions(media-tests PRIVATE QSAN_APPLE_MEDIA QSAN_MEDIA_MANIFEST_URL="")
target_link_libraries(media-tests PRIVATE Qt6::Widgets Qt6::Network Qt6::Test ZLIB::ZLIB)
add_test(NAME fixtures COMMAND Python3::Interpreter ${CMAKE_CURRENT_SOURCE_DIR}/fixtures.py)
add_test(NAME media COMMAND media-tests)
set_tests_properties(media PROPERTIES DEPENDS fixtures TIMEOUT 300
    ENVIRONMENT "QT_QPA_PLATFORM=offscreen;HOME=${CMAKE_CURRENT_BINARY_DIR}/home")
add_executable(catalog-test ../updates/catalog.cpp ${core}/update-catalog.cpp)
target_include_directories(catalog-test PRIVATE ${core})
target_link_libraries(catalog-test PRIVATE Qt6::Core)
add_test(NAME catalog COMMAND catalog-test)
