cmake_minimum_required(VERSION 3.16)

project(OurZip VERSION 0.1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)
set(CMAKE_AUTOUIC ON)
set(CMAKE_AUTOUIC_SEARCH_PATHS
    ${CMAKE_CURRENT_SOURCE_DIR}/ui
)

find_package(Qt5 REQUIRED COMPONENTS Core Widgets Concurrent)

set(BUILD_SHARED_LIBS OFF CACHE BOOL "" FORCE)
set(ZLIB_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)

add_subdirectory(third_party/zlib)

set(QUAZIP_SOURCES
    third_party/quazip/quazip/unzip.c
    third_party/quazip/quazip/zip.c
    third_party/quazip/quazip/JlCompress.cpp
    third_party/quazip/quazip/QuaCompress.cpp
    third_party/quazip/quazip/QuaExtract.cpp
    third_party/quazip/quazip/qioapi.cpp
    third_party/quazip/quazip/quaadler32.cpp
    third_party/quazip/quazip/quachecksum32.cpp
    third_party/quazip/quazip/quacrc32.cpp
    third_party/quazip/quazip/quagzipfile.cpp
    third_party/quazip/quazip/quaziodevice.cpp
    third_party/quazip/quazip/quazip.cpp
    third_party/quazip/quazip/quazip_textcodec.cpp
    third_party/quazip/quazip/quazipdir.cpp
    third_party/quazip/quazip/quazipfile.cpp
    third_party/quazip/quazip/quazipfileinfo.cpp
    third_party/quazip/quazip/quazipnewinfo.cpp
)

set(QUAZIP_HEADERS
    third_party/quazip/quazip/JlCompress.h
    third_party/quazip/quazip/QuaCompress.h
    third_party/quazip/quazip/QuaExtract.h
    third_party/quazip/quazip/ioapi.h
    third_party/quazip/quazip/minizip_crypt.h
    third_party/quazip/quazip/quaadler32.h
    third_party/quazip/quazip/quachecksum32.h
    third_party/quazip/quazip/quacrc32.h
    third_party/quazip/quazip/quagzipfile.h
    third_party/quazip/quazip/quaziodevice.h
    third_party/quazip/quazip/quazip.h
    third_party/quazip/quazip/quazip_global.h
    third_party/quazip/quazip/quazip_qt_compat.h
    third_party/quazip/quazip/quazip_textcodec.h
    third_party/quazip/quazip/quazipdir.h
    third_party/quazip/quazip/quazipfile.h
    third_party/quazip/quazip/quazipfileinfo.h
    third_party/quazip/quazip/quazipnewinfo.h
    third_party/quazip/quazip/unzip.h
    third_party/quazip/quazip/zip.h
)

add_library(QuaZipVendor STATIC ${QUAZIP_SOURCES} ${QUAZIP_HEADERS})
add_library(QuaZip::QuaZip ALIAS QuaZipVendor)
target_include_directories(QuaZipVendor PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/third_party/quazip
    ${CMAKE_CURRENT_SOURCE_DIR}/third_party/quazip/quazip
)
target_compile_definitions(QuaZipVendor PUBLIC
    QUAZIP_STATIC
    QUAZIP_CAN_USE_QTEXTCODEC
)
target_link_libraries(QuaZipVendor PUBLIC
    Qt5::Core
    zlibstatic
)
if(MSVC)
    target_compile_options(QuaZipVendor PRIVATE /utf-8)
endif()

add_library(OurZipCore STATIC
    src/util/FileUtil.cpp
    src/util/FileUtil.h
    src/util/ZipUtil.cpp
    src/util/ZipUtil.h
)
target_include_directories(OurZipCore PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/src
)
target_link_libraries(OurZipCore PUBLIC
    Qt5::Core
    QuaZip::QuaZip
)
if(MSVC)
    target_compile_options(OurZipCore PRIVATE /utf-8)
endif()

set(PROJECT_SOURCES
    src/main.cpp
    src/MainWindow.cpp
    src/MainWindow.h
    src/workers/ZipWorker.cpp
    src/workers/ZipWorker.h
    ui/MainWindow.ui
    resources/app.qrc
)

add_executable(OurZip WIN32 ${PROJECT_SOURCES})

target_include_directories(OurZip PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/src
)

target_link_libraries(OurZip PRIVATE
    Qt5::Core
    Qt5::Widgets
    Qt5::Concurrent
    OurZipCore
)
if(MSVC)
    target_compile_options(OurZip PRIVATE /utf-8)
endif()

add_executable(OurZipSmokeTest
    tests/SmokeTest.cpp
)
target_include_directories(OurZipSmokeTest PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/src
)
target_link_libraries(OurZipSmokeTest PRIVATE
    Qt5::Core
    OurZipCore
)
if(MSVC)
    target_compile_options(OurZipSmokeTest PRIVATE /utf-8)
endif()
