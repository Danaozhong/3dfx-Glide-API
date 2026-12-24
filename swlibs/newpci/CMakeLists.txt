if(WIN32)
    if(GLIDE_WIN_KMDF)
        # Use the KMDF version of the PCI library (Windows 10/11)
        set(FXPCI_OS_SPECIFIC_SOURCES
            pcilib/fxwin_kmdf.c
        )
    else()
        # Use the older version of the PCI library (Windows XP or older)
        set(FXPCI_OS_SPECIFIC_SOURCES
            pcilib/fxw32.c
            pcilib/fxpci.c
        )
    endif()
elseif(GLIDE_TARGET_DOS)
    set(FXPCI_OS_SPECIFIC_SOURCES
        pcilib/fxdpmi2.c
        pcilib/fxpci.c
    )
else()
    set(FXPCI_OS_SPECIFIC_SOURCES
        pcilib/fxlinux.c
        pcilib/fxpci.c
    )
endif()

add_library(pcilib
    ${FXPCI_OS_SPECIFIC_SOURCES}
)
target_include_directories(pcilib PUBLIC pcilib)

target_link_libraries(pcilib PUBLIC glide_common fxmemmap fxmisc)

if(WIN32 AND GLIDE_WIN_KMDF)
    target_include_directories(pcilib PRIVATE ${CMAKE_SOURCE_DIR}/drivers/win_kmdf/include)
    target_link_libraries(pcilib PRIVATE setupapi)
endif()