# PFFFT for Ghostnote (ADR-0410): the single-precision real and complex FFT
# behind the convolution, nothing else of the library. vcpkg's own port takes
# Julien Pommier's original from Bitbucket, which no longer serves it; this one
# takes the maintained fork of the same code and licence on GitHub and builds
# it with the small CMakeLists.txt beside this file (based on vcpkg's port,
# MIT), which exports pffft::pffft and <pffft/pffft.h> as vcpkg's port did.
vcpkg_check_linkage(ONLY_STATIC_LIBRARY)

vcpkg_from_github(
    OUT_SOURCE_PATH SOURCE_PATH
    REPO marton78/pffft
    REF "v${VERSION}"
    SHA512 c06dd3a8b5843eee15353f0d717948b6baaa203ecf7d01d43c89e82ad74b4716bb118d9ae754d25e8b02309c2831e03bcf2e0dc089d7227d14b60473cceb2b24
    HEAD_REF master
)

file(COPY "${CMAKE_CURRENT_LIST_DIR}/CMakeLists.txt" DESTINATION "${SOURCE_PATH}/ghostnote")

vcpkg_cmake_configure(
    SOURCE_PATH "${SOURCE_PATH}/ghostnote"
    OPTIONS_DEBUG
        -DDISABLE_INSTALL_HEADERS=ON
)

vcpkg_cmake_install()
vcpkg_cmake_config_fixup()

vcpkg_install_copyright(FILE_LIST "${SOURCE_PATH}/LICENSE.txt")
