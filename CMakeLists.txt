cmake_minimum_required(VERSION 3.25)
project(gnss_lab VERSION 0.2.2 LANGUAGES CXX)

find_package(OpenSSL REQUIRED)
find_package(LibArchive REQUIRED)
find_package(Boost CONFIG REQUIRED)
find_package(Threads REQUIRED)
find_package(PkgConfig REQUIRED)
pkg_check_modules(PROJ REQUIRED IMPORTED_TARGET proj)

add_library(gnss_core STATIC
    src/gnss/atom/rtcm3.cpp
    src/gnss/atom/atom.cpp
    src/gnss/time/gps_time.cpp
    src/gnss/observations/decoder.cpp
    src/gnss/rinex/rinex_nav.cpp
    src/gnss/audit.cpp
    src/gnss/os_identity.cpp
)
target_include_directories(gnss_core PUBLIC src ${Boost_INCLUDE_DIRS})
target_compile_options(gnss_core PRIVATE -std=c++26 -Wall -Wextra)
target_link_libraries(gnss_core PUBLIC OpenSSL::Crypto LibArchive::LibArchive PkgConfig::PROJ)

add_executable(gnss-lab src/main.cpp)
target_compile_options(gnss-lab PRIVATE -std=c++26 -Wall -Wextra)
target_link_libraries(gnss-lab PRIVATE gnss_core Threads::Threads)

add_executable(gnss-unit-tests tests/unit_tests.cpp)
target_compile_options(gnss-unit-tests PRIVATE -std=c++26 -Wall -Wextra)
target_link_libraries(gnss-unit-tests PRIVATE gnss_core)
