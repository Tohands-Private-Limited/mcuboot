# Fails the build when the MCUboot image is larger than the ESP32-S3 ROM's
# bootloader limit or than its partition, whichever is smaller.
# Usage: cmake -DIMAGE=<zephyr.bin> -DPARTITION=<partition size> -DROM_LIMIT=<bytes> -P check_size.cmake
#
# ROM_LIMIT: under Secure Boot V2 the ROM loads the bootloader into a fixed
# 64 KiB buffer to check it, so a larger one does not boot on a unit with
# Secure Boot on (ESP-IDF docs/en/api-guides/bootloader.rst, "Bootloader
# Size"). The Secure Boot V2 signature sector (4 KiB) comes after the image,
# on the next 4 KiB boundary, and is not counted. Without Secure Boot a larger
# image boots, but one MCUboot serves every unit, so every build keeps to it.
file(SIZE "${IMAGE}" image_size)
math(EXPR partition "${PARTITION}")
math(EXPR rom_limit "${ROM_LIMIT}")
if(partition LESS rom_limit)
  set(limit ${partition})
  set(reason "its partition (zephyr,code-partition); a larger image overwrites the partition after it")
else()
  set(limit ${rom_limit})
  set(reason "the ESP32-S3 ROM's Secure Boot V2 bootloader limit, the signature sector not counted; a unit with Secure Boot V2 would not boot it")
endif()
math(EXPR image_free "${limit} - ${image_size}")
if(image_size GREATER limit)
  math(EXPR image_over "${image_size} - ${limit}")
  message(FATAL_ERROR
    "MCUboot image ${IMAGE} is ${image_size} bytes, ${image_over} over the limit of ${limit} bytes: "
    "${reason}")
endif()
message(STATUS "MCUboot image: ${image_size} of ${limit} bytes (${image_free} free; limit: ${reason})")
