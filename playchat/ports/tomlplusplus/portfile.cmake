# The product uses toml++'s default header-only mode. Avoid Meson trying to run a Windows sanity
# executable on the Linux cross-build host. The upstream sources and license are unchanged.
vcpkg_from_github(
    OUT_SOURCE_PATH SOURCE_PATH
    REPO marzer/tomlplusplus
    REF "v${VERSION}"
    SHA512 c227fc8147c9459b29ad24002aaf6ab2c42fac22ea04c1c52b283a0172581ccd4527b33c1931e0ef0d1db6b6a53f9e9882c6d4231c7f3494cf070d0220741aa5
)
file(INSTALL "${SOURCE_PATH}/include/toml++" DESTINATION "${CURRENT_PACKAGES_DIR}/include")
file(MAKE_DIRECTORY "${CURRENT_PACKAGES_DIR}/share/tomlplusplus")
file(WRITE "${CURRENT_PACKAGES_DIR}/share/tomlplusplus/tomlplusplusConfig.cmake"
    "add_library(tomlplusplus::tomlplusplus INTERFACE IMPORTED)\nset_target_properties(tomlplusplus::tomlplusplus PROPERTIES INTERFACE_INCLUDE_DIRECTORIES \"\${CMAKE_CURRENT_LIST_DIR}/../../include\")\n")
vcpkg_install_copyright(FILE_LIST "${SOURCE_PATH}/LICENSE")
