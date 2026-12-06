# cmake -DDXE3GEN=<dxe3gen> -DDXE_LD_LIBRARY_PATH=<DJGPP lib directory>
#       "-DOBJECTS=<objects>" -DDXE=<output.dxe> -DIMPORT_LIB=<libname.a>
#       "-DEXPORTS=<prefixes>" -DWORK_DIR=<scratch directory>
#       -P GlideDxeRun.cmake
#
# Runs dxe3gen (see GlideDxe.cmake). dxe3gen only accepts object files whose
# names end in .o, but CMake names the objects of a Generic system .c.obj, so
# they are copied to the scratch directory first.

file(REMOVE_RECURSE ${WORK_DIR})
file(MAKE_DIRECTORY ${WORK_DIR})

set(inputs)
foreach(object IN LISTS OBJECTS)
    get_filename_component(name ${object} NAME)
    string(REGEX REPLACE "\\.obj$" ".o" name ${name})
    execute_process(COMMAND ${CMAKE_COMMAND} -E copy ${object} ${WORK_DIR}/${name}
                    RESULT_VARIABLE copied)
    if(NOT copied EQUAL 0)
        message(FATAL_ERROR "Copying ${object} failed")
    endif()
    list(APPEND inputs ${WORK_DIR}/${name})
endforeach()

set(export_arguments)
foreach(prefix IN LISTS EXPORTS)
    list(APPEND export_arguments -E ${prefix})
endforeach()

execute_process(
    COMMAND ${CMAKE_COMMAND} -E env DXE_LD_LIBRARY_PATH=${DXE_LD_LIBRARY_PATH}
            ${DXE3GEN} -o ${DXE} -Y ${IMPORT_LIB} ${export_arguments} -U ${inputs}
    RESULT_VARIABLE result)
file(REMOVE_RECURSE ${WORK_DIR})
if(NOT result EQUAL 0)
    message(FATAL_ERROR "dxe3gen failed")
endif()
