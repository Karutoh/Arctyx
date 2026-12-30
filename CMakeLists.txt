cmake_minimum_required(VERSION 3.18.4)
project(Arctyx C CXX)

if (WIN32)
    set(IS_OS_WINDOWS TRUE)
    set(USER_HOME_DIRECTORY $ENV{USERPROFILE})
    message("Building for the Windows operating system.")
elseif (APPLE)
    set(IS_OS_MAC TRUE)
    set(USER_HOME_DIRECTORY $ENV{HOME})
    message("Building for the Mac operating system.")
elseif (UNIX)
    set(IS_OS_LINUX TRUE)
    set(USER_HOME_DIRECTORY $ENV{HOME})
    add_compile_options($<$<COMPILE_LANGUAGE:CXX>:-Wno-stringop-overflow>)
    message("Building for the Linux operating system.")
endif ()

if (${CMAKE_SYSTEM_PROCESSOR} STREQUAL "AMD64" OR ${CMAKE_SYSTEM_PROCESSOR} STREQUAL "x86_64")
    message("Building for AMD64 architecture.")
    set(IS_ARCH_AMD64 TRUE)
elseif ("${CMAKE_SYSTEM_PROCESSOR}" STREQUAL "ARM64" OR "${CMAKE_SYSTEM_PROCESSOR}" STREQUAL "aarch64")
    message("Building for ARM64 architecture.")
    set(IS_ARCH_ARM64 TRUE)
endif ()

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)

if (MSVC)
    add_compile_options(/utf-8 /Zc:__cplusplus /EHsc /permissive-)
    add_compile_definitions(_CRT_SECURE_NO_WARNINGS NOMINMAX)
endif ()

if (WIN32)
    set(CMAKE_WINDOWS_EXPORT_ALL_SYMBOLS ON)
elseif (APPLE)
    set(CMAKE_MACOSX_RPATH ON)
    set(CMAKE_BUILD_WITH_INSTALL_RPATH ON)
    set(CMAKE_INSTALL_RPATH "@executable_path")
    set(ARCTYX_PLUGIN_RPATH "@loader_path/../..")
elseif (UNIX)
    set(CMAKE_BUILD_WITH_INSTALL_RPATH ON)
    set(CMAKE_INSTALL_RPATH "$ORIGIN")
    set(ARCTYX_PLUGIN_RPATH "$ORIGIN/../..")
endif ()

set(EHS_DIR "${PROJECT_SOURCE_DIR}/third_party/ehs")
set(EHS_SOURCES
        ${EHS_DIR}/src/EHS.cpp
        ${EHS_DIR}/src/Log.cpp
        ${EHS_DIR}/src/Version.cpp
        ${EHS_DIR}/src/Util.cpp
        ${EHS_DIR}/src/io/Console.cpp
        ${EHS_DIR}/src/io/BaseFile.cpp
)

if (IS_OS_WINDOWS)
    list(APPEND EHS_SOURCES
            ${EHS_DIR}/src/system/Open_W32.cpp
            ${EHS_DIR}/src/io/File_W32.cpp
            ${EHS_DIR}/src/io/Directory_W32.cpp
    )
elseif (IS_OS_LINUX OR IS_OS_MAC)
    list(APPEND EHS_SOURCES
            ${EHS_DIR}/src/system/Open_UNX.cpp
            ${EHS_DIR}/src/io/File_UNX.cpp
            ${EHS_DIR}/src/io/Directory_LNX.cpp
    )
endif ()

add_library(Arctyx SHARED
        include/arctyx/linker/formats/ELF_Architecture.h
        src/linker/formats/ELF_Sym.cpp include/arctyx/linker/formats/ELF_Sym.h
        src/linker/formats/ELF_Section.cpp include/arctyx/linker/formats/ELF_Section.h
        src/linker/formats/ELF_Program.cpp include/arctyx/linker/formats/ELF_Program.h
        src/linker/formats/ELF.cpp include/arctyx/linker/formats/ELF.h
        src/linker/Linker.cpp include/arctyx/linker/Linker.h
        src/linker/UnixDynamic.cpp
        src/linker/ArctyxLib.cpp include/arctyx/linker/ArctyxLib.h
        src/compiler/Compiler.cpp include/arctyx/compiler/Compiler.h
        src/compiler/Architecture.cpp include/arctyx/compiler/Architecture.h
        src/compiler/Instruction.cpp include/arctyx/compiler/Instruction.h
        src/compiler/Language.cpp include/arctyx/compiler/Language.h
        src/compiler/Token.cpp include/arctyx/compiler/Token.h
        src/Arctyx.cpp include/arctyx/Arctyx.h
        src/compiler/Interpretation.cpp
        include/arctyx/compiler/Interpretation.h
        src/compiler/Keyword.cpp
        include/arctyx/compiler/Keyword.h
        include/arctyx/compiler/Symbol.h
        src/compiler/Symbol.cpp
        include/arctyx/compiler/Target.h
        src/compiler/Target.cpp
        include/arctyx/compiler/DebugInfo.h
        src/compiler/DebugInfo.cpp
        include/arctyx/compiler/Primitive.h
        src/compiler/Primitive.cpp
        include/arctyx/compiler/Register.h
        src/compiler/Register.cpp
        include/arctyx/compiler/Operator.h
        src/compiler/Operator.cpp
        include/arctyx/compiler/StackItem.h
        src/compiler/StackItem.cpp
        include/arctyx/compiler/Stack.h
        src/compiler/Stack.cpp
        include/arctyx/compiler/StackParam.h
        src/compiler/StackParam.cpp
		include/arctyx/compiler/Scope.h
		src/compiler/Scope.cpp
		include/arctyx/compiler/Section.h
		src/compiler/Section.cpp
        ${EHS_SOURCES}
)

# ArctyxTools loads plugins from the directory that contains the executable.
# Single-config generators write the tool into the build root. Multi-config
# generators write it into <build>/<Config>/.
if (CMAKE_CONFIGURATION_TYPES)
    set(ARCTYX_TOOL_DIR "${CMAKE_BINARY_DIR}/$<CONFIG>")
else ()
    set(ARCTYX_TOOL_DIR "${CMAKE_BINARY_DIR}")
endif ()

add_library(x64Arch SHARED
        src/x64Arch.cpp
)

set_target_properties(x64Arch PROPERTIES
        LIBRARY_OUTPUT_DIRECTORY "${ARCTYX_TOOL_DIR}/plugins/architectures"
        RUNTIME_OUTPUT_DIRECTORY "${ARCTYX_TOOL_DIR}/plugins/architectures"
        INSTALL_RPATH "${ARCTYX_PLUGIN_RPATH}"
        BUILD_RPATH "${ARCTYX_PLUGIN_RPATH}"
)

add_library(aarch64Arch SHARED
        src/aarch64Arch.cpp
)

set_target_properties(aarch64Arch PROPERTIES
        LIBRARY_OUTPUT_DIRECTORY "${ARCTYX_TOOL_DIR}/plugins/architectures"
        RUNTIME_OUTPUT_DIRECTORY "${ARCTYX_TOOL_DIR}/plugins/architectures"
        INSTALL_RPATH "${ARCTYX_PLUGIN_RPATH}"
        BUILD_RPATH "${ARCTYX_PLUGIN_RPATH}"
)

add_library(ArctyxLang SHARED
        include/arctyxLang/ArctyxCompiler.h src/ArctyxCompiler.cpp
        include/arctyxLang/EmitArch.h src/EmitArch.cpp
        src/ArctyxLang.cpp
        src/Templates.cpp
)

set_target_properties(ArctyxLang PROPERTIES
        LIBRARY_OUTPUT_DIRECTORY "${ARCTYX_TOOL_DIR}/plugins/languages"
        RUNTIME_OUTPUT_DIRECTORY "${ARCTYX_TOOL_DIR}/plugins/languages"
        INSTALL_RPATH "${ARCTYX_PLUGIN_RPATH}"
        BUILD_RPATH "${ARCTYX_PLUGIN_RPATH}"
)

add_executable(ArctyxTools
        src/main.cpp
)

target_include_directories(Arctyx PUBLIC
        "${PROJECT_SOURCE_DIR}/include"
        "${EHS_DIR}/include"
)

if (IS_OS_LINUX OR IS_OS_MAC)
    target_link_libraries(Arctyx PUBLIC ${CMAKE_DL_LIBS})
elseif (IS_OS_WINDOWS)
    target_compile_definitions(Arctyx PRIVATE EHS_LIB_EXPORT)
    target_compile_definitions(ArctyxTools PRIVATE EHS_LIB_IMPORT)
    target_compile_definitions(x64Arch PRIVATE EHS_LIB_IMPORT)
    target_compile_definitions(aarch64Arch PRIVATE EHS_LIB_IMPORT)
    target_compile_definitions(ArctyxLang PRIVATE EHS_LIB_IMPORT)
endif()

target_link_libraries(x64Arch PRIVATE Arctyx)
target_link_libraries(aarch64Arch PRIVATE Arctyx)
target_link_libraries(ArctyxLang PRIVATE Arctyx)
target_link_libraries(ArctyxTools PRIVATE Arctyx)

file(GLOB ARCTYX_HEAP_UNITS CONFIGURE_DEPENDS "${PROJECT_SOURCE_DIR}/Heap*.actx")
set(ARCTYX_HEAP_COPIES)
foreach (heap_src ${ARCTYX_HEAP_UNITS})
    get_filename_component(heap_name "${heap_src}" NAME)
    set(heap_dst "${CMAKE_BINARY_DIR}/${heap_name}")
    add_custom_command(
            OUTPUT "${heap_dst}"
            COMMAND ${CMAKE_COMMAND} -E copy_if_different "${heap_src}" "${heap_dst}"
            DEPENDS "${heap_src}"
            COMMENT "Copying ${heap_name} to the build directory"
    )
    list(APPEND ARCTYX_HEAP_COPIES "${heap_dst}")
endforeach ()
add_custom_target(ArctyxHeapUnits ALL DEPENDS ${ARCTYX_HEAP_COPIES})
add_dependencies(ArctyxTools ArctyxHeapUnits)

# The build runs the test script whenever the compiler, a test or the script changed.
option(ARCTYX_RUN_TESTS "Run scripts/run-tests.sh as part of the build" ON)
if (ARCTYX_RUN_TESTS AND NOT CMAKE_CROSSCOMPILING)
    if (WIN32)
        # The bash in System32 belongs to WSL and cannot use Windows paths.
        find_program(ARCTYX_BASH bash
                PATHS "$ENV{ProgramFiles}/Git/bin" "$ENV{LOCALAPPDATA}/Programs/Git/bin"
                NO_DEFAULT_PATH)
    else ()
        find_program(ARCTYX_BASH bash)
    endif ()

    if (ARCTYX_BASH)
        file(GLOB_RECURSE ARCTYX_TEST_FILES CONFIGURE_DEPENDS "${PROJECT_SOURCE_DIR}/tests/*")
        set(ARCTYX_TEST_STAMP "${CMAKE_BINARY_DIR}/tests-passed.stamp")
        add_custom_command(
                OUTPUT "${ARCTYX_TEST_STAMP}"
                COMMAND ${CMAKE_COMMAND}
                        "-DBASH=${ARCTYX_BASH}"
                        "-DSCRIPT=${PROJECT_SOURCE_DIR}/scripts/run-tests.sh"
                        "-DTOOL=$<TARGET_FILE:ArctyxTools>"
                        "-DTESTS=${PROJECT_SOURCE_DIR}/tests"
                        "-DOUT=${ARCTYX_TOOL_DIR}/test-out"
                        "-DLOG=${CMAKE_BINARY_DIR}/tests.log"
                        "-DSTAMP=${ARCTYX_TEST_STAMP}"
                        -P "${PROJECT_SOURCE_DIR}/cmake/RunTests.cmake"
                DEPENDS
                        Arctyx ArctyxTools ArctyxLang x64Arch aarch64Arch
                        ${ARCTYX_HEAP_COPIES}
                        ${ARCTYX_TEST_FILES}
                        "${PROJECT_SOURCE_DIR}/scripts/run-tests.sh"
                        "${PROJECT_SOURCE_DIR}/cmake/RunTests.cmake"
                COMMENT "Running the Arctyx tests"
                VERBATIM
        )
        add_custom_target(ArctyxTests ALL DEPENDS "${ARCTYX_TEST_STAMP}")
        add_dependencies(ArctyxTests ArctyxHeapUnits)
    else ()
        message(STATUS "bash was not found, so the build does not run the tests.")
    endif ()
endif ()
