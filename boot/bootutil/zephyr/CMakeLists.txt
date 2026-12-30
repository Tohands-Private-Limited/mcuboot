# Copyright (c) 2020-2025 Nordic Semiconductor ASA
#
# SPDX-License-Identifier: Apache-2.0

if(CONFIG_MCUBOOT_BOOTUTIL_LIB)
  zephyr_interface_library_named(MCUBOOT_BOOTUTIL)

  target_include_directories(MCUBOOT_BOOTUTIL INTERFACE
    ../
    ../include
    ../../zephyr/include
  )

  zephyr_library_named(mcuboot_util)
  zephyr_library_sources(../src/bootutil_public.c)

  # Sensitivity to the TEST_BOOT_IMAGE_ACCESS_HOOKS define is implemented for
  # allowing the test-build with the hooks feature enabled.
  if(TEST_BOOT_IMAGE_ACCESS_HOOKS)
    zephyr_library_sources(
      ${APPLICATION_SOURCE_DIR}/hooks_sample.c
    )
  endif()

  zephyr_library_link_libraries(MCUBOOT_BOOTUTIL)
  target_link_libraries(MCUBOOT_BOOTUTIL INTERFACE zephyr_interface)

  if(CONFIG_BOOT_USE_TINYCRYPT)
    target_include_directories(MCUBOOT_BOOTUTIL INTERFACE
      ../../../ext/tinycrypt/lib/include
    )
  endif()

  if(CONFIG_BOOT_USE_PSA_CRYPTO)
    target_include_directories(MCUBOOT_BOOTUTIL INTERFACE
       ${ZEPHYR_MBEDTLS_MODULE_DIR}/include
    )
  endif()

  if(CONFIG_BOOT_USE_MBEDTLS OR CONFIG_BOOT_PSA_CRYPTO_BACKEND_MBEDTLS)
    zephyr_link_libraries_ifdef(CONFIG_MBEDTLS_BUILTIN mbedTLS)
  endif()
endif()

# Board support for the Tohands calculators (boot/zephyr/tohands), in the
# MCUboot image only. Built here so that its libraries are linked and its
# post-build commands run: the MCUboot application's CMakeLists.txt comes too
# late for both.
if(CONFIG_MCUBOOT)
  add_subdirectory(${CMAKE_CURRENT_LIST_DIR}/../../zephyr/tohands
                   ${CMAKE_CURRENT_BINARY_DIR}/tohands)
endif()
