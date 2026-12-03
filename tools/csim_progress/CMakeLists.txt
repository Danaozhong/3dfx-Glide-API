# Not part of the build of this repository: render_version.sh copies this
# directory, with the Quake scene of examples/quake, into a checkout of an
# older commit, and builds it there against the Glide and the simulator of
# that commit.
add_executable(render_views render_views.cpp bsp.cpp quake_scene.cpp)
target_compile_features(render_views PRIVATE cxx_std_17)
target_include_directories(render_views PRIVATE ${CMAKE_CURRENT_SOURCE_DIR} ${CMAKE_SOURCE_DIR}/swlibs/csim/include)
target_link_libraries(render_views PRIVATE ${CMAKE_PROJECT_NAME})
