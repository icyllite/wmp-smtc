cmake_minimum_required(VERSION 3.20)
project(wmp_smtc LANGUAGES C)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)

add_library(wmp_smtc SHARED
    src/com_server.c
    src/wmp_plugin.c
    src/smtc_bridge.c
    src/guids.c
    src/exports.def
)

target_include_directories(wmp_smtc PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/src
)

target_compile_definitions(wmp_smtc PRIVATE
    UNICODE
    _UNICODE
    COBJMACROS
    CINTERFACE
    WIN32_LEAN_AND_MEAN
    NOMINMAX
    _WIN32_WINNT=0x0A00
    NTDDI_VERSION=0x0A000000
)

if(MSVC)
    target_compile_options(wmp_smtc PRIVATE /W4 /WX-)
endif()

target_link_libraries(wmp_smtc PRIVATE
    ole32
    oleaut32
    uuid
    shlwapi
    shcore
    runtimeobject
    user32
    advapi32
    comctl32
)

set_target_properties(wmp_smtc PROPERTIES
    OUTPUT_NAME "wmp_smtc"
    PREFIX ""
)
