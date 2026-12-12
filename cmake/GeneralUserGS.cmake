# SPDX-License-Identifier: GPL-3.0-only
# The instrument bank is an independent build dependency. No game media is
# acquired or packaged here. A local cache keeps repeated builds offline.
option(IN1D_BUNDLE_GENERALUSER "Include GeneralUser GS 2.0.3 in the native build" ON)
set(IN1D_GENERALUSER_DIR "${CMAKE_BINARY_DIR}/_deps/GeneralUser-GS" CACHE PATH
    "Cache for the pinned GeneralUser-GS.sf2 and LICENSE.txt")
if(NOT IN1D_BUNDLE_GENERALUSER)
    return()
endif()

function(in1d_bank_file path checksum)
    get_filename_component(name "${path}" NAME)
    set(target "${IN1D_GENERALUSER_DIR}/${name}")
    if(NOT EXISTS "${target}")
        file(MAKE_DIRECTORY "${IN1D_GENERALUSER_DIR}")
        set(base "https://raw.githubusercontent.com/mrbumpy409/GeneralUser-GS/684543d5e5efaef08d02be50dcda8d552478fa60")
        file(DOWNLOAD "${base}/${path}" "${target}.part" TLS_VERIFY ON TIMEOUT 1800 INACTIVITY_TIMEOUT 120
             EXPECTED_HASH "SHA256=${checksum}")
        file(RENAME "${target}.part" "${target}")
    endif()
    file(SHA256 "${target}" actual)
    if(NOT actual STREQUAL checksum)
        message(FATAL_ERROR "Unexpected checksum for ${target}. Use a clean cache or -DIN1D_BUNDLE_GENERALUSER=OFF.")
    endif()
endfunction()

in1d_bank_file(documentation/LICENSE.txt 7b32efefdf95ce38a043799f0659853ddc00fbaa14d8c50f0aca16b9b8b405be)
in1d_bank_file(GeneralUser-GS.sf2 9575028c7a1f589f5770fccc8cff2734566af40cd26ed836944e9a5152688cfe)
set(in1d_soundfont "${IN1D_GENERALUSER_DIR}/GeneralUser-GS.sf2")
set(in1d_bank_license "${IN1D_GENERALUSER_DIR}/LICENSE.txt")
configure_file("${in1d_soundfont}" "${CMAKE_BINARY_DIR}/soundfonts/GeneralUser-GS.sf2" COPYONLY)
configure_file("${in1d_bank_license}" "${CMAKE_BINARY_DIR}/soundfonts/LICENSE.txt" COPYONLY)
