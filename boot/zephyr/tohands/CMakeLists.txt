# Copyright (c) 2026 Tohands Private Limited
#
# SPDX-License-Identifier: Apache-2.0

# Board support for the Tohands calculators (Kconfig in this directory), added
# to the MCUboot image by MCUboot's Zephyr module (boot/bootutil/zephyr). It is
# built there, among the modules' libraries, and not from the application's
# CMakeLists.txt: Zephyr collects the libraries it links, and the post-build
# commands, before the application's CMakeLists.txt goes on after
# find_package(Zephyr).

# The status LED at the start of MCUboot. boot_led_i2c.c has no Zephyr
# header; tests/boot_led_i2c runs it on the host.
if(CONFIG_TOHANDS_MCUBOOT_BOOT_LED)
  zephyr_library_named(tohands_mcuboot_boot_led)
  zephyr_library_sources(boot_led.c boot_led_i2c.c)
endif()

# MCUboot's install progress on the display, from MCUboot's progress hooks.
if(CONFIG_TOHANDS_MCUBOOT_INSTALL_PROGRESS)
  zephyr_library_named(tohands_mcuboot_install_progress)
  zephyr_library_sources(install_progress.c)
  zephyr_library_link_libraries(MCUBOOT_BOOTUTIL)
endif()

# MCUboot's boot animation, from MCUboot's status hook just before the jump.
# boot_splash_anim.c has no Zephyr header; tests/boot_splash runs it on the host.
if(CONFIG_TOHANDS_MCUBOOT_BOOT_SPLASH)
  zephyr_library_named(tohands_mcuboot_boot_splash)
  zephyr_library_sources(boot_splash.c boot_splash_anim.c)
  zephyr_library_sources_ifdef(CONFIG_TOHANDS_MCUBOOT_BOOT_SPLASH_MARKER
                               boot_frame_marker_esp32s3.c)
  zephyr_library_link_libraries(MCUBOOT_BOOTUTIL)
endif()

# The size check (check_size.cmake). Runs after the SoC's elf2image step:
# the SoC's CMake adds its post-build command before the modules add theirs.
if(CONFIG_TOHANDS_MCUBOOT_SIZE_CHECK)
  dt_chosen(mcuboot_code_partition PROPERTY "zephyr,code-partition")
  dt_reg_size(mcuboot_partition_size PATH ${mcuboot_code_partition})
  if(NOT DEFINED mcuboot_partition_size)
    message(FATAL_ERROR "MCUboot size check: no zephyr,code-partition size in the devicetree")
  endif()
  set_property(GLOBAL APPEND PROPERTY extra_post_build_commands
    COMMAND ${CMAKE_COMMAND}
      -DIMAGE=${CMAKE_BINARY_DIR}/zephyr/${KERNEL_BIN_NAME}
      -DPARTITION=${mcuboot_partition_size}
      -DROM_LIMIT=0x10000
      -P ${CMAKE_CURRENT_LIST_DIR}/check_size.cmake
  )
endif()
