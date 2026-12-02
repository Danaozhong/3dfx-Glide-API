# Simulator of the 3dfx Napalm chip, used by the HAL_CSIM build of Glide
# (see BUILD_HAL_CSIM in the top level CMakeLists.txt).
#
# It contains the interface headers and a simulated board that Glide can
# initialize and render to, see include/csim.h.
#
# The board is written in C++, its interface to Glide is C.

add_library(csim STATIC
    src/board.cpp
    src/color_combine.cpp
    src/command_fifo.cpp
    src/csim.cpp
    src/fbi_pixel_pipeline.cpp
    src/frame_buffer.cpp
    src/lfb.cpp
    src/rasterization.cpp
    src/registers.cpp
    src/render_state.cpp
    src/texture_compression.cpp
    src/texture_unit.cpp
    src/triangle_setup.cpp
    src/video.cpp
)
target_compile_features(csim PRIVATE cxx_std_17)
set_target_properties(csim PROPERTIES CXX_EXTENSIONS OFF)

# Consumers need csim.h, tests csimstats.h.
target_include_directories(csim PUBLIC include)

# The board implements the interface declared in fxhal.h of Glide3x, which
# has to be compiled with the same configuration as Glide.
target_include_directories(csim PRIVATE
    ${CMAKE_SOURCE_DIR}/glide3x/h5/incsrc
)
# Each chip, and the beam of the video unit, runs in a thread of its own.
find_package(Threads REQUIRED)
target_link_libraries(csim PRIVATE glide_common fxmisc pcilib Threads::Threads)
target_compile_definitions(csim PRIVATE
    CSIM_BUILD
    HAL_CSIM=1
    GLIDE3
    H3
    H4
    FX_GLIDE_NAPALM=1
)
set_target_properties(csim PROPERTIES POSITION_INDEPENDENT_CODE ON)

# The window that shows the swapped images, see src/display.h. Windows has
# it built in; elsewhere it needs Qt (Gui is enough).
if(WIN32)
    target_sources(csim PRIVATE src/display_win32.cpp)
    target_link_libraries(csim PRIVATE user32 gdi32)
else()
    option(CSIM_WITH_QT "Show the swapped images of the chip simulator in a Qt window, if Qt is found" ON)
    # With -m32 on a 64-bit compiler, find_package would find the 64-bit Qt.
    if(CSIM_WITH_QT AND BUILD_32BIT AND NOT GLIDE_COMPILER_IS_32BIT)
        message(STATUS "Chip simulator: no Qt window in the -m32 build")
    elseif(CSIM_WITH_QT)
        find_package(Qt6 QUIET COMPONENTS Gui)
        if(Qt6_FOUND)
            set(CSIM_QT_GUI Qt6::Gui)
        else()
            find_package(Qt5 QUIET COMPONENTS Gui)
            if(Qt5_FOUND)
                set(CSIM_QT_GUI Qt5::Gui)
            endif()
        endif()
    endif()
    if(CSIM_QT_GUI)
        message(STATUS "Chip simulator: swapped images are shown in a window (${CSIM_QT_GUI})")
        target_sources(csim PRIVATE src/display_qt.cpp)
        target_link_libraries(csim PRIVATE ${CSIM_QT_GUI})
    else()
        message(STATUS "Chip simulator: no window for the swapped images")
        target_sources(csim PRIVATE src/display_none.cpp)
    endif()
endif()

# The Glide DLL is then linked as C++. Link the C++ runtime of MinGW
# statically, so the DLL does not need libstdc++-6.dll and libgcc next to it.
if(MINGW)
    target_link_options(csim INTERFACE -static-libstdc++ -static-libgcc)
endif()
