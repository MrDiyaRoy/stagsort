cmake_minimum_required(VERSION 3.16)
project(stagsort VERSION 1.0.0 LANGUAGES CXX)

include(GNUInstallDirs)
include(CMakePackageConfigHelpers)

add_library(stagsort INTERFACE)
add_library(stagsort::stagsort ALIAS stagsort)

target_compile_features(stagsort INTERFACE cxx_std_17)
target_include_directories(stagsort INTERFACE
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
    $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>
)

option(STAGSORT_BUILD_TESTS "Build stagsort test suite" ON)
option(STAGSORT_BUILD_BENCHMARKS "Build stagsort benchmarks" OFF)

if(STAGSORT_BUILD_TESTS AND (CMAKE_PROJECT_NAME STREQUAL PROJECT_NAME))
    enable_testing()
    find_package(Threads REQUIRED)

    function(stagsort_configure_target target_name)
        target_link_libraries(${target_name} PRIVATE stagsort::stagsort Threads::Threads)
        if(MSVC)
            target_compile_options(${target_name} PRIVATE /W4 /WX /utf-8)
        else()
            target_compile_options(${target_name} PRIVATE
                -Wall -Wextra -Wpedantic -Wconversion -Wsign-conversion -Werror
            )
        endif()
    endfunction()

    add_executable(stagsort_test_adversarial tests/test_adversarial.cpp)
    stagsort_configure_target(stagsort_test_adversarial)
    add_test(NAME stagsort_test_adversarial COMMAND stagsort_test_adversarial)

    add_executable(stagsort_test_oom_cpp17 tests/test_oom_and_tsan.cpp)
    stagsort_configure_target(stagsort_test_oom_cpp17)
    add_test(NAME stagsort_test_oom_cpp17 COMMAND stagsort_test_oom_cpp17)

    add_executable(stagsort_test_oom_cpp20 tests/test_oom_and_tsan.cpp)
    target_compile_features(stagsort_test_oom_cpp20 PRIVATE cxx_std_20)
    stagsort_configure_target(stagsort_test_oom_cpp20)
    add_test(NAME stagsort_test_oom_cpp20 COMMAND stagsort_test_oom_cpp20)
endif()

if(STAGSORT_BUILD_BENCHMARKS)
    add_executable(stagsort_bench benchmarks/bench_suite.cpp)
    target_link_libraries(stagsort_bench PRIVATE stagsort::stagsort)
    if(NOT MSVC)
        target_compile_options(stagsort_bench PRIVATE -O3 -Wall -Wextra -Wno-implicit-fallthrough)
    else()
        target_compile_options(stagsort_bench PRIVATE /O2 /W4)
    endif()
endif()

install(TARGETS stagsort EXPORT stagsortTargets)
install(DIRECTORY include/ DESTINATION ${CMAKE_INSTALL_INCLUDEDIR})

install(EXPORT stagsortTargets
    FILE stagsortTargets.cmake
    NAMESPACE stagsort::
    DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/stagsort
)

configure_package_config_file(
    ${CMAKE_CURRENT_SOURCE_DIR}/cmake/stagsortConfig.cmake.in
    ${CMAKE_CURRENT_BINARY_DIR}/stagsortConfig.cmake
    INSTALL_DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/stagsort
)

write_basic_package_version_file(
    ${CMAKE_CURRENT_BINARY_DIR}/stagsortConfigVersion.cmake
    VERSION ${PROJECT_VERSION}
    COMPATIBILITY SameMajorVersion
    ARCH_INDEPENDENT
)

install(FILES
    ${CMAKE_CURRENT_BINARY_DIR}/stagsortConfig.cmake
    ${CMAKE_CURRENT_BINARY_DIR}/stagsortConfigVersion.cmake
    DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/stagsort
)
