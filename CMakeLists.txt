cmake_minimum_required(VERSION 3.7)
project(Filters)

include(filters.cmake)

add_definitions(-fpic)

SET(LIBEXR_SRC
        ${CMAKE_CURRENT_SOURCE_DIR}/dec_exr.c
        ${CMAKE_CURRENT_SOURCE_DIR}/exr_decode.c
        ${CMAKE_CURRENT_SOURCE_DIR}/exr_stubs.c
)

# OpenEXRCore, with the libdeflate and zstd that OpenEXR vendors built in.
# exr_stubs.c replaces its HTJ2K entry points, so that the OpenJPH-based
# objects of the archive are never pulled in.
SET(LIBEXR_LIBS
        ${CMAKE_CURRENT_SOURCE_DIR}/lib/libOpenEXRCore-3_5.a
)

SET(LIBEXR_INC
        ${CMAKE_CURRENT_SOURCE_DIR}/include
)

add_filter(libexr
        "${LIBEXR_SRC}"
        "${LIBEXR_LIBS}"
        []
        ""
        "${LIBEXR_INC}"
        ""
        "1")
