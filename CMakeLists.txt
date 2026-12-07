cmake_minimum_required(VERSION 3.20)

if(NOT DEFINED TERMUOS_ROOT)
    set(TERMUOS_ROOT "${CMAKE_SOURCE_DIR}")
endif()

include(${TERMUOS_ROOT}/cmake/FreestandingUser.cmake)

set(LUNA_SRCS
    src/luna.cpp
    src/focus.cpp
    src/cxxstub.cpp
    src/widgets/gfx.cpp
    src/widgets/window.cpp
    src/widgets/button.cpp
    src/widgets/textfield.cpp
    src/desktop/startmenu/startmenu.cpp
    src/apps/about.cpp
    src/apps/registry.cpp
    src/apps/settings.cpp
    src/apps/widgets.cpp
    src/apps/explorer.cpp
    src/apps/browser.cpp
)

set(TSYS_CRT0 "${TERMUOS_ROOT}/tsys/lib/crt0.S")

add_executable(luna.tsys
    ${TSYS_CRT0}
    ${LUNA_SRCS}
)

set_source_files_properties(${TSYS_CRT0} PROPERTIES LANGUAGE ASM)

target_include_directories(luna.tsys PRIVATE
    ${TERMUOS_ROOT}/usr/lib/tlibc/include
    ${TERMUOS_ROOT}/usr/lib/libtermuos/include
    ${CMAKE_CURRENT_SOURCE_DIR}/src
    ${CMAKE_CURRENT_SOURCE_DIR}/src/widgets
    ${CMAKE_CURRENT_SOURCE_DIR}/src/desktop
    ${CMAKE_CURRENT_SOURCE_DIR}/src/desktop/startmenu
    ${CMAKE_CURRENT_SOURCE_DIR}/src/apps
)

target_compile_options(luna.tsys PRIVATE
    ${TERMUOS_USER_CFLAGS}
    $<$<COMPILE_LANGUAGE:CXX>:-std=c++20 -fno-exceptions -fno-rtti>
)

target_link_options(luna.tsys PRIVATE
    ${TERMUOS_USER_LDFLAGS}
    -Wl,-e,_start
)

target_link_libraries(luna.tsys PRIVATE termuos tlibc)

set_target_properties(luna.tsys PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/tsys"
    OUTPUT_NAME "luna.tsys"
    SUFFIX ""
    LINKER_LANGUAGE CXX
)

add_custom_target(luna DEPENDS luna.tsys)
