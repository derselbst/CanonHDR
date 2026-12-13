cmake_minimum_required(VERSION 3.21)

project(CanonHDR VERSION 0.1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

option(CANONHDR_BUILD_TESTS "Build unit tests (no camera/SDK required)" ON)

set(EDSDK_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/EDSDKv131900W_RAW/Windows" CACHE PATH
    "Directory containing the EDSDK package (EDSDK/Header, EDSDK[_64]/Library, ...)")

if(MSVC)
    add_compile_options(/W4 /permissive- /utf-8)
else()
    add_compile_options(-Wall -Wextra)
endif()

# ---------------------------------------------------------------------------
# SDK-independent core (exposure planning, property tables, config)
# ---------------------------------------------------------------------------
add_library(canonhdr_core STATIC
    src/ExposurePlan.cpp
    src/PropertyTables.cpp
    src/Config.cpp
)
target_include_directories(canonhdr_core PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/src)

# ---------------------------------------------------------------------------
# Canon EDSDK
# ---------------------------------------------------------------------------
if(WIN32)
    if(CMAKE_SIZEOF_VOID_P EQUAL 8)
        set(_edsdk_arch_dir "${EDSDK_ROOT}/EDSDK_64")
    else()
        set(_edsdk_arch_dir "${EDSDK_ROOT}/EDSDK")
    endif()
    set(EDSDK_INCLUDE_DIR "${EDSDK_ROOT}/EDSDK/Header" CACHE PATH "EDSDK header directory")
    set(EDSDK_LIBRARY "${_edsdk_arch_dir}/Library/EDSDK.lib" CACHE FILEPATH "EDSDK import library")
    set(EDSDK_RUNTIME_DIR "${_edsdk_arch_dir}/Dll" CACHE PATH "Directory with EDSDK DLLs copied next to the executable")
elseif(APPLE)
    set(EDSDK_INCLUDE_DIR "${EDSDK_ROOT}/EDSDK/Header" CACHE PATH "EDSDK header directory")
    set(EDSDK_LIBRARY "${EDSDK_ROOT}/EDSDK/Framework/EDSDK.framework" CACHE FILEPATH "EDSDK.framework")
    set(EDSDK_RUNTIME_DIR "" CACHE PATH "Directory copied next to the executable")
else()
    set(EDSDK_INCLUDE_DIR "${EDSDK_ROOT}/EDSDK/Header" CACHE PATH "EDSDK header directory")
    set(EDSDK_LIBRARY "${EDSDK_ROOT}/EDSDK/Library/x86_64/libEDSDK.so" CACHE FILEPATH "libEDSDK.so")
    set(EDSDK_RUNTIME_DIR "" CACHE PATH "Directory copied next to the executable")
endif()

if(EXISTS "${EDSDK_INCLUDE_DIR}/EDSDK.h" AND EXISTS "${EDSDK_LIBRARY}")
    add_library(EDSDK INTERFACE)
    add_library(EDSDK::EDSDK ALIAS EDSDK)
    target_include_directories(EDSDK INTERFACE "${EDSDK_INCLUDE_DIR}")
    target_link_libraries(EDSDK INTERFACE "${EDSDK_LIBRARY}")
    if(APPLE)
        target_compile_definitions(EDSDK INTERFACE __MACOS__)
    elseif(UNIX)
        target_compile_definitions(EDSDK INTERFACE TARGET_OS_LINUX=1)
    endif()
    set(CANONHDR_HAVE_EDSDK ON)
else()
    message(WARNING "EDSDK not found (EDSDK_INCLUDE_DIR=${EDSDK_INCLUDE_DIR}, EDSDK_LIBRARY=${EDSDK_LIBRARY}). "
                    "Only the SDK-independent core and tests are built.")
    set(CANONHDR_HAVE_EDSDK OFF)
endif()

# ---------------------------------------------------------------------------
# Application
# ---------------------------------------------------------------------------
if(CANONHDR_HAVE_EDSDK)
    find_package(Threads REQUIRED)

    add_executable(canonhdr
        src/main.cpp
        src/Sdk.cpp
        src/Camera.cpp
        src/Console.cpp
        src/Scheduler.cpp
        src/Shutdown.cpp
        src/ShotLog.cpp
    )
    target_link_libraries(canonhdr PRIVATE canonhdr_core EDSDK::EDSDK Threads::Threads)
    set_target_properties(canonhdr PROPERTIES BUILD_RPATH "$ORIGIN" INSTALL_RPATH "$ORIGIN")

    if(WIN32)
        target_compile_definitions(canonhdr PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
        target_link_libraries(canonhdr PRIVATE ole32 winmm)
    endif()

    if(EDSDK_RUNTIME_DIR AND EXISTS "${EDSDK_RUNTIME_DIR}")
        add_custom_command(TARGET canonhdr POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E copy_directory "${EDSDK_RUNTIME_DIR}" "$<TARGET_FILE_DIR:canonhdr>"
            COMMENT "Copying EDSDK runtime files")
    endif()
endif()

# ---------------------------------------------------------------------------
# Tests
# ---------------------------------------------------------------------------
if(CANONHDR_BUILD_TESTS)
    enable_testing()
    add_executable(test_exposure_plan tests/test_exposure_plan.cpp)
    target_link_libraries(test_exposure_plan PRIVATE canonhdr_core)
    add_test(NAME exposure_plan COMMAND test_exposure_plan WORKING_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR})
endif()
