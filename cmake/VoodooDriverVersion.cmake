# Computes Windows INF-compatible driver version and date from git metadata:
#   VOODOO_DRIVER_VERSION  -> MAJOR.MINOR.PATCH.BUILD (each 0..65535)
#   VOODOO_DRIVER_DATE     -> MM/DD/YYYY (required by Windows INF / Inf2Cat)
#
# Can be overridden via -DVOODOO_DRIVER_VERSION=... / -DVOODOO_DRIVER_DATE=...

find_package(Git QUIET)

if(NOT DEFINED VOODOO_DRIVER_VERSION OR VOODOO_DRIVER_VERSION STREQUAL "")
    set(_voodoo_ver "")

    if(GIT_FOUND)
        execute_process(
            COMMAND "${GIT_EXECUTABLE}" describe --tags --long --match "v*"
            WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}"
            OUTPUT_VARIABLE _git_desc
            ERROR_QUIET
            OUTPUT_STRIP_TRAILING_WHITESPACE
            RESULT_VARIABLE _git_res
        )
        if(_git_res EQUAL 0 AND _git_desc)
            # dev build, format is v<major>.<minor>.<patch>-<num_of_commits_since_release>-g<commit hash>.
            if(_git_desc MATCHES "^v([0-9]+)\\.([0-9]+)\\.([0-9]+)(-[0-9A-Za-z._]+)?-([0-9]+)-g[0-9a-fA-F]+$")
                set(_voodoo_ver "${CMAKE_MATCH_1}.${CMAKE_MATCH_2}.${CMAKE_MATCH_3}.${CMAKE_MATCH_5}")
            elseif(_git_desc MATCHES "^v([0-9]+)\\.([0-9]+)(-[0-9A-Za-z._]+)?-([0-9]+)-g[0-9a-fA-F]+$")
                set(_voodoo_ver "${CMAKE_MATCH_1}.${CMAKE_MATCH_2}.0.${CMAKE_MATCH_4}")
            endif()
        endif()
    endif()

    if(_voodoo_ver STREQUAL "")
        # default to 0.0.0.1 for dev builds with no parent tag
        set(_voodoo_ver "0.0.0.1")
    endif()

    set(VOODOO_DRIVER_VERSION "${_voodoo_ver}")
endif()

if(NOT DEFINED VOODOO_DRIVER_DATE OR VOODOO_DRIVER_DATE STREQUAL "")
    set(_voodoo_date "")

    if(GIT_FOUND)
        # Use the commit date as the driver date.
        execute_process(
            COMMAND "${GIT_EXECUTABLE}" log -1 --format=%cd --date=format:%m/%d/%Y
            WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}"
            OUTPUT_VARIABLE _git_date
            ERROR_QUIET
            OUTPUT_STRIP_TRAILING_WHITESPACE
            RESULT_VARIABLE _git_date_res
        )
        if(_git_date_res EQUAL 0 AND _git_date MATCHES "^[0-9][0-9]/[0-9][0-9]/[0-9][0-9][0-9][0-9]$")
            set(_voodoo_date "${_git_date}")
        endif()
    endif()

    # fallback to UTC if git didn't work.
    if(_voodoo_date STREQUAL "")
        string(TIMESTAMP _voodoo_date "%m/%d/%Y" UTC)
    endif()

    set(VOODOO_DRIVER_DATE "${_voodoo_date}")
endif()

message(STATUS "Voodoo driver version: ${VOODOO_DRIVER_VERSION} (${VOODOO_DRIVER_DATE})")
