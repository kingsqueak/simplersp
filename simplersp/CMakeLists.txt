# SPDX-License-Identifier: GPL-2.0-or-later
#
# simplersp: SDRplay's API 3.15 on top of libmirisdr. Part of the libmirisdr build when
# ENABLE_SIMPLERSP is on.

set(SIMPLERSP_SANITIZE "" CACHE STRING "Sanitizers for simplersp and its tests, such as address,undefined or thread")

# The only names the library gives out. libmirisdr is linked into it, and a program may
# have another copy of that loaded.
set(SIMPLERSP_FUNCTIONS
    Open Close ApiVersion LockDeviceApi UnlockDeviceApi GetDevices SelectDevice ReleaseDevice
    GetErrorString GetLastError GetLastErrorByType DisableHeartbeat DebugEnable GetDeviceParams
    Init Uninit Update SwapRspDuoActiveTuner SwapRspDuoDualTunerModeSampleRate SwapRspDuoMode)

set(_mac "")
set(_elf "{\n  global:\n")
set(_def "EXPORTS\n")
foreach(_f ${SIMPLERSP_FUNCTIONS})
    string(APPEND _mac "_sdrplay_api_${_f}\n")
    string(APPEND _elf "    sdrplay_api_${_f};\n")
    string(APPEND _def "    sdrplay_api_${_f}\n")
endforeach()
string(APPEND _elf "  local: *;\n};\n")

# Compiled once for the library and the tests. Tests of the inside link these, as the library
# does not give it out
add_library(simplersp_objects OBJECT
    src/api.cpp
    src/errors.cpp
    src/library.cpp
    src/locks.cpp
    src/parameters.cpp
    src/samples.cpp
    src/agc.cpp
    src/real_usb.cpp
    src/receiver.cpp
    src/settings.cpp
    src/stream.cpp
)
target_include_directories(simplersp_objects PUBLIC include src)
target_compile_definitions(simplersp_objects PRIVATE mirisdr_STATIC)
set_target_properties(simplersp_objects PROPERTIES POSITION_INDEPENDENT_CODE ON)

set(_libraries mirisdr_static ${LIBUSB_LIBRARIES} ${CMAKE_THREAD_LIBS_INIT} ${CMAKE_DL_LIBS})

add_library(simplersp SHARED $<TARGET_OBJECTS:simplersp_objects>)
target_include_directories(simplersp PUBLIC include)
target_link_libraries(simplersp PRIVATE ${_libraries})

if(WIN32)
    file(GENERATE OUTPUT ${CMAKE_CURRENT_BINARY_DIR}/simplersp.def CONTENT "${_def}")
    target_sources(simplersp PRIVATE ${CMAKE_CURRENT_BINARY_DIR}/simplersp.def)
    # simplersp.dll with MinGW too, which would put lib in front
    set_target_properties(simplersp PROPERTIES PREFIX "")
elseif(APPLE)
    file(GENERATE OUTPUT ${CMAKE_CURRENT_BINARY_DIR}/exports.txt CONTENT "${_mac}")
    target_link_options(simplersp PRIVATE "LINKER:-exported_symbols_list,${CMAKE_CURRENT_BINARY_DIR}/exports.txt")
else()
    file(GENERATE OUTPUT ${CMAKE_CURRENT_BINARY_DIR}/exports.map CONTENT "${_elf}")
    target_link_options(simplersp PRIVATE "LINKER:--version-script=${CMAKE_CURRENT_BINARY_DIR}/exports.map")
endif()

# The flags for every target here, the tests included
function(simplersp_options target)
    set_target_properties(${target} PROPERTIES
        C_STANDARD 11 C_STANDARD_REQUIRED ON C_EXTENSIONS OFF
        CXX_STANDARD 17 CXX_STANDARD_REQUIRED ON CXX_EXTENSIONS OFF)
    if(MSVC)
        target_compile_options(${target} PRIVATE /W4)
    else()
        target_compile_options(${target} PRIVATE -Wall -Wextra -Wunused)
        # outside the API everything stays inside
        if(NOT WIN32)
            target_compile_options(${target} PRIVATE -fvisibility=hidden)
        endif()
    endif()
    if(SIMPLERSP_SANITIZE)
        target_compile_options(${target} PRIVATE -g -fno-omit-frame-pointer
            -fsanitize=${SIMPLERSP_SANITIZE} -fno-sanitize-recover=all)
        target_link_options(${target} PRIVATE -fsanitize=${SIMPLERSP_SANITIZE})
    endif()
endfunction()
simplersp_options(simplersp_objects)
simplersp_options(simplersp)

# For trying programs made for SDRplay's library as they are. Stays in the build folder
if(WIN32)
    set(_name sdrplay_api.dll)
else()
    set(_name libsdrplay_api${CMAKE_SHARED_LIBRARY_SUFFIX})
endif()
option(SIMPLERSP_TEST_COPY "Copy simplersp under SDRplay's file name to simplersp/copy in the build folder" OFF)
set(SIMPLERSP_TEST_COPY_NAME ${_name} CACHE STRING "The file name of that copy")
if(SIMPLERSP_TEST_COPY)
    add_custom_command(TARGET simplersp POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E make_directory ${CMAKE_CURRENT_BINARY_DIR}/copy
        COMMAND ${CMAKE_COMMAND} -E copy $<TARGET_FILE:simplersp>
                ${CMAKE_CURRENT_BINARY_DIR}/copy/${SIMPLERSP_TEST_COPY_NAME}
        VERBATIM)
endif()

# Not next to SDRplay's header, which has the same name
install(FILES include/sdrplay_api.h DESTINATION ${CMAKE_INSTALL_INCLUDEDIR}/simplersp)
install(TARGETS simplersp
    LIBRARY DESTINATION ${CMAKE_INSTALL_LIBDIR}
    ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR}
    RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})

# Gives idle receivers back to SDRplay's own software (4.17). It opens receivers, so no test runs it
add_executable(simplersp_handback tools/simplersp_handback.c)
target_link_libraries(simplersp_handback PRIVATE simplersp)
simplersp_options(simplersp_handback)
install(TARGETS simplersp_handback RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})

########################################################################
# Tests. None of them lists or opens a receiver
########################################################################
add_executable(simplersp_test_header tests/test_header.c)
target_link_libraries(simplersp_test_header PRIVATE simplersp)
target_include_directories(simplersp_test_header PRIVATE src)
simplersp_options(simplersp_test_header)
add_test(NAME simplersp_header COMMAND simplersp_test_header)

add_executable(simplersp_test_wrong_use tests/test_wrong_use.cpp tests/from_c.c)
target_link_libraries(simplersp_test_wrong_use PRIVATE simplersp ${CMAKE_THREAD_LIBS_INIT})
simplersp_options(simplersp_test_wrong_use)
add_test(NAME simplersp_wrong_use COMMAND simplersp_test_wrong_use)

# With its own copy of the library's inside, on made-up receivers
add_executable(simplersp_test_receivers tests/test_receivers.cpp $<TARGET_OBJECTS:simplersp_objects>)
target_include_directories(simplersp_test_receivers PRIVATE include src)
target_link_libraries(simplersp_test_receivers PRIVATE ${_libraries})
simplersp_options(simplersp_test_receivers)
add_test(NAME simplersp_receivers COMMAND simplersp_test_receivers)

# The hand-back tool, run against made-up receivers
add_executable(simplersp_test_handback tests/test_handback.cpp tests/handback_main.c $<TARGET_OBJECTS:simplersp_objects>)
target_include_directories(simplersp_test_handback PRIVATE include src)
target_link_libraries(simplersp_test_handback PRIVATE ${_libraries})
simplersp_options(simplersp_test_handback)
add_test(NAME simplersp_handback COMMAND simplersp_test_handback)

add_executable(simplersp_test_agc tests/test_agc.cpp src/agc.cpp)
target_include_directories(simplersp_test_agc PRIVATE include src)
simplersp_options(simplersp_test_agc)
add_test(NAME simplersp_agc COMMAND simplersp_test_agc)

add_executable(simplersp_test_samples tests/test_samples.cpp src/samples.cpp)
target_include_directories(simplersp_test_samples PRIVATE src)
simplersp_options(simplersp_test_samples)
add_test(NAME simplersp_samples COMMAND simplersp_test_samples)

add_executable(simplersp_test_stream tests/test_stream.cpp $<TARGET_OBJECTS:simplersp_objects>)
target_include_directories(simplersp_test_stream PRIVATE include src)
target_link_libraries(simplersp_test_stream PRIVATE ${_libraries})
simplersp_options(simplersp_test_stream)
add_test(NAME simplersp_stream COMMAND simplersp_test_stream)
# it measures times
set_tests_properties(simplersp_stream PROPERTIES RUN_SERIAL TRUE)

# What the library gives out, against the list above
if(NOT WIN32 AND CMAKE_NM)
    add_test(NAME simplersp_exports COMMAND ${CMAKE_COMMAND}
        -DNM=${CMAKE_NM} -DAPPLE=${APPLE} -DLIBRARY=$<TARGET_FILE:simplersp> "-DFUNCTIONS=${SIMPLERSP_FUNCTIONS}"
        -P ${CMAKE_CURRENT_SOURCE_DIR}/tests/check_exports.cmake)
endif()
