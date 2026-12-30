cmake_minimum_required(VERSION 3.14.0)
project(Emu68 VERSION 26.0)
set(PROJECT_VERSION 26.0)

option(ENABLE_DISASM "Enable disassembler" OFF)
option(ENABLE_SWD_68K "Enable optional 68k SWD debug/automation agent (BCM2712)" OFF)

# AGA-PISTORM (kept from its patch; the PowerPC ROM is prebuilt in src/boards/ppc_rom.h since Emu68 26.0)
option(EMU68_SKIP_FIRMWARE "Do not download Raspberry Pi firmware files" OFF)
set(AGA_PISTORM "" CACHE PATH "Path to the AGA-PISTORM repository (enables the virtual AGA chipset)")
option(FRF_VIRTUAL_AGA "Standalone virtual AGA Amiga: no physical PiStorm/Amiga bus" OFF)
option(FRF_WIFI_GUEST_COMPAT "Normalize Pi 3A+ guest device tree for standard WiFiPi driver" OFF)
option(FRF_NET_Z2_BRIDGE "Expose virtual FRF Ethernet shared-memory board (no radio connectivity)" OFF)
option(FRF_WIFI_SD1_ENUM "Allow runtime opt-in ARM SD1 Arasan SDIO identification (no firmware/WPA)" OFF)
option(FRF_WIFI_HW_PROBE "Pi3A+ SDIO register audit (read only)" OFF)
option(FRF_USB_HOST "FRF standalone Pi3 DWC2 USB host/hub/HID on CPU1" OFF)
option(FRF_USB_NATIVE_DWC2 "EXPERIMENTAL Pi3 native DWC2 root-port diagnostics; no HID/storage yet" OFF)
option(FRF_USB_TINYUSB "Experimental Pi3 TinyUSB host integration (no public release)" OFF)
option(FRF_USB_DIAG_HOLD "USB-only live DWC2 test POST; do not start Amiga guest" OFF)
option(FRF_TINYUSB_MSC_WRITE "Permit guest USB MSC sector writes" ON)
option(FRF_USB_PASSIVE_TEST "Preserve USPi input and show native DWC2 passive probe on HDMI POST" OFF)
option(FRF_KBD_ACK_RECOVERY "Recover virtual CIA keyboard if guest SP handshake stalls over 250ms" OFF)
if(FRF_KBD_ACK_RECOVERY)
    add_compile_definitions(FRF_KBD_ACK_RECOVERY=1)
endif()
if(FRF_USB_DIAG_HOLD)
    if(NOT FRF_USB_HOST OR NOT FRF_USB_NATIVE_DWC2 OR NOT FRF_USB_TINYUSB)
        message(FATAL_ERROR "USB diagnostic hold requires TinyUSB Pi3 native host")
    endif()
    add_compile_definitions(FRF_USB_DIAG_HOLD=1)
endif()
option(FRF_DISTRIBUTION_BUILD "Require independent, distribution-auditable USB backend" OFF)
if(FRF_DISTRIBUTION_BUILD)
    if(NOT FRF_USB_HOST OR NOT FRF_USB_NATIVE_DWC2)
        message(FATAL_ERROR "FRF_DISTRIBUTION_BUILD refuses USB-disabled or USPi-backed firmware: independent USB required")
    endif()
    message(FATAL_ERROR "FRF_DISTRIBUTION_BUILD is blocked: native DWC2 has no real USB enumeration, HID input, or mass storage yet. Do not distribute as functional USB firmware.")
endif()

if(FRF_USB_NATIVE_DWC2 AND NOT FRF_USB_HOST)
    message(FATAL_ERROR "FRF_USB_NATIVE_DWC2 requires FRF_USB_HOST=ON")
endif()
option(FRF_RTG_HANDOFF "Respect external Picasso96 HVS display list in standalone AGA" OFF)

include(cmake/verstring.cmake)
include(cmake/firmware_download.cmake)
include(cmake/devicetree.cmake)
include(cmake/bin2h.cmake)

find_program(GZIP gzip REQUIRED)

get_verstring(VERSTRING)
get_git_sha(GIT_SHA)

set(CMAKE_C_EXTENSIONS ON)
set(CMAKE_C_STANDARD 23)
set(CMAKE_C_STANDARD_REQUIRED ON)

set(CMAKE_CXX_EXTENSIONS ON)
set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# Preserve flags used by Emu68 m68k and PPC context
set(CONTEXT_RESERVE_FLAGS 
    -ffixed-q19 -ffixed-v19 -ffixed-d19
    -ffixed-q20 -ffixed-v20 -ffixed-d20
    -ffixed-q21 -ffixed-v21 -ffixed-d21
    -ffixed-q22 -ffixed-v22 -ffixed-d22
    -ffixed-q23 -ffixed-v23 -ffixed-d23
    -ffixed-q24 -ffixed-v24 -ffixed-d24
    -ffixed-q25 -ffixed-v25 -ffixed-d25
    -ffixed-q26 -ffixed-v26 -ffixed-d26
)

set(M68K_FIXED_REGS 
        "-ffixed-x12 -ffixed-x18 -ffixed-x19 -ffixed-x20 -ffixed-x21 \
         -ffixed-x22 -ffixed-x23 -ffixed-x24 -ffixed-x25 -ffixed-x26 \
         -ffixed-x13 -ffixed-x14 -ffixed-x15 -ffixed-x16 -ffixed-x17 \
         -ffixed-x27 -ffixed-x28 -ffixed-x29")

set(M68K_SAVED_TEMPS
        "-fcall-saved-x4 -fcall-saved-x5 -fcall-saved-x6 -fcall-saved-x7 \
         -fcall-saved-x8 -fcall-saved-x9 -fcall-saved-x10 -fcall-saved-x11"
)

# Alice68: GCC 14 and later have an early register allocation pass (early-ra) that hands out
# v19-v26 for vector code although -ffixed reserves them, and the 68k's state lives there.
# Turn the pass off wherever the compiler has it.
include(CheckCCompilerFlag)
check_c_compiler_flag(-mearly-ra=none HAVE_MEARLY_RA)
if(HAVE_MEARLY_RA)
    add_compile_options(-mearly-ra=none)
endif()

set(SUPPORTED_TARGETS "raspi64" "bcm2712" "pbpro" "rockpro64" "virt")
set(TARGET "raspi64" CACHE STRING "One of target machines: ${SUPPORTED_TARGETS}")
set_property(CACHE TARGET PROPERTY STRINGS ${SUPPORTED_TARGETS})

set(SUPPORTED_VARIANTS "none" "pistorm" "pistorm-classic")
set(VARIANT "none" CACHE STRING "Compilation variant: ${SUPPORTED_VARIANTS}")
set_property(CACHE VARIANT PROPERTY STRINGS ${SUPPORTED_VARIANTS})

set(ARCH_FILES "")
set(TARGET_FILES "")
set(BASE_FILES
    src/support.c
    src/tlsf.c
    src/devicetree.c
    src/cpp_support.cpp
    src/HunkLoader.c
    src/ElfLoader.c
    src/md5.c
    src/disasm.c
    src/findtoken.c
    src/cache.c
    src/globals.c
    src/address_space.c
)

set(EMU68_FILES
    src/M68k_Translator.c
    src/M68k_SR.c
    src/M68k_MULDIV.c
    src/M68k_MOVE.c
    src/M68k_EA.c
    src/M68k_Interpreter.cpp
    src/M68k_INT_LINE0.cpp
    src/M68k_INT_LINE4.cpp
    src/M68k_INT_LINE5.cpp
    src/M68k_INT_LINE6.cpp
    src/M68k_INT_LINE7.cpp
    src/M68k_INT_LINE8.cpp
    src/M68k_INT_LINE9.cpp
    src/M68k_INT_LINEA.cpp
    src/M68k_INT_LINEB.cpp
    src/M68k_INT_LINEC.cpp
    src/M68k_INT_LINED.cpp
    src/M68k_INT_LINEE.cpp
    src/M68k_INT_LINEF.cpp
    src/M68k_INT_MOVE.cpp
    src/M68k_LINE0.c
    src/M68k_LINE4.c
    src/M68k_LINE5.c
    src/M68k_LINE6.c
    src/M68k_LINE8.c
    src/M68k_LINE9.c
    src/M68k_LINEB.c
    src/M68k_LINEC.c
    src/M68k_LINED.c
    src/M68k_LINEE.c
    src/M68k_LINEF.c
    src/M68k_Exception.c
    src/M68k_ExceptionEntry.c
    src/M68k_CC.c
    src/ExecutionLoop.c
    src/TranslatorContext.cpp
    src/PPC_Translator.cpp
    src/PPC_ExecutionLoop.cpp
    src/PPC_TranslatorContext.cpp
    src/PPC_LoadStore.cpp
    src/PPC_FPU.cpp
    src/PPC_SystemInstructions.cpp
    src/PPC_Arithmetic.cpp
    src/LRUCache.cpp
    src/ReturnStack.cpp
    
    src/math/__rem_pio2.c
    src/math/__rem_pio2_large.c
    src/math/__tan.c
    src/math/__sin.c
    src/math/__cos.c
    src/math/__expo2.c
    src/math/atan.c
    src/math/atanh.c
    src/math/acos.c
    src/math/asin.c
    src/math/tan.c
    src/math/tanh.c
    src/math/scalbn.c
    src/math/floor.c
    src/math/cosh.c
    src/math/exp.c
    src/math/exp10.c
    src/math/exp2.c
    src/math/expm1.c
    src/math/log.c
    src/math/log1p.c
    src/math/log10.c
    src/math/log2.c
    src/math/sinh.c
    src/math/pow.c
    src/math/modf.c
    src/math/sincos.c
    src/math/sin.c
    src/math/cos.c
    src/math/remquo.c
    src/math/96bit.c
)

set(OVERLAY_FILES
    src/overlays/emu68.dts
    src/overlays/diagnostic.dts
    src/overlays/unicam.dts
    src/overlays/emmc.dts
    src/overlays/sdhc.dts
    src/overlays/z2ram.dts
    src/overlays/pal.dts
    src/overlays/ntsc.dts
    src/overlays/noscsi.dts
    src/overlays/logo.dts
    src/overlays/videocore.dts
    src/overlays/pistorm.dts
    src/overlays/slowram.dts
    src/overlays/swap_df0.dts
    src/overlays/logger.dts
    src/overlays/cma.dts
    src/overlays/pcie.dts
    src/overlays/vc5-hdmi.dts
    src/overlays/ppc.dts
)

build_devicetree(OVERLAY_FILES)

set_source_files_properties(src/math/96bit.c PROPERTIES COMPILE_FLAGS 
    "${M68K_SAVED_TEMPS} ${M68K_FIXED_REGS}" ${CONTEXT_RESERVE_FLAGS})
set_source_files_properties(src/math/__rem_pio2_large.c PROPERTIES COMPILE_FLAGS
    "-Wno-error=maybe-uninitialized ${M68K_SAVED_TEMPS} ${M68K_FIXED_REGS}" ${CONTEXT_RESERVE_FLAGS})
set_source_files_properties(src/math/__rem_pio2.c PROPERTIES COMPILE_FLAGS
    "-Wno-error=maybe-uninitialized ${M68K_SAVED_TEMPS} ${M68K_FIXED_REGS}" ${CONTEXT_RESERVE_FLAGS})

set_source_files_properties(
    src/M68k_Interpreter.cpp 
    src/M68k_INT_LINE0.cpp 
    src/M68k_INT_LINE4.cpp 
    src/M68k_INT_LINE5.cpp 
    src/M68k_INT_LINE6.cpp 
    src/M68k_INT_LINE7.cpp 
    src/M68k_INT_LINE8.cpp 
    src/M68k_INT_LINE9.cpp 
    src/M68k_INT_LINEA.cpp 
    src/M68k_INT_LINEB.cpp 
    src/M68k_INT_LINEC.cpp 
    src/M68k_INT_LINED.cpp 
    src/M68k_INT_LINEE.cpp 
    src/M68k_INT_LINEF.cpp 
    src/M68k_INT_MOVE.cpp 
    PROPERTIES COMPILE_FLAGS 
    "${M68K_FIXED_REGS}" ${CONTEXT_RESERVE_FLAGS})

# ExecutionLoop breaks the C ABI for aarch64. All m68k registers are fixed (x13-x29)
# The temporary arm code and PC are fixed too (x12, x18)
set_source_files_properties(src/ExecutionLoop.c PROPERTIES COMPILE_FLAGS 
    "${M68K_FIXED_REGS}" ${CONTEXT_RESERVE_FLAGS})


# TODO: PPC need a check which regs need really to be saved here...
set_source_files_properties(src/PPC_Translator.cpp PROPERTIES COMPILE_FLAGS 
    "-fcall-used-x4 -fcall-used-x5 -fcall-used-x6 -fcall-used-x7 -fcall-used-x8 \
     -fcall-used-x9 -fcall-used-x10 -fcall-used-x11 -ffixed-x12 -ffixed-x18  \
     -ffixed-x19 -ffixed-x20 -ffixed-x21 -ffixed-x22 -ffixed-x23 -ffixed-x24 -ffixed-x25 -ffixed-x26 \
     -ffixed-x27 -ffixed-x28 -ffixed-x29" ${CONTEXT_RESERVE_FLAGS})

set_source_files_properties(src/PPC_ExecutionLoop.cpp PROPERTIES COMPILE_FLAGS 
    "-ffixed-x12 -ffixed-x13 -ffixed-x14 -ffixed-x15 -ffixed-x16 -ffixed-x17 -ffixed-x18 \
     -ffixed-x19 -ffixed-x20 -ffixed-x21 -ffixed-x22 -ffixed-x23 -ffixed-x24 -ffixed-x25 -ffixed-x26 \
     -ffixed-x27 -ffixed-x28 -ffixed-x29" ${CONTEXT_RESERVE_FLAGS})


set_source_files_properties(src/LRUCache.cpp PROPERTIES COMPILE_FLAGS 
    "-ffixed-x12 -ffixed-x13 -ffixed-x14 -ffixed-x15 -ffixed-x16 -ffixed-x17 -ffixed-x18 \
     -ffixed-x19 -ffixed-x20 -ffixed-x21 -ffixed-x22 -ffixed-x23 -ffixed-x24 -ffixed-x25 -ffixed-x26 \
     -ffixed-x27 -ffixed-x28 -ffixed-x29" ${CONTEXT_RESERVE_FLAGS})

# Exception entry may be called from translated code directly so it breaks the C ABI for aarch64. 
# All m68k registers are fixed (x13-x29)
# The temporary arm code and PC are fixed too (x12, x18)
set_source_files_properties(src/M68k_ExceptionEntry.c PROPERTIES COMPILE_FLAGS 
    "${M68K_SAVED_TEMPS} ${M68K_FIXED_REGS}" ${CONTEXT_RESERVE_FLAGS})

# ExecutionLoop breaks the C ABI for aarch64. All m68k registers are fixed (x13-x29)
# The temporary arm code and PC are fixed too (x12, x18)
set_source_files_properties(src/aarch64/vectors.c PROPERTIES COMPILE_FLAGS 
     "-ffixed-x19 -ffixed-x20 -ffixed-x21 -ffixed-x22 -ffixed-x23 -ffixed-x24 -ffixed-x25 -ffixed-x26 \
      -ffixed-x27 -ffixed-x28 -ffixed-x29" ${CONTEXT_RESERVE_FLAGS})

if (${TARGET} IN_LIST SUPPORTED_TARGETS)
    message("-- Selected target machine: ${TARGET}")
    if(${TARGET} STREQUAL "raspi64")
        list(APPEND TARGET_FILES src/raspi/start_rpi64.c)
        list(APPEND TARGET_FILES src/raspi/support_rpi.c)
        list(APPEND TARGET_FILES src/raspi/topaz.c)
        list(APPEND TARGET_FILES src/raspi/alice_splash.c src/raspi/alice_setup.c src/raspi/alice_opts.c)
        if(NOT EMU68_SKIP_FIRMWARE)
            download_raspi_firmware()
        endif()
        if(${VARIANT} STREQUAL "pistorm" OR ${VARIANT} STREQUAL "pistorm-classic")
            if(${VARIANT} STREQUAL "pistorm")
                bin_to_header(${CMAKE_SOURCE_DIR}/firmware/pistorm/firmware_ps16.bin.gz)
                bin_to_header(${CMAKE_SOURCE_DIR}/firmware/pistorm/firmware_ps32.bin.gz)
                bin_to_header(${CMAKE_SOURCE_DIR}/firmware/pistorm/firmware_ps32_stealth.bin.gz)
                install(DIRECTORY ${CMAKE_SOURCE_DIR}/firmware/pistorm DESTINATION firmware/
                    PATTERN "firmware_ps32_bcm2712*" EXCLUDE)
            else()
                install(DIRECTORY ${CMAKE_SOURCE_DIR}/firmware/pistorm-classic DESTINATION firmware/)
            endif()
            set(KERNEL_NAME Emu68-${VARIANT}.gz)
            configure_file(scripts/config_pistorm.txt scripts/config.txt @ONLY)
            install(FILES ${CMAKE_BINARY_DIR}/Emu68.img.gz DESTINATION . RENAME ${KERNEL_NAME})
            install(FILES ${CMAKE_BINARY_DIR}/scripts/config.txt DESTINATION .)
            install(FILES ${CMAKE_SOURCE_DIR}/documentation/overlays.md DESTINATION overlays/)
        else()
            install(FILES ${CMAKE_BINARY_DIR}/Emu68.img.gz DESTINATION .)
            install(FILES ${CMAKE_SOURCE_DIR}/scripts/config.txt DESTINATION .)
        endif()
        add_compile_definitions(RASPI)
    elseif(${TARGET} STREQUAL "bcm2712")
        list(APPEND TARGET_FILES
            src/bcm2712/start_bcm2712.c
            src/bcm2712/support_bcm2712.c
            src/bcm2712/bcm2712_hdmi.c
            src/raspi/topaz.c
        )
        include_directories(src/bcm2712)
        install(FILES
            ${CMAKE_SOURCE_DIR}/firmware/bcm2712-rpi-5-b.dtb
            ${CMAKE_SOURCE_DIR}/firmware/bcm2712d0-rpi-5-b.dtb
            ${CMAKE_SOURCE_DIR}/firmware/bcm2712-rpi-cm5-cm5io.dtb
            ${CMAKE_SOURCE_DIR}/firmware/bcm2712-rpi-cm5l-cm5io.dtb
            DESTINATION .
        )
        if(${VARIANT} STREQUAL "pistorm")
            list(APPEND TARGET_FILES
                src/pistorm/ps_bcm2712_efinix.c
            )
            file(MAKE_DIRECTORY ${CMAKE_BINARY_DIR}/include)
            bin_to_header(${CMAKE_SOURCE_DIR}/firmware/pistorm/firmware_ps32_bcm2712.bin.gz)
            set(KERNEL_NAME Emu68-pistorm5.gz)
            configure_file(scripts/config_pistorm.txt scripts/config.txt @ONLY)
            install(FILES ${CMAKE_BINARY_DIR}/Emu68.img.gz DESTINATION . RENAME ${KERNEL_NAME})
            install(FILES ${CMAKE_BINARY_DIR}/scripts/config.txt DESTINATION .)
            install(FILES ${CMAKE_SOURCE_DIR}/firmware/pistorm/firmware_ps32_bcm2712.LICENSE.txt DESTINATION . RENAME PiStorm_Firmware.LICENSE.txt)
            install(FILES ${CMAKE_SOURCE_DIR}/documentation/overlays.md DESTINATION overlays/)
        else()
            install(FILES ${CMAKE_BINARY_DIR}/Emu68.img.gz DESTINATION .)
            install(FILES ${CMAKE_SOURCE_DIR}/scripts/config.txt DESTINATION .)
        endif()
        add_compile_definitions(RASPI BCM2712)
        if(ENABLE_SWD_68K)
            message("-- Enabling optional SWD_68K debug agent")
            add_compile_definitions(SWD_68K)
        endif()
    elseif(${TARGET} STREQUAL "pbpro")
        list(APPEND TARGET_FILES
            src/pine64/start_pbpro.c
            src/pine64/support_pbpro.c
        )
        install(FILES ${CMAKE_SOURCE_DIR}/blobs/rk3399-pinebookpro.dtb DESTINATION .)
        install(FILES ${CMAKE_BINARY_DIR}/Emu68.img.gz DESTINATION .)
        install(FILES ${CMAKE_SOURCE_DIR}/scripts/extlinux.conf DESTINATION extlinux/)
    elseif(${TARGET} STREQUAL "virt")
        list(APPEND TARGET_FILES
            src/virt/start_virt.c
            src/virt/support_virt.c
        )
        install(FILES ${CMAKE_BINARY_DIR}/Emu68.img.gz DESTINATION .)
    endif()

    set(TARGET_ARCH "aarch64")
else()
    message(FATAL_ERROR "Wrong target machine specified: ${TARGET}")
endif()

if (${VARIANT} IN_LIST SUPPORTED_VARIANTS)
    message("-- Selected variant: ${VARIANT}")
    if(${VARIANT} STREQUAL "pistorm" OR ${VARIANT} STREQUAL "pistorm-classic")
        if(${TARGET} STREQUAL "raspi64" OR ${TARGET} STREQUAL "bcm2712")
            add_compile_definitions(PISTORM_ANY_MODEL)
            if(${VARIANT} STREQUAL "pistorm")
                add_compile_definitions(PISTORM)
                if(${TARGET} STREQUAL "bcm2712")
                    list(APPEND BASE_FILES
                        src/pistorm/ps_bcm2712_protocol.c
                    )
                else()
                    list(APPEND BASE_FILES
                        src/pistorm/ps_protocol.c
                    )
                endif()
            else()
                if(${TARGET} STREQUAL "bcm2712")
                    message(FATAL_ERROR "PiStorm Classic variant is only supported on raspi64 target.")
                endif()
                add_compile_definitions(PISTORM_CLASSIC)
                list(APPEND BASE_FILES
                    src/pistorm/ps_classic_protocol.c
                    src/pistorm/cpld.c
                    src/pistorm/libxsvf/xsvf.c
                    src/pistorm/libxsvf/tap.c
                    src/pistorm/libxsvf/svf.c
                    src/pistorm/libxsvf/statename.c
                    src/pistorm/libxsvf/scan.c
                    src/pistorm/libxsvf/play.c
                )
            endif()
            include_directories(src/pistorm)
            list(APPEND BASE_FILES
                src/boards/z2ram.c
                src/boards/emu68rom.c
            )
        else()
            message(FATAL_ERROR "PiStorm variants are supported on raspi targets, only.")
        endif()
    endif()
else()
    message(FATAL_ERROR "Wrong variant selected: ${VARIANT}")
endif()

list(APPEND ARCH_FILES
    src/aarch64/start.c
    src/aarch64/mmu.c
    src/aarch64/RegisterAllocator64.c
    src/aarch64/vectors.c
    src/aarch64/intc.c
)

set(LINKER_SCRIPT ${CMAKE_SOURCE_DIR}/scripts/ldscript-be64.lds)
add_link_options(
    -Wl,--build-id
    -nostdlib
    -nostartfiles
    -nodefaultlibs
    -static
    -static-libgcc
    -Wl,-EB
    -Wl,-Map,${CMAKE_BINARY_DIR}/Emu68.map
    -Wl,--format=elf64-bigaarch64
    -T ${LINKER_SCRIPT}
)

add_compile_options(
    -mbig-endian
    -ffreestanding
    -O3
    -march=armv8-a+crc
    -mtune=cortex-a72
    -fomit-frame-pointer
    -fno-exceptions
    -fno-unwind-tables
    -fno-asynchronous-unwind-tables
    -fno-stack-protector
    -fno-pic
    -fno-pie
    -fno-semantic-interposition
    -falign-functions=32
    -Wall
    -Wextra
    -Werror
    -ffixed-x12
    ${CONTEXT_RESERVE_FLAGS}
)

if (CMAKE_COMPILER_IS_GNUCC AND CMAKE_C_COMPILER_VERSION VERSION_GREATER_EQUAL 10.0)
    add_compile_options(-mno-outline-atomics)
endif()

add_executable(Emu68.elf
    ${ARCH_FILES}
    ${TARGET_FILES}
    ${BASE_FILES}
    ${EMU68_FILES}
)

if(FRF_RTG_HANDOFF)
    if(NOT FRF_VIRTUAL_AGA OR NOT "${TARGET}" STREQUAL "raspi64")
        message(FATAL_ERROR "FRF_RTG_HANDOFF needs Pi standalone virtual AGA")
    endif()
    target_compile_definitions(Emu68.elf PRIVATE FRF_RTG_HANDOFF=1)
endif()

if(${TARGET} STREQUAL "bcm2712" AND ${VARIANT} STREQUAL "pistorm")
    add_dependencies(Emu68.elf firmware_ps32_bcm2712.bin.gz_header)
endif()

# Disable exceptions and RTTI for all C++ files
target_compile_options(Emu68.elf
  PRIVATE $<$<COMPILE_LANGUAGE:CXX>:-fno-rtti -fno-exceptions>
)

add_custom_command(
    TARGET Emu68.elf POST_BUILD
    COMMAND ${CMAKE_OBJCOPY} -v -O binary "${CMAKE_BINARY_DIR}/Emu68.elf" "${CMAKE_BINARY_DIR}/Emu68.img"
    COMMAND ${GZIP} -f "${CMAKE_BINARY_DIR}/Emu68.img"
    WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}
)


# FRF standalone USB: USPi DWC2 host adapted to Emu68's big-endian AArch64
# kernel, high virtual addresses, interrupt routing and TLSF allocator.
if(FRF_VIRTUAL_AGA)
    target_sources(Emu68.elf PRIVATE ${CMAKE_SOURCE_DIR}/src/boards/frf_z3ram.c)
    # Alice68: the network board and the Pi 4's WiFi on CPU1 (src/alice)
    target_sources(Emu68.elf PRIVATE
        ${CMAKE_SOURCE_DIR}/src/alice/alice_net.c
        ${CMAKE_SOURCE_DIR}/src/alice/alice_status.c
        ${CMAKE_SOURCE_DIR}/src/alice/wifi/sdio.c
        ${CMAKE_SOURCE_DIR}/src/alice/wifi/chip.c
        ${CMAKE_SOURCE_DIR}/src/alice/wifi/fmac.c
        ${CMAKE_SOURCE_DIR}/src/alice/bt/bthost.c
        ${CMAKE_SOURCE_DIR}/src/alice/bt/bt_pi.c)
    target_include_directories(Emu68.elf PRIVATE ${CMAKE_SOURCE_DIR}/src/alice)
endif()

if(FRF_WIFI_GUEST_COMPAT)
    target_sources(Emu68.elf PRIVATE ${CMAKE_SOURCE_DIR}/src/frf_wifi/frf_wifi_guest_compat.c)
    target_compile_definitions(Emu68.elf PRIVATE FRF_WIFI_GUEST_COMPAT=1)
endif()

if(FRF_NET_Z2_BRIDGE)
    target_sources(Emu68.elf PRIVATE
        ${CMAKE_SOURCE_DIR}/src/frf_net/frf_net_bridge.c
        ${CMAKE_SOURCE_DIR}/src/frf_net/frf_net_z2board.c)
    target_include_directories(Emu68.elf PRIVATE ${CMAKE_SOURCE_DIR}/src/frf_net)
endif()
if(FRF_WIFI_SD1_ENUM)
    target_sources(Emu68.elf PRIVATE
        ${CMAKE_SOURCE_DIR}/src/frf_net/frf_sdio_probe.c
        ${CMAKE_SOURCE_DIR}/src/frf_net/frf_wifi_sd1_adapter.c)
    target_include_directories(Emu68.elf PRIVATE ${CMAKE_SOURCE_DIR}/src/frf_net)
    target_compile_definitions(Emu68.elf PRIVATE FRF_WIFI_SD1_ENUM=1)
endif()

if(FRF_WIFI_HW_PROBE)
    target_sources(Emu68.elf PRIVATE ${CMAKE_SOURCE_DIR}/src/frf_wifi/frf_wifi_hw_probe.c)
    target_compile_definitions(Emu68.elf PRIVATE FRF_WIFI_HW_PROBE=1)
endif()

if(FRF_USB_HOST)
    if(NOT "${TARGET}" STREQUAL "raspi64")
        message(FATAL_ERROR "FRF_USB_HOST currently supports Raspberry Pi only")
    endif()
    if(FRF_USB_NATIVE_DWC2)
        if(NOT AGA_PI3)
            # EMU68AGA Pi 4: the BCM2711's DWC2 OTG controller (the USB-C port,
            # or the CM4's USB 2.0 port) sits at the same bus address
            # 0x7E980000, which Emu68 maps at the same 0xF2980000 alias, with
            # the same 0xC0000000 DMA alias for the first GB. The Pi 4's
            # USB-A ports are the VL805 on PCIe: use rondoval's xhci.device
            # with Neptune from AmigaOS for those.
            message(STATUS "EMU68AGA: TinyUSB DWC2 host on a non-Pi3 kernel (Pi 4 USB-C / CM4 USB2)")
        endif()
        if(FRF_USB_TINYUSB)
            set(FRF_TUSB ${CMAKE_SOURCE_DIR}/third_party/tinyusb/src)
            target_sources(Emu68.elf PRIVATE
                ${CMAKE_SOURCE_DIR}/src/frf_usb/native/frf_usb_native.c
                ${CMAKE_SOURCE_DIR}/src/frf_usb/xhci/frf_xhci.c
                ${CMAKE_SOURCE_DIR}/src/frf_usb/native/frf_native_keyboard.c
                ${CMAKE_SOURCE_DIR}/src/frf_usb/tinyusb/frf_tinyusb_host.c
                ${CMAKE_SOURCE_DIR}/src/frf_usb/tinyusb/frf_usb_packet_capture.c
                ${CMAKE_SOURCE_DIR}/src/frf_usb/tinyusb/frf_tinyusb_msc_bridge.c
                ${CMAKE_SOURCE_DIR}/src/frf_usb/tinyusb/frf_tinyusb_pad.c
                ${CMAKE_SOURCE_DIR}/src/frf_usb/frf_joymap.c
                ${CMAKE_SOURCE_DIR}/src/frf_usb/tinyusb/frf_r19_hid_descriptor.c
                ${CMAKE_SOURCE_DIR}/src/frf_usb/tinyusb/frf_r20_hardware_profile.c
                ${CMAKE_SOURCE_DIR}/src/frf_usb/tinyusb/frf_tinyusb_xpad_vendor.c
                ${CMAKE_SOURCE_DIR}/src/frf_usb/frf_usb_mass_board.c
                ${FRF_TUSB}/tusb.c
                ${FRF_TUSB}/common/tusb_fifo.c
                ${FRF_TUSB}/host/usbh.c
                ${FRF_TUSB}/host/hub.c
                ${FRF_TUSB}/class/hid/hid_host.c
                ${FRF_TUSB}/class/msc/msc_host.c
                ${FRF_TUSB}/portable/synopsys/dwc2/hcd_dwc2.c
                ${FRF_TUSB}/portable/synopsys/dwc2/dwc2_common.c)
            target_include_directories(Emu68.elf PRIVATE
                ${FRF_TUSB} ${CMAKE_SOURCE_DIR}/src/frf_usb/tinyusb
                ${CMAKE_SOURCE_DIR}/src/frf_usb/native ${CMAKE_SOURCE_DIR}/src/frf_usb)
            target_compile_definitions(Emu68.elf PRIVATE
                FRF_USB_HOST=1 FRF_USB_NATIVE_DWC2=1 FRF_USB_TINYUSB=1)
            if(FRF_TINYUSB_MSC_WRITE)
                target_compile_definitions(Emu68.elf PRIVATE FRF_TINYUSB_MSC_WRITE=1)
            endif()
            foreach(FRF_TINYUSB_SRC tusb.c common/tusb_fifo.c host/usbh.c
                    host/hub.c class/hid/hid_host.c class/msc/msc_host.c
                    portable/synopsys/dwc2/hcd_dwc2.c
                    portable/synopsys/dwc2/dwc2_common.c)
                set_property(SOURCE ${FRF_TUSB}/${FRF_TINYUSB_SRC} APPEND PROPERTY
                    COMPILE_OPTIONS -U_FORTIFY_SOURCE -D_FORTIFY_SOURCE=0)
            endforeach()
            set_source_files_properties(
                ${FRF_TUSB}/portable/synopsys/dwc2/hcd_dwc2.c
                ${FRF_TUSB}/portable/synopsys/dwc2/dwc2_common.c
                PROPERTIES COMPILE_OPTIONS "-Wno-error=scalar-storage-order")
            # Only hardware register unions/structs in dwc2_type.h use LE
            # scalar-storage-order. Host stack and controller descriptors
            # remain normal big-endian, including pointers passed by TinyUSB.
            message(STATUS "Experimental TinyUSB host compiled directly into EMU68AGA")
        else()
        target_sources(Emu68.elf PRIVATE
            ${CMAKE_SOURCE_DIR}/src/frf_usb/native/frf_dwc2.c
            ${CMAKE_SOURCE_DIR}/src/frf_usb/native/frf_dwc2_pio.c
            ${CMAKE_SOURCE_DIR}/src/frf_usb/native/frf_usb_native_hid.c
            ${CMAKE_SOURCE_DIR}/src/frf_usb/native/frf_native_keyboard.c
            ${CMAKE_SOURCE_DIR}/src/frf_usb/native/frf_usb_native.c)
        target_include_directories(Emu68.elf PRIVATE
            ${CMAKE_SOURCE_DIR}/src/frf_usb
            ${CMAKE_SOURCE_DIR}/src/frf_usb/native ${CMAKE_SOURCE_DIR}/src/frf_usb)
        target_compile_definitions(Emu68.elf PRIVATE
            FRF_USB_HOST=1 FRF_USB_NATIVE_DWC2=1)
        message(STATUS "FRF native DWC2: NO USPi sources linked; diagnostic ONLY")
        endif()
    else()
    if(FRF_USB_PASSIVE_TEST)
        target_sources(Emu68.elf PRIVATE
            ${CMAKE_SOURCE_DIR}/src/frf_usb/native/frf_dwc2.c)
        target_include_directories(Emu68.elf PRIVATE ${CMAKE_SOURCE_DIR}/src/frf_usb/native ${CMAKE_SOURCE_DIR}/src/frf_usb)
        target_compile_definitions(Emu68.elf PRIVATE FRF_USB_PASSIVE_TEST=1)
    endif()
    # Alice68: the USPi host (FRF's Pi 3 path) is removed. USPi is GPL-3.0-or-later
    # and the chipset core is GPL-2.0-only: a kernel linking both cannot be
    # distributed (see THIRD_PARTY_NOTICES.md). Use FRF_USB_NATIVE_DWC2 +
    # FRF_USB_TINYUSB (MIT) or FRF_USB_HOST=OFF.
    message(FATAL_ERROR "FRF_USB_HOST without FRF_USB_NATIVE_DWC2/FRF_USB_TINYUSB needs USPi (GPL-3), which Alice68 does not carry")
    endif()
endif()

# AGA-PISTORM: virtual AGA chipset core + glue
if(AGA_PISTORM)
    file(GLOB AGA_CORE_SRC ${AGA_PISTORM}/core/src/*.c)
    target_sources(Emu68.elf PRIVATE ${AGA_CORE_SRC} ${AGA_PISTORM}/arm/aga_glue.c ${AGA_PISTORM}/arm/aga_hvs.c ${AGA_PISTORM}/arm/aga_audio.c ${AGA_PISTORM}/arm/aga_diag.c ${AGA_PISTORM}/arm/aga_rgbout.c ${AGA_PISTORM}/arm/aga_hdmi.c ${AGA_PISTORM}/arm/aga_v3d.c ${AGA_PISTORM}/arm/aga_pad.c ${AGA_PISTORM}/arm/aga_usb.c)
    target_include_directories(Emu68.elf PRIVATE ${AGA_PISTORM}/core/include ${AGA_PISTORM}/arm)
    target_compile_definitions(Emu68.elf PRIVATE AGA_PISTORM=1)
    if(FRF_VIRTUAL_AGA)
        target_compile_definitions(Emu68.elf PRIVATE FRF_VIRTUAL_AGA=1)
    endif()
    # AGA_DIAG turns on the per-trap counters. It cannot be passed as
    # -DCMAKE_C_FLAGS=-DAGA_DIAG: this project sets CMAKE_C_FLAGS itself, so a
    # cache value handed in on the command line is overwritten and silently
    # dropped. That is what happened - the 'diag' kernel was byte-for-byte as
    # uninstrumented as the shipping one, and traps_read/traps_write read 0 in
    # every measurement taken with it.
    option(AGA_DIAG "AGA-PISTORM: per-trap diagnostic counters" OFF)
    if(AGA_DIAG)
        target_compile_definitions(Emu68.elf PRIVATE AGA_DIAG=1)
    endif()
    # AGA_PI3 builds the Raspberry Pi 3 kernel: VideoCore IV display lists, the
    # MMU chip RAM map, a longer audio lead and frame skip. Without it the kernel
    # is the Pi 4 / CM4 one. Both detect the Pi they run on and report both.
    option(AGA_PI3 "AGA-PISTORM: the Raspberry Pi 3 kernel" OFF)
    if(AGA_PI3)
        target_compile_definitions(Emu68.elf PRIVATE AGA_PI3=1)
        # Scheduled for the Pi 3's in-order Cortex-A53, not the Pi 4's
        # out-of-order A76 Emu68 tunes for (RGB2RTG 0.75: a big part of Jim
        # Power's 41 -> 50 fps on a Pi 3). The last -mtune given wins over
        # add_compile_options' one.
        target_compile_options(Emu68.elf PRIVATE -mtune=cortex-a53)
    endif()
    # GCC 14.2's vectorisers get big-endian AArch64 wrong (2026-10-10, proven
    # under qemu-aarch64_be with Ubuntu's gcc-14 and Arm's 14.2.rel1):
    #  - tuned for the A53, the loop and SLP vectorisers together swapped
    #    words 2/3 and 7/8 of aga_sharp.h's area kernel - the Pi 3's Sharp
    #    picture had dark lines;
    #  - at every tuning (A53, A72, A76) the loop vectoriser turned a
    #    left/right peak loop over interleaved stereo frames into one that
    #    reports the right channel's peak for both (host/tests/test_audio).
    # Arm GNU Toolchain 15.3.rel2 builds both correctly, and the host tests
    # and the regression frames pass with it big-endian at both tunings -
    # tools/build-wsl.sh uses it (toolchains/aarch64_be-arm-gnu.cmake) for
    # the classic kernels; the PiStorm16 one stays on Ubuntu's gcc-14 as it
    # always was. With an older GCC the Pi 3 kernel is built without the
    # vectoriser, so its picture is right, only slower.
    if(CMAKE_C_COMPILER_ID STREQUAL "GNU" AND CMAKE_C_COMPILER_VERSION VERSION_LESS 15.0)
        message(WARNING "AGA-PISTORM: GCC ${CMAKE_C_COMPILER_VERSION} miscompiles big-endian vector code - use the Arm GNU Toolchain 15.3")
        if(AGA_PI3)
            target_compile_options(Emu68.elf PRIVATE -fno-tree-vectorize)
        endif()
    endif()
    # AGA_PROBES keeps the per-frame measurements (lock and chunk timing, PMU
    # cache counters, the memory probe, real Paula reads, audio and register
    # captures, the lag histogram, the Pi 3 display-list watch). Test kernels
    # only: the published ones are built without it.
    option(AGA_PROBES "AGA-PISTORM: per-frame measurements for test kernels" OFF)
    if(AGA_PROBES OR AGA_DIAG)
        target_compile_definitions(Emu68.elf PRIVATE AGA_PROBES=1)
    endif()
    set_source_files_properties(${AGA_CORE_SRC} ${AGA_PISTORM}/arm/aga_glue.c ${AGA_PISTORM}/arm/aga_hvs.c ${AGA_PISTORM}/arm/aga_audio.c ${AGA_PISTORM}/arm/aga_diag.c ${AGA_PISTORM}/arm/aga_rgbout.c ${AGA_PISTORM}/arm/aga_hdmi.c ${AGA_PISTORM}/arm/aga_v3d.c ${AGA_PISTORM}/arm/aga_pad.c ${AGA_PISTORM}/arm/aga_usb.c
        PROPERTIES COMPILE_FLAGS "-Wno-error -Wno-unused-parameter -Wno-unused-function")
endif()

add_subdirectory(external)

target_link_libraries(Emu68.elf libdeflate_static)
target_include_directories(Emu68.elf PRIVATE ${CMAKE_SOURCE_DIR}/include ${CMAKE_SOURCE_DIR}/external/capstone/include)
target_include_directories(Emu68.elf PRIVATE ${CMAKE_BINARY_DIR}/include)
target_compile_definitions(Emu68.elf PRIVATE 
    EMU68_VERSION_MAJOR=${CMAKE_PROJECT_VERSION_MAJOR}
    EMU68_VERSION_MINOR=${CMAKE_PROJECT_VERSION_MINOR}
)

if(ENABLE_DISASM)
    target_compile_definitions(Emu68.elf PRIVATE EMU68_ENABLE_DISASM=1)
    target_link_libraries(Emu68.elf capstone_static)
endif()

# Before generating the version.h file, check if the patch version is empty and set it to 0 if it is
if("${CMAKE_PROJECT_VERSION_PATCH}" STREQUAL "")
    set(EMU68_VERSION_PATCH 0)
else()
    set(EMU68_VERSION_PATCH ${CMAKE_PROJECT_VERSION_PATCH})
endif()

configure_file(include/version.h.in include/version.h @ONLY)
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${CMAKE_SOURCE_DIR}/.git/index)
