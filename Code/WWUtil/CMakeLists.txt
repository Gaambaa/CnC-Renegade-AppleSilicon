set(SOURCES
    mathutil.cpp
    miscutil.cpp
    stackdump.cpp
)

if(NOT WIN32)
    list(REMOVE_ITEM SOURCES stackdump.cpp)   # dbghelp.dll based
    list(APPEND SOURCES stackdump_posix.cpp)
endif()

add_library(WWUtil STATIC ${SOURCES})
target_include_directories(WWUtil PUBLIC
    $<BUILD_INTERFACE:
        ${PROJECT_SOURCE_DIR}/Code/WWUtil
    >
)
target_link_libraries(WWUtil
    PRIVATE
        WWDebug
        WWLib
        WWMath
)
target_compile_definitions(WWUtil PRIVATE
    _MBCS
)
