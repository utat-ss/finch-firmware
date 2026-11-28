# Copyright (c) 2026 The FINCH CubeSat Project Flight Software Contributors
# SPDX-License-Identifier: Apache-2.0

# merged.hex holds MCUboot and the signed application so a single file can be
# flashed with pyOCD or GDB. Flashing only the application will not boot.
if(SB_CONFIG_BOOTLOADER_MCUBOOT)
  set(merged_hex ${CMAKE_BINARY_DIR}/merged.hex)

  add_custom_target(merged_hex ALL
    COMMAND ${PYTHON_EXECUTABLE} ${ZEPHYR_BASE}/scripts/build/mergehex.py
            -o ${merged_hex}
            ${CMAKE_BINARY_DIR}/mcuboot/zephyr/zephyr.hex
            ${CMAKE_BINARY_DIR}/${DEFAULT_IMAGE}/zephyr/zephyr.signed.hex
    BYPRODUCTS ${merged_hex}
    COMMENT "Generating merged.hex (MCUboot + signed ${DEFAULT_IMAGE})"
  )
  add_dependencies(merged_hex mcuboot ${DEFAULT_IMAGE})
endif()
