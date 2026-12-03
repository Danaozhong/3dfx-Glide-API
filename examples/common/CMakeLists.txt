add_library(example_common STATIC example.cpp)
target_compile_features(example_common PUBLIC cxx_std_17)
target_include_directories(example_common PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(example_common PUBLIC ${CMAKE_PROJECT_NAME})
# On the simulator, the programs show the frames in its window.
if(BUILD_HAL_CSIM)
    target_compile_definitions(example_common PUBLIC EXAMPLE_CSIM)
endif()
