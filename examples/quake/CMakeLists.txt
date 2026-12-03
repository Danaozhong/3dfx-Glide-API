# The Quake scene is a library, so that tests/csim can render it too. The map
# and the palette are in data/, see data/README.md.
add_library(quake_scene STATIC
    bsp.cpp
    quake_scene.cpp
)
target_compile_features(quake_scene PUBLIC cxx_std_17)
target_include_directories(quake_scene PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(quake_scene PUBLIC ${CMAKE_PROJECT_NAME})
set(QUAKE_DATA_DIR ${CMAKE_CURRENT_SOURCE_DIR}/data CACHE INTERNAL "The map and palette of the Quake example")

add_executable(quake main.cpp)
target_link_libraries(quake PRIVATE quake_scene example_common)
target_compile_definitions(quake PRIVATE QUAKE_DATA_DIR="${QUAKE_DATA_DIR}")

# The Glide DLL has to be next to the program on Windows.
if(WIN32)
    add_custom_command(TARGET quake POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
                $<TARGET_FILE:${CMAKE_PROJECT_NAME}> $<TARGET_FILE_DIR:quake>
        VERBATIM)
endif()
