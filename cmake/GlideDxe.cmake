# glide_add_dxe(<target> OBJECTS <object library> OUTPUT_NAME <name>
#                [EXPORTS <symbol prefix>...])
#
# Creates the custom target <target> that links the DJGPP dynamic module
# <name>.dxe and its import library lib<name>.a (in the build directory of the
# caller) from the objects of <object library>, with dxe3gen. Only the
# symbols that start with one of the EXPORTS prefixes are exported, and
# unresolved symbols are allowed (the program that loads the module provides
# them).
set(GLIDE_DXE_MODULE_DIR ${CMAKE_CURRENT_LIST_DIR})

function(glide_add_dxe target)
    cmake_parse_arguments(ARG "" "OBJECTS;OUTPUT_NAME" "EXPORTS" ${ARGN})

    get_filename_component(djgpp_bin ${CMAKE_C_COMPILER} DIRECTORY)
    find_program(DXE3GEN dxe3gen REQUIRED
        HINTS ${djgpp_bin}/../i586-pc-msdosdjgpp/bin ${djgpp_bin})

    set(dxe ${CMAKE_CURRENT_BINARY_DIR}/${ARG_OUTPUT_NAME}.dxe)
    set(import_lib ${CMAKE_CURRENT_BINARY_DIR}/lib${ARG_OUTPUT_NAME}.a)
    add_custom_command(
        OUTPUT ${dxe} ${import_lib}
        COMMAND ${CMAKE_COMMAND}
                -DDXE3GEN=${DXE3GEN}
                -DDXE_LD_LIBRARY_PATH=${djgpp_bin}/../i586-pc-msdosdjgpp/lib
                "-DOBJECTS=$<JOIN:$<TARGET_OBJECTS:${ARG_OBJECTS}>,;>"
                -DDXE=${dxe}
                -DIMPORT_LIB=${import_lib}
                "-DEXPORTS=${ARG_EXPORTS}"
                -DWORK_DIR=${CMAKE_CURRENT_BINARY_DIR}/${ARG_OUTPUT_NAME}_dxe
                -P ${GLIDE_DXE_MODULE_DIR}/GlideDxeRun.cmake
        DEPENDS ${ARG_OBJECTS} $<TARGET_OBJECTS:${ARG_OBJECTS}>
                ${GLIDE_DXE_MODULE_DIR}/GlideDxeRun.cmake
        COMMENT "Linking ${ARG_OUTPUT_NAME}.dxe"
        VERBATIM)
    add_custom_target(${target} ALL DEPENDS ${dxe} ${import_lib})
endfunction()
