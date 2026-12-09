set(SOURCES
    BINKMovie.cpp
    subtitle.cpp
    subtitlemanager.cpp
    subtitleparser.cpp
)

if(NOT WIN32)
    # No Bink SDK: see BINKMovie_port.cpp.
    list(REMOVE_ITEM SOURCES BINKMovie.cpp)
    list(APPEND SOURCES BINKMovie_port.cpp)
endif()
add_library(BinkMovie STATIC ${SOURCES})
target_include_directories(BinkMovie PUBLIC
    $<BUILD_INTERFACE:
        ${PROJECT_SOURCE_DIR}/Code/BinkMovie
    >
    PRIVATE
        ${BINK_INCLUDE_DIRS}
)
target_link_libraries(BinkMovie PRIVATE
    WW3D2
    WWDebug
    WWLib
    ${BINK_LIBRARIES}
    Microsoft::D3DX9
)
