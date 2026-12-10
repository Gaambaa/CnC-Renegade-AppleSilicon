set(SOURCES
    BINKMovie.cpp
    subtitle.cpp
    subtitlemanager.cpp
    subtitleparser.cpp
)

set(REBEL_MOVIE_FFMPEG OFF)
if(NOT WIN32)
    # No Bink SDK. Movies play through FFmpeg's Bink decoders (BINKMovie_ffmpeg.cpp) when
    # FFmpeg is found with pkg-config; otherwise BINKMovie_port.cpp skips every movie.
    option(REBEL_MOVIES "Play the .BIK movies with FFmpeg" ON)
    list(REMOVE_ITEM SOURCES BINKMovie.cpp)
    if(REBEL_MOVIES)
        find_package(PkgConfig)
        if(PKG_CONFIG_FOUND)
            pkg_check_modules(REBEL_FFMPEG IMPORTED_TARGET libavformat libavcodec libswscale libavutil)
        endif()
    endif()
    if(REBEL_FFMPEG_FOUND)
        set(REBEL_MOVIE_FFMPEG ON)
        list(APPEND SOURCES BINKMovie_ffmpeg.cpp)
        message(STATUS "Movies: FFmpeg ${REBEL_FFMPEG_libavcodec_VERSION}")
    else()
        list(APPEND SOURCES BINKMovie_port.cpp)
        message(STATUS "Movies: FFmpeg not found, movies are skipped")
    endif()
endif()
add_library(BinkMovie STATIC ${SOURCES})
if(REBEL_MOVIE_FFMPEG)
    find_package(SDL3 REQUIRED CONFIG)
    target_link_libraries(BinkMovie PRIVATE PkgConfig::REBEL_FFMPEG SDL3::SDL3)
endif()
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
