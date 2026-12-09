cmake_minimum_required(VERSION 3.21)
project(keel_xls VERSION 1.1.0 LANGUAGES CXX)

option(KEEL_XLS_NO_EXCEPTIONS_RTTI "Compile keel_xls without C++ exceptions and RTTI" OFF)
option(KEEL_XLS_WARNINGS_AS_ERRORS "Treat compiler warnings as errors in keel_xls" ${PROJECT_IS_TOP_LEVEL})
option(KEEL_XLS_BUILD_TESTS "Build keel_xls unit tests and header purity checks" ${PROJECT_IS_TOP_LEVEL})

if(NOT TARGET keel::keel)
    find_package(keel QUIET CONFIG)
endif()
if(NOT TARGET keel::keel)
    include(FetchContent)
    if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/../keel/CMakeLists.txt" AND NOT DEFINED FETCHCONTENT_SOURCE_DIR_KEEL)
        set(FETCHCONTENT_SOURCE_DIR_KEEL "${CMAKE_CURRENT_SOURCE_DIR}/../keel" CACHE PATH "Local keel checkout")
    endif()
    if(KEEL_XLS_NO_EXCEPTIONS_RTTI)
        set(KEEL_NO_EXCEPTIONS_RTTI ON CACHE BOOL "" FORCE)
    endif()
    set(KEEL_BUILD_TESTS OFF CACHE BOOL "" FORCE)
    FetchContent_Declare(
        keel
        GIT_REPOSITORY https://github.com/keelcpp/keel.git
        GIT_TAG        main
    )
    FetchContent_MakeAvailable(keel)
endif()

if(NOT TARGET keel::compress)
    find_package(keel_compress QUIET CONFIG)
    if(TARGET keel::keel_compress AND NOT TARGET keel::compress)
        add_library(keel::compress ALIAS keel::keel_compress)
    endif()
endif()
if(NOT TARGET keel::compress)
    include(FetchContent)
    if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/../compress/CMakeLists.txt" AND NOT DEFINED FETCHCONTENT_SOURCE_DIR_KEEL_COMPRESS)
        set(FETCHCONTENT_SOURCE_DIR_KEEL_COMPRESS "${CMAKE_CURRENT_SOURCE_DIR}/../compress" CACHE PATH "Local keel_compress checkout")
    endif()
    if(KEEL_XLS_NO_EXCEPTIONS_RTTI)
        set(KEEL_COMPRESS_NO_EXCEPTIONS_RTTI ON CACHE BOOL "" FORCE)
    endif()
    set(KEEL_COMPRESS_BUILD_TESTS OFF CACHE BOOL "" FORCE)
    FetchContent_Declare(
        keel_compress
        GIT_REPOSITORY https://github.com/keelcpp/compress.git
        GIT_TAG        main
    )
    FetchContent_MakeAvailable(keel_compress)
endif()

add_library(keel_xls STATIC
    src/biff8.cpp
    src/xlsx_read.cpp
    src/xlsx_write.cpp
)
add_library(keel::xls ALIAS keel_xls)

target_link_libraries(keel_xls
    PUBLIC keel::keel
    PRIVATE keel::compress
)

target_compile_features(keel_xls PUBLIC cxx_std_20)
set_target_properties(keel_xls PROPERTIES
    CXX_STANDARD 20
    CXX_STANDARD_REQUIRED ON
    CXX_EXTENSIONS OFF
    POSITION_INDEPENDENT_CODE ON
)

target_include_directories(keel_xls PUBLIC
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
    $<INSTALL_INTERFACE:include>
)

if(MSVC)
    if(KEEL_XLS_NO_EXCEPTIONS_RTTI)
        string(REGEX REPLACE "/EH[a-z]+" "" CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS}")
        string(REGEX REPLACE "/GR" "" CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS}")
        target_compile_options(keel_xls PUBLIC /EHs-c- /GR-)
        target_compile_definitions(keel_xls PUBLIC _HAS_EXCEPTIONS=0)
    endif()
else()
    if(KEEL_XLS_NO_EXCEPTIONS_RTTI)
        target_compile_options(keel_xls PUBLIC -fno-exceptions -fno-rtti)
    endif()
endif()

if(KEEL_XLS_BUILD_TESTS)
    enable_testing()
endif()

if(COMMAND keel_enforce_guidelines)
    keel_enforce_guidelines(keel_xls
        SCOPE ALL
        BAN_STL ON
        BAN_RAW_INTS ALL
        BAN_RAW_FLOATS ALL
        BAN_ARITHMETIC_STATIC_CAST ALL
        ALLOW_STDEXCEPT OFF
        HEADERS_DIR "${CMAKE_CURRENT_SOURCE_DIR}/include"
        SCAN_DIRS "${CMAKE_CURRENT_SOURCE_DIR}/src"
        STANDALONE_HEADERS ${KEEL_XLS_BUILD_TESTS}
        TEST_NAME test_guidelines_headers
        WARNINGS ON
        WARNINGS_AS_ERRORS ${KEEL_XLS_WARNINGS_AS_ERRORS}
    )
endif()

include(CMakePackageConfigHelpers)
install(TARGETS keel_xls EXPORT keel_xlsTargets
    ARCHIVE DESTINATION lib
    LIBRARY DESTINATION lib
    RUNTIME DESTINATION bin
)
install(DIRECTORY include/keel DESTINATION include)
install(EXPORT keel_xlsTargets
    FILE keel_xlsTargets.cmake
    NAMESPACE keel::
    DESTINATION lib/cmake/keel_xls
)
configure_package_config_file(
    "${CMAKE_CURRENT_SOURCE_DIR}/cmake/keel_xlsConfig.cmake.in"
    "${CMAKE_CURRENT_BINARY_DIR}/keel_xlsConfig.cmake"
    INSTALL_DESTINATION lib/cmake/keel_xls
)
write_basic_package_version_file(
    "${CMAKE_CURRENT_BINARY_DIR}/keel_xlsConfigVersion.cmake"
    VERSION ${PROJECT_VERSION}
    COMPATIBILITY SameMinorVersion
)
install(FILES
    "${CMAKE_CURRENT_BINARY_DIR}/keel_xlsConfig.cmake"
    "${CMAKE_CURRENT_BINARY_DIR}/keel_xlsConfigVersion.cmake"
    DESTINATION lib/cmake/keel_xls
)

if(KEEL_XLS_BUILD_TESTS)
    add_executable(test_xls tests/test_xls.cpp)
    target_link_libraries(test_xls PRIVATE keel::xls)
    if(COMMAND keel_enforce_guidelines)
        keel_enforce_guidelines(test_xls
            SCOPE ALL
            BAN_STL ON
            BAN_RAW_INTS ALL
            BAN_RAW_FLOATS ALL
            BAN_ARITHMETIC_STATIC_CAST ALL
            ALLOW_STDEXCEPT OFF
            WARNINGS ON
            WARNINGS_AS_ERRORS ${KEEL_XLS_WARNINGS_AS_ERRORS}
        )
    endif()
    add_test(NAME test_xls COMMAND test_xls)

    get_target_property(KEEL_CORE_INC_DIRS keel::keel INTERFACE_INCLUDE_DIRECTORIES)
    set(KEEL_CORE_INC_CLEAN "")
    foreach(IDIR IN LISTS KEEL_CORE_INC_DIRS)
        string(REGEX REPLACE "\\$<BUILD_INTERFACE:([^>]+)>" "\\1" IDIR_STRIPPED "${IDIR}")
        if(NOT IDIR_STRIPPED MATCHES "\\$<INSTALL_INTERFACE:" AND EXISTS "${IDIR_STRIPPED}")
            list(APPEND KEEL_CORE_INC_CLEAN "${IDIR_STRIPPED}")
        endif()
    endforeach()
    string(REPLACE ";" "|" KEEL_DEP_INC_JOINED "${KEEL_CORE_INC_CLEAN}")
    string(REPLACE ";" "|" KEEL_STD_INC_JOINED "${CMAKE_CXX_STANDARD_INCLUDE_DIRECTORIES}")

    add_test(
        NAME test_header_purity
        COMMAND ${CMAKE_COMMAND}
            "-DKEEL_INCLUDE_DIR=${CMAKE_CURRENT_SOURCE_DIR}/include"
            "-DKEEL_DEP_INC_DIRS=${KEEL_DEP_INC_JOINED}"
            "-DCOMPILER_PATH=${CMAKE_CXX_COMPILER}"
            "-DCOMPILER_ID=${CMAKE_CXX_COMPILER_ID}"
            "-DSTD_INC_DIRS=${KEEL_STD_INC_JOINED}"
            "-DCMAKE_BINARY_DIR=${CMAKE_CURRENT_BINARY_DIR}"
            -P "${CMAKE_CURRENT_SOURCE_DIR}/cmake/CheckHeaderPurity.cmake"
    )
endif()
