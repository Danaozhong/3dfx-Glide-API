cmake_minimum_required(VERSION 3.16)

project(voodoo_idd LANGUAGES C CXX)

list(APPEND CMAKE_MODULE_PATH ${CMAKE_CURRENT_SOURCE_DIR}/../../cmake)
find_package(WDK REQUIRED)
include(VoodooDriverVersion)

configure_file(
    ${CMAKE_CURRENT_SOURCE_DIR}/voodoo_idd.inf.in
    ${CMAKE_CURRENT_BINARY_DIR}/voodoo_idd.inf
    @ONLY
)

# 2. Specify UMDF & IddCx Versions (adjust to match your target Windows build)
set(UMDF_VERSION "2.15")
set(IDDCX_VERSION "1.2")


add_library(voodoo_idd
SHARED
    src/voodoo_idd.cpp
)

target_include_directories(voodoo_idd PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/include)

# Manually append IddCx include and lib paths on top of FindWDK
target_include_directories(voodoo_idd PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/../win_kmdf/include"
    "${WDK_ROOT}/Include/wdf/umdf/${UMDF_VERSION}"
    "${WDK_ROOT}/Include/${WDK_VERSION}/um/iddcx/${IDDCX_VERSION}"
    
    # For the modetabl.h
    "${CMAKE_CURRENT_SOURCE_DIR}/../../glide3x/h5/cinit"
)
target_link_libraries(voodoo_idd PRIVATE
    "${WDK_ROOT}/Lib/wdf/umdf/x64/${UMDF_VERSION}/WdfDriverStubUm.lib"
    "${WDK_ROOT}/Lib/${WDK_VERSION}/um/x64/iddcx/${IDDCX_VERSION}/iddcxstub.lib"
    d3d11.lib
    dxgi.lib
    avrt.lib
    ole32.lib
    cfgmgr32.lib
    ntdll.lib
)

# 5. Preprocessor Definitions required for UMDF 2 + IddCx
target_compile_definitions(voodoo_idd PRIVATE
    UMDF_VERSION_MAJOR=2
    UMDF_VERSION_MINOR=15
    UMDF_USING_NTSTATUS
    IDDCX_VERSION_MAJOR=1
    IDDCX_VERSION_MINOR=2
    _UNICODE
    UNICODE
)

target_compile_features(voodoo_idd PRIVATE cxx_std_20)
target_compile_options(voodoo_idd PRIVATE /Zc:strictStrings-)
# Statically link the CRT (/MT for Release, /MTd for Debug) so WUDFHost.exe
# does not fail to load voodoo_idd.dll due to missing VCRUNTIME140D.dll /
# MSVCP140D.dll / ucrtbased.dll on machines without Visual Studio installed.
set_property(TARGET voodoo_idd PROPERTY
    MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")