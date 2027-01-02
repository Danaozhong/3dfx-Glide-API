# Unit tests of the Windows specific code of the Glide3x library. They reach
# internal functions, so they are linked with the objects of the library
# instead of the DLL.

glide_add_gtest(thread_storage_test
    SOURCES thread_storage_test.cpp
            thread_storage_access.c
            $<TARGET_OBJECTS:glide3x_voodoo45_objects>
    LIBRARIES $<TARGET_PROPERTY:glide3x_voodoo45,LINK_LIBRARIES>
)
target_include_directories(thread_storage_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
add_dependencies(thread_storage_test glide3x_voodoo45_objects)
