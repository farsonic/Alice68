# What Alice68 changes in Emu68

Alice68's kernel is [Emu68](https://github.com/michalsc/Emu68) by Michal Schulz (MPL-2.0), at Emu68 26.0 (`3428f78`), changed in four layers (AGA-PiStorm's, made for Emu68 `0ba3a89`, 1.1.0-beta.1, kept on top of 26.0). This page lists every Emu68 file that is not as it is upstream, who changed it and why. Emu68's files keep their MPL-2.0 headers and the changes to them are MPL-2.0; new files say their own licence.

Made by `tools/emu68-changes.py` from git, at Alice68 `d238ac6`. To see any change itself:

- AGA-PiStorm's layer: `arm/emu68-aga.patch` (its patch against Emu68 `0ba3a89`, as released);
- the other layers: `git diff 2b56a31 HEAD -- third_party/Emu68/<file>`, or `git log 2b56a31..HEAD -- third_party/Emu68/<file>` for each commit.

| Layer | What it is | Where |
|---|---|---|
| 1. **AGA-PiStorm** 1.120 (Astair86) | the virtual AGA chipset: Emu68 hooked to it | `arm/emu68-aga.patch`, applied on the `upstream` branch (`2b56a31`) |
| 2. **FRF** EMU68AGA Bare Metal v0.10.44 (Future Retro Fusion) | the standalone machine: virtual CIAs, ROM and ADF boot, Zorro III RAM, TinyUSB on USB-C | commit `1b4c426` |
| 3. **Emu68** 26.0 and `1_1_wip` | Emu68 26.0 (`3428f78`) on the `upstream` branch; before it, the data-cache range opcodes (`582253e`), now in 26.0 | commits `5591bf1`, `a3b1681` |
| 4. **Alice68** | the Pi 4 port, the USB card, the network card, the splash, `alice68hdf.device` on the ROM board | the commits since |

**In numbers:** Emu68 at `0ba3a89` has 346 files; **176 of them are exactly as upstream**. AGA-PiStorm's patch changes 15 of them and adds 3; since then 104 files have been changed (15 of them also by AGA-PiStorm) and 67 removed, and 364 added - most of them TinyUSB and the new drivers, in files of their own.

**Alice68 has not changed the 68k translator** (`src/M68k_*.c`, `src/ExecutionLoop.c`): what differs there is AGA-PiStorm's, FRF's and Emu68's own development branch's (this sentence is checked by the script).

## 1. AGA-PiStorm's patch (Emu68 `0ba3a89` to the `upstream` branch)

| File | Lines | What and why |
|---|---|---|
| `CMakeLists.txt` | +79 -2 | builds AGA-PiStorm's chipset core (`core/`, `arm/`) into the kernel |
| `include/M68k.h` | +1 -0 | one field: the interrupt level the virtual Paula asks for |
| `include/logo/logo_aga.h` (new) | +638 -0 | AGA-PiStorm's boot logo (generated) |
| `include/logo/logo_aga_rgb.h` (new) | +8945 -0 | AGA-PiStorm's colour boot splash (generated) |
| `include/support_rpi.h` | +2 -0 | two declarations for the measured clock rate |
| `src/ExecutionLoop.c` | +116 -0 | interrupts from the virtual Paula; a counter of translation units run; the chipset core using the bus |
| `src/M68k_LINE4.c` | +8 -0 | RESET handling for the virtual machine |
| `src/M68k_MULDIV.c` | +4 -0 | an Emu68 fix for 64-bit MULx results (Emu68 `874c3a6`, carried by AGA-PiStorm) |
| `src/M68k_Translator.c` | +8 -0 | counts translations (for the sandbox's statistics) |
| `src/aarch64/mmu.c` | +67 -2 | reserves the virtual chip RAM and the GPU's room after the output frames |
| `src/aarch64/start.c` | +208 -0 | starts the chipset core on its own core; the virtual chip RAM; the RGB-port output |
| `src/aarch64/vectors.c` | +482 -4 | the custom chips' registers ($DFFxxx) go to the virtual chipset; WHDLoad's hold on interrupts |
| `src/cache.c` | +24 -0 | cache handling for the virtual chip RAM |
| `src/pistorm/ps_classic_protocol.c` | +241 -42 | a locked bus API shared with the chipset core; Ctrl-Amiga-Amiga with the bus wedged |
| `src/pistorm/ps_protocol.c` | +261 -42 | the same for the PiStorm32 protocol |
| `src/raspi/start_rpi64.c` | +74 -1 | AGA-PiStorm's splash and logo |
| `src/raspi/support_rpi.c` | +48 -0 | asks the firmware for the clock rate it really measures |
| `toolchains/aarch64_be-arm-gnu.cmake` (new) | +27 -0 | a toolchain file for the Arm GNU big-endian compiler |

## 2. Changed since: files that were there

Lines per layer (added / removed), from each commit; a file changed by AGA-PiStorm too is marked *.

| File | FRF | Emu68 26.0 / `1_1_wip` | Alice68 | What and why |
|---|---|---|---|---|
| `.github/workflows/cmake.yml` |  | +29 -20 |  | **Emu68:** Emu68 26.0 (`3428f78`): upstream's own change, as released |
| `.gitmodules` |  | +1 -1 |  | **Emu68:** Emu68 26.0 (`3428f78`): upstream's own change, as released |
| `AGA-PISTORM-SOURCE.txt` (removed) | +0 -7 |  |  | **FRF:** AGA-PiStorm's note about where its Emu68 came from; removed in the merge (it describes AGA-PiStorm's package, not this tree; `docs/PROVENANCE.md` says the same) |
| `CMakeLists.txt` * | +174 -0 | +191 -66 | +36 -28 | **FRF:** the `FRF_VIRTUAL_AGA` build: the standalone machine, TinyUSB, the virtual CIAs, the Zorro III RAM board<br>**Alice68:** builds Alice68's xHCI driver, Neptune pass-through, splash, network card and status page (`src/alice/`) |
| `build-scripts/README.md` (removed) | +0 -27 |  |  | **FRF:** Emu68's Docker build scripts, removed in the merge (Alice68 builds with `tools/build-alice68-pi4.sh`) |
| `build-scripts/build-aarch64` (removed) | +0 -6 |  |  | **FRF:** as above |
| `build-scripts/build-m68k-amigaos` (removed) | +0 -6 |  |  | **FRF:** as above |
| `build-scripts/build-with-docker` (removed) | +0 -69 |  |  | **FRF:** as above |
| `cmake/verstring.cmake` |  |  | +19 -4 | **Alice68:** the version string names the kernel Alice68 (`ALICE_VERSION`), "based on Emu68" and its version; the `/emu68` device-tree node stays |
| `docs/internals/ControlRegisters.md` |  | +52 -18 |  | **Emu68:** Emu68 26.0 (`3428f78`): upstream's own change, as released |
| `documentation/M68k_opcodes.md` (removed) |  | +0 -32 |  | **Emu68:** Emu68 26.0 (`3428f78`): upstream's own change, as released |
| `documentation/RegisterAllocator.md` (removed) |  | +0 -28 |  | **Emu68:** Emu68 26.0 (`3428f78`): upstream's own change, as released |
| `documentation/overlays.md` |  | +202 -61 |  | **Emu68:** Emu68 26.0 (`3428f78`): upstream's own change, as released |
| `external/CMakeLists.txt` |  | +5 -2 |  | **Emu68:** Emu68 26.0 (`3428f78`): upstream's own change, as released |
| `external/capstone` |  | +1 -1 |  | **Emu68:** Emu68 26.0 (`3428f78`): upstream's own change, as released |
| `include/A64.h` |  | +25 -32 |  | **Emu68:** Emu68 26.0 (`3428f78`): upstream's own change, as released |
| `include/DuffCopy.h` |  | +31 -0 |  | **Emu68:** Emu68 26.0 (`3428f78`): upstream's own change, as released |
| `include/ElfLoader.h` |  | +19 -0 |  | **Emu68:** Emu68 26.0 (`3428f78`): upstream's own change, as released |
| `include/EmuFeatures.h` |  | +9 -0 |  | **Emu68:** Emu68 26.0 (`3428f78`): upstream's own change, as released |
| `include/EmuLogo.h` |  | +35 -0 |  | **Emu68:** Emu68 26.0 (`3428f78`): upstream's own change, as released |
| `include/HunkLoader.h` |  | +17 -0 |  | **Emu68:** Emu68 26.0 (`3428f78`): upstream's own change, as released |
| `include/M68k.h` * |  | +7 -661 |  | **Emu68:** Emu68 26.0 (`3428f78`): upstream's own change, as released |
| `include/PPC.h` |  | +5 -537 |  | **Emu68:** Emu68 26.0 (`3428f78`): upstream's own change, as released |
| `include/RegLock.h` |  | +19 -3 |  | **Emu68:** Emu68 26.0 (`3428f78`): upstream's own change, as released |
| `include/boards.h` |  | +9 -0 |  | **Emu68:** Emu68 26.0 (`3428f78`): upstream's own change, as released |
| `include/cache.h` |  | +9 -0 |  | **Emu68:** Emu68 26.0 (`3428f78`): upstream's own change, as released |
| `include/config.h` |  | +20 -3 |  | **Emu68:** Emu68 26.0 (`3428f78`): upstream's own change, as released |
| `include/devicetree.h` |  | +11 -0 |  | **Emu68:** Emu68 26.0 (`3428f78`): upstream's own change, as released |
| `include/disasm.h` |  | +11 -0 |  | **Emu68:** Emu68 26.0 (`3428f78`): upstream's own change, as released |
| `include/doorbell.h` |  | +21 -12 |  | **Emu68:** Emu68 26.0 (`3428f78`): upstream's own change, as released |
| `include/emu68/FPR.hpp` |  | +12 -3 |  | **Emu68:** Emu68 26.0 (`3428f78`): upstream's own change, as released |
| `include/emu68/GPR.hpp` |  | +9 -0 |  | **Emu68:** Emu68 26.0 (`3428f78`): upstream's own change, as released |
| `include/emu68/LRUCache.hpp` |  | +4 -0 |  | **Emu68:** Emu68 26.0 (`3428f78`): upstream's own change, as released |
| `include/emu68/List.hpp` |  | +4 -0 |  | **Emu68:** Emu68 26.0 (`3428f78`): upstream's own change, as released |
| `include/emu68/ppc/PPCLocalState.hpp` |  | +10 -1 |  | **Emu68:** Emu68 26.0 (`3428f78`): upstream's own change, as released |
| `include/emu68/ppc/PPCTranslatorContext.hpp` |  | +10 -2 |  | **Emu68:** Emu68 26.0 (`3428f78`): upstream's own change, as released |
| `include/emu68/ppc/RegisterNode.hpp` |  | +9 -0 |  | **Emu68:** Emu68 26.0 (`3428f78`): upstream's own change, as released |
| `include/intc.h` |  | +9 -0 |  | **Emu68:** Emu68 26.0 (`3428f78`): upstream's own change, as released |
| `include/lists.h` |  | +4 -0 |  | **Emu68:** Emu68 26.0 (`3428f78`): upstream's own change, as released |
| `include/logo/logo_aga_rgb.h` * | +6270 -8943 |  |  | **FRF:** FRF's boot picture in place of AGA-PiStorm's (generated) |
| `include/md5.h` |  | +8 -0 |  | **Emu68:** Emu68 26.0 (`3428f78`): upstream's own change, as released |
| `include/mmu.h` | +1 -0 | +17 -0 |  | **FRF:** declares `mmu_unmap()` |
| `include/spinlock.h` |  | +28 -4 |  | **Emu68:** Emu68 26.0 (`3428f78`): upstream's own change, as released |
| `include/sponsoring.h` |  | +28 -0 |  | **Emu68:** Emu68 26.0 (`3428f78`): upstream's own change, as released |
| `include/support.h` |  | +8 -165 |  | **Emu68:** Emu68 26.0 (`3428f78`): upstream's own change, as released |
| `include/support_rpi.h` * |  | +1 -3 |  | **Emu68:** Emu68 26.0 (`3428f78`): upstream's own change, as released |
| `include/tlsf.h` |  | +4 -0 |  | **Emu68:** Emu68 26.0 (`3428f78`): upstream's own change, as released |
| `include/version.h.in` |  | +1 -1 |  | **Emu68:** Emu68 26.0 (`3428f78`): upstream's own change, as released |
| `scripts/config_pistorm.txt` |  | +1 -1 |  | **Emu68:** Emu68 26.0 (`3428f78`): upstream's own change, as released |
| `scripts/ldscript-be64.lds` |  | +20 -0 |  | **Emu68:** Emu68 26.0 (`3428f78`): upstream's own change, as released |
| `src/ExecutionLoop.c` * | +9 -2 | +668 -323 |  | **FRF:** standalone: no physical interrupt lines, only the virtual chipset's |
| `src/LRUCache.cpp` |  | +5 -5 |  | **Emu68:** Emu68 26.0 (`3428f78`): upstream's own change, as released |
| `src/M68k_LINE0.c` |  | +15 -2 |  | **Emu68:** Emu68 26.0 (`3428f78`): upstream's own change, as released |
| `src/M68k_LINE4.c` * | +24 -0 | +209 -38 |  | **FRF:** the 68k RESET instruction resets the virtual machine (and re-runs autoconfig) instead of pulsing the PiStorm's reset line |
| `src/M68k_LINE5.c` |  | +7 -4 |  | **Emu68:** Emu68 26.0 (`3428f78`): upstream's own change, as released |
| `src/M68k_LINE6.c` |  | +8 -2 |  | **Emu68:** Emu68 26.0 (`3428f78`): upstream's own change, as released |
| `src/M68k_LINE8.c` |  | +2 -7 |  | **Emu68:** Emu68 26.0 (`3428f78`): upstream's own change, as released |
| `src/M68k_LINE9.c` |  | +3 -2 |  | **Emu68:** Emu68 26.0 (`3428f78`): upstream's own change, as released |
| `src/M68k_LINEB.c` |  | +2 -2 |  | **Emu68:** Emu68 26.0 (`3428f78`): upstream's own change, as released |
| `src/M68k_LINEC.c` |  | +2 -2 |  | **Emu68:** Emu68 26.0 (`3428f78`): upstream's own change, as released |
| `src/M68k_LINED.c` |  | +2 -2 |  | **Emu68:** Emu68 26.0 (`3428f78`): upstream's own change, as released |
| `src/M68k_LINEE.c` |  | +27 -26 |  | **Emu68:** Emu68 26.0 (`3428f78`): upstream's own change, as released |
| `src/M68k_LINEF.c` |  | +212 -399 |  | **Emu68:** private LINE-F opcodes for data-cache maintenance over an address range (Emu68 `582253e`, Lukasz Winczura, from Emu68's `1_1_wip`), which rondoval's `-rangeops` drivers use |
| `src/M68k_MOVE.c` |  | +6 -0 |  | **Emu68:** Emu68 26.0 (`3428f78`): upstream's own change, as released |
| `src/M68k_MULDIV.c` * |  | +35 -12 |  | **Emu68:** Emu68 26.0 (`3428f78`): upstream's own change, as released |
| `src/M68k_SR.c` |  | +5 -0 |  | **Emu68:** as above: the supervisor check for those opcodes |
| `src/M68k_Translator.c` * |  | +430 -258 |  | **Emu68:** Emu68 26.0 (`3428f78`): upstream's own change, as released |
| `src/PPC_Arithmetic.cpp` |  | +150 -94 |  | **Emu68:** Emu68 26.0 (`3428f78`): upstream's own change, as released |
| `src/PPC_ExecutionLoop.cpp` |  | +208 -104 |  | **Emu68:** Emu68 26.0 (`3428f78`): upstream's own change, as released |
| `src/PPC_FPU.cpp` |  | +535 -79 |  | **Emu68:** Emu68 26.0 (`3428f78`): upstream's own change, as released |
| `src/PPC_LoadStore.cpp` |  | +667 -68 |  | **Emu68:** Emu68 26.0 (`3428f78`): upstream's own change, as released |
| `src/PPC_SystemInstructions.cpp` |  | +266 -50 |  | **Emu68:** Emu68 26.0 (`3428f78`): upstream's own change, as released |
| `src/PPC_Translator.cpp` |  | +250 -91 |  | **Emu68:** Emu68 26.0 (`3428f78`): upstream's own change, as released |
| `src/PPC_TranslatorContext.cpp` |  | +139 -4 |  | **Emu68:** Emu68 26.0 (`3428f78`): upstream's own change, as released |
| `src/aarch64/intc.c` |  | +17 -4 |  | **Emu68:** Emu68 26.0 (`3428f78`): upstream's own change, as released |
| `src/aarch64/mmu.c` * | +25 -0 | +604 -388 | +32 -0 | **FRF:** mapping for the standalone machine<br>**Alice68:** the Pi 4: a 2 MB DMA pool below 1 GB for the xHCI driver (hidden from AmigaOS), and the Zorro III RAM board dropped where the Pi already has RAM at $40000000 |
| `src/aarch64/start.c` * | +188 -12 | +677 -841 | +96 -7 | **FRF:** starts the standalone machine: virtual CIAs, USB on CPU1, the ROM and ADF boot (reapplied by hand on Emu68 26.0's `start.c`; the machine-mode settings at the end of `aga_parse_cmdline` use 26.0's `globals`)<br>**Emu68:** the `/emu68` `dcache-range-ops` property for the range opcodes (placed by hand)<br>**Alice68:** starts Alice68's work on CPU1 (USB, the network card) and the splash, and stops the splash when AmigaOS draws |
| `src/aarch64/vectors.c` * | +702 -1 | +252 -325 | +33 -81 | **FRF:** the virtual CIA-A and CIA-B, the standalone machine's view of the custom chips' control registers<br>**Alice68:** which chipset control words a running machine may send (the PiStorm-only ones refused); each CIA's interrupt line kept for the chipset, so a cleared PORTS request is set again while the line is held; on Emu68 26.0 the ROM-overlay switch moves `JIT_EPOCH` with `JIT_EPOCH_NEXT_UNITS`, which also drops the chained exits between units |
| `src/boards/68040.library.h` |  | +182 -182 |  | **Emu68:** 68040.library 2.0, which uses the range opcodes (generated binary, from Emu68) |
| `src/boards/brcm-emmc.device.h` |  | +2027 -2023 |  | **Emu68:** Emu68 26.0 (`3428f78`): upstream's own change, as released |
| `src/boards/brcm-sdhc.device.h` |  | +2172 -2172 |  | **Emu68:** Emu68 26.0 (`3428f78`): upstream's own change, as released |
| `src/boards/devicetree.resource.h` |  | +197 -197 |  | **Emu68:** Emu68 26.0 (`3428f78`): upstream's own change, as released |
| `src/boards/emu68rom.c` |  | +34 -5 | +45 -1 | **Alice68:** puts `alice68hdf.device` (hardfiles, SD-card folders) on Emu68's ROM board, beside Emu68's own drivers; maps the kernel's read-only status page (`src/alice/alice_status.[ch]`) into the board and names it in the 68k's device tree as `/alice68` `status` |
| `src/boards/emu68rom.h` |  | +68 -68 |  | **Emu68:** Emu68 26.0 (`3428f78`): upstream's own change, as released |
| `src/boards/gic400.library.h` |  | +438 -695 |  | **Emu68:** Emu68 26.0 (`3428f78`): upstream's own change, as released |
| `src/boards/mailbox.resource.h` |  | +322 -277 |  | **Emu68:** Emu68 26.0 (`3428f78`): upstream's own change, as released |
| `src/boards/powerpc.library.h` |  | +1011 -311 |  | **Emu68:** Emu68 26.0 (`3428f78`): upstream's own change, as released |
| `src/boards/unicam.resource.h` |  | +1320 -978 |  | **Emu68:** Emu68 26.0 (`3428f78`): upstream's own change, as released |
| `src/boards/z2ram.c` |  | +1 -2 |  | **Emu68:** Emu68 26.0 (`3428f78`): upstream's own change, as released |
| `src/devicetree.c` |  | +54 -0 |  | **Emu68:** Emu68 26.0 (`3428f78`): upstream's own change, as released |
| `src/disasm.c` |  | +26 -3 |  | **Emu68:** Emu68 26.0 (`3428f78`): upstream's own change, as released |
| `src/math/libm.h` |  | +2 -2 |  | **Emu68:** Emu68 26.0 (`3428f78`): upstream's own change, as released |
| `src/math/log2.c` |  | +1 -0 |  | **Emu68:** Emu68 26.0 (`3428f78`): upstream's own change, as released |
| `src/md5.c` |  | +63 -54 |  | **Emu68:** Emu68 26.0 (`3428f78`): upstream's own change, as released |
| `src/overlays/diagnostic.dts` | +2 -0 | +3 -3 |  | **FRF:** a `hud` option for FRF's on-screen display |
| `src/overlays/emu68.dts` | +13 -0 | +18 -10 |  | **FRF:** joystick button mapping options |
| `src/overlays/unicam.dts` |  | +3 -1 |  | **Emu68:** Emu68 26.0 (`3428f78`): upstream's own change, as released |
| `src/pine64/start_pbpro.c` |  | +0 -3 |  | **Emu68:** Emu68 26.0 (`3428f78`): upstream's own change, as released |
| `src/pine64/support_pbpro.c` |  | +5 -0 |  | **Emu68:** Emu68 26.0 (`3428f78`): upstream's own change, as released |
| `src/pistorm/cpld.c` |  | +4 -2 |  | **Emu68:** Emu68 26.0 (`3428f78`): upstream's own change, as released |
| `src/pistorm/efinix_firmware_ps32.h` |  | +26790 -3688 |  | **Emu68:** Emu68 26.0 (`3428f78`): upstream's own change, as released |
| `src/pistorm/ps_classic_protocol.c` * |  | +73 -26 | +24 -0 | **Alice68:** no PiStorm on the header: the serial log goes out on GPIO 14 (header pin 8) |
| `src/pistorm/ps_protocol.c` * |  | +80 -3 |  | **Emu68:** Emu68 26.0 (`3428f78`): upstream's own change, as released |
| `src/ppc/CMakeLists.txt` (removed) |  | +0 -70 |  | **Emu68:** Emu68 26.0 (`3428f78`): upstream's own change, as released |
| `src/ppc/attic/constants.h` (removed) |  | +0 -715 |  | **Emu68:** Emu68 26.0 (`3428f78`): upstream's own change, as released |
| `src/ppc/attic/old_init.c` (removed) |  | +0 -98 |  | **Emu68:** Emu68 26.0 (`3428f78`): upstream's own change, as released |
| `src/ppc/attic/powerpc_lib.i` (removed) |  | +0 -142 |  | **Emu68:** Emu68 26.0 (`3428f78`): upstream's own change, as released |
| `src/ppc/attic/supportppc.c` (removed) |  | +0 -1200 |  | **Emu68:** Emu68 26.0 (`3428f78`): upstream's own change, as released |
| `src/ppc/config.h` (removed) |  | +0 -9 |  | **Emu68:** Emu68 26.0 (`3428f78`): upstream's own change, as released |
| `src/ppc/doc/exception.md` (removed) |  | +0 -16 |  | **Emu68:** Emu68 26.0 (`3428f78`): upstream's own change, as released |
| `src/ppc/doorbell.h` (removed) |  | +0 -40 |  | **Emu68:** Emu68 26.0 (`3428f78`): upstream's own change, as released |
| `src/ppc/include/devices/timer.h` (removed) |  | +0 -11 |  | **Emu68:** Emu68 26.0 (`3428f78`): upstream's own change, as released |
| `src/ppc/include/exec/libraries.h` (removed) |  | +0 -50 |  | **Emu68:** Emu68 26.0 (`3428f78`): upstream's own change, as released |
| `src/ppc/include/exec/lists.h` (removed) |  | +0 -217 |  | **Emu68:** Emu68 26.0 (`3428f78`): upstream's own change, as released |
| `src/ppc/include/exec/nodes.h` (removed) |  | +0 -89 |  | **Emu68:** Emu68 26.0 (`3428f78`): upstream's own change, as released |
| `src/ppc/include/exec/ports.h` (removed) |  | +0 -53 |  | **Emu68:** Emu68 26.0 (`3428f78`): upstream's own change, as released |
| `src/ppc/include/exec/semaphores.h` (removed) |  | +0 -57 |  | **Emu68:** Emu68 26.0 (`3428f78`): upstream's own change, as released |
| `src/ppc/include/exec/tasks.h` (removed) |  | +0 -225 |  | **Emu68:** Emu68 26.0 (`3428f78`): upstream's own change, as released |
| `src/ppc/include/exec/types.h` (removed) |  | +0 -25 |  | **Emu68:** Emu68 26.0 (`3428f78`): upstream's own change, as released |
| `src/ppc/include/powerpc/memoryPPC.h` (removed) |  | +0 -34 |  | **Emu68:** Emu68 26.0 (`3428f78`): upstream's own change, as released |
| `src/ppc/include/powerpc/portsPPC.h` (removed) |  | +0 -34 |  | **Emu68:** Emu68 26.0 (`3428f78`): upstream's own change, as released |
| `src/ppc/include/powerpc/powerpc.h` (removed) |  | +0 -293 |  | **Emu68:** Emu68 26.0 (`3428f78`): upstream's own change, as released |
| `src/ppc/include/powerpc/powerpc_protos.h` (removed) |  | +0 -160 |  | **Emu68:** Emu68 26.0 (`3428f78`): upstream's own change, as released |
| `src/ppc/include/powerpc/semaphoresPPC.h` (removed) |  | +0 -31 |  | **Emu68:** Emu68 26.0 (`3428f78`): upstream's own change, as released |
| `src/ppc/include/powerpc/tasksPPC.h` (removed) |  | +0 -144 |  | **Emu68:** Emu68 26.0 (`3428f78`): upstream's own change, as released |
| `src/ppc/include/powerpc/warpup_macros.h` (removed) |  | +0 -130 |  | **Emu68:** Emu68 26.0 (`3428f78`): upstream's own change, as released |
| `src/ppc/include/utility/tagitem.h` (removed) |  | +0 -126 |  | **Emu68:** Emu68 26.0 (`3428f78`): upstream's own change, as released |
| `src/ppc/init.c` (removed) |  | +0 -722 |  | **Emu68:** Emu68 26.0 (`3428f78`): upstream's own change, as released |
| `src/ppc/kernel.c` (removed) |  | +0 -1715 |  | **Emu68:** Emu68 26.0 (`3428f78`): upstream's own change, as released |
| `src/ppc/kernel.h` (removed) |  | +0 -11 |  | **Emu68:** Emu68 26.0 (`3428f78`): upstream's own change, as released |
| `src/ppc/ldscript-ppc.lds` (removed) |  | +0 -37 |  | **Emu68:** Emu68 26.0 (`3428f78`): upstream's own change, as released |
| `src/ppc/libfunc.h` (removed) |  | +0 -37 |  | **Emu68:** Emu68 26.0 (`3428f78`): upstream's own change, as released |
| `src/ppc/libfunc/addheadppc.c` (removed) |  | +0 -21 |  | **Emu68:** Emu68 26.0 (`3428f78`): upstream's own change, as released |
| `src/ppc/libfunc/addtailppc.c` (removed) |  | +0 -21 |  | **Emu68:** Emu68 26.0 (`3428f78`): upstream's own change, as released |
| `src/ppc/libfunc/addtimeppc.c` (removed) |  | +0 -21 |  | **Emu68:** Emu68 26.0 (`3428f78`): upstream's own change, as released |
| `src/ppc/libfunc/causeinterrupt.c` (removed) |  | +0 -17 |  | **Emu68:** Emu68 26.0 (`3428f78`): upstream's own change, as released |
| `src/ppc/libfunc/changemmu.c` (removed) |  | +0 -15 |  | **Emu68:** Emu68 26.0 (`3428f78`): upstream's own change, as released |
| `src/ppc/libfunc/cmptimeppc.c` (removed) |  | +0 -25 |  | **Emu68:** Emu68 26.0 (`3428f78`): upstream's own change, as released |
| `src/ppc/libfunc/copymemppc.c` (removed) |  | +0 -65 |  | **Emu68:** Emu68 26.0 (`3428f78`): upstream's own change, as released |
| `src/ppc/libfunc/enqueueppc.c` (removed) |  | +0 -34 |  | **Emu68:** Emu68 26.0 (`3428f78`): upstream's own change, as released |
| `src/ppc/libfunc/findnameppc.c` (removed) |  | +0 -29 |  | **Emu68:** Emu68 26.0 (`3428f78`): upstream's own change, as released |
| `src/ppc/libfunc/findtagitemppc.c` (removed) |  | +0 -26 |  | **Emu68:** Emu68 26.0 (`3428f78`): upstream's own change, as released |
| `src/ppc/libfunc/gethalinfo.c` (removed) |  | +0 -32 |  | **Emu68:** Emu68 26.0 (`3428f78`): upstream's own change, as released |
| `src/ppc/libfunc/getinfo.c` (removed) |  | +0 -59 |  | **Emu68:** Emu68 26.0 (`3428f78`): upstream's own change, as released |
| `src/ppc/libfunc/gettagdatappc.c` (removed) |  | +0 -16 |  | **Emu68:** Emu68 26.0 (`3428f78`): upstream's own change, as released |
| `src/ppc/libfunc/insertppc.c` (removed) |  | +0 -30 |  | **Emu68:** Emu68 26.0 (`3428f78`): upstream's own change, as released |
| `src/ppc/libfunc/newlistppc.c` (removed) |  | +0 -20 |  | **Emu68:** Emu68 26.0 (`3428f78`): upstream's own change, as released |
| `src/ppc/libfunc/nexttagitemppc.c` (removed) |  | +0 -43 |  | **Emu68:** Emu68 26.0 (`3428f78`): upstream's own change, as released |
| `src/ppc/libfunc/remheadppc.c` (removed) |  | +0 -27 |  | **Emu68:** Emu68 26.0 (`3428f78`): upstream's own change, as released |
| `src/ppc/libfunc/removeppc.c` (removed) |  | +0 -17 |  | **Emu68:** Emu68 26.0 (`3428f78`): upstream's own change, as released |
| `src/ppc/libfunc/remtailppc.c` (removed) |  | +0 -27 |  | **Emu68:** Emu68 26.0 (`3428f78`): upstream's own change, as released |
| `src/ppc/libfunc/sprintf.c` (removed) |  | +0 -15 |  | **Emu68:** Emu68 26.0 (`3428f78`): upstream's own change, as released |
| `src/ppc/libfunc/subtimeppc.c` (removed) |  | +0 -22 |  | **Emu68:** Emu68 26.0 (`3428f78`): upstream's own change, as released |
| `src/ppc/libfunc/super.c` (removed) |  | +0 -24 |  | **Emu68:** Emu68 26.0 (`3428f78`): upstream's own change, as released |
| `src/ppc/libfunc/todo.md` (removed) |  | +0 -101 |  | **Emu68:** Emu68 26.0 (`3428f78`): upstream's own change, as released |
| `src/ppc/libfunc/user.c` (removed) |  | +0 -21 |  | **Emu68:** Emu68 26.0 (`3428f78`): upstream's own change, as released |
| `src/ppc/libstructs.h` (removed) |  | +0 -374 |  | **Emu68:** Emu68 26.0 (`3428f78`): upstream's own change, as released |
| `src/ppc/patcher.c` (removed) |  | +0 -148 |  | **Emu68:** Emu68 26.0 (`3428f78`): upstream's own change, as released |
| `src/ppc/powerpc.h` (removed) |  | +0 -89 |  | **Emu68:** Emu68 26.0 (`3428f78`): upstream's own change, as released |
| `src/ppc/spinlock.h` (removed) |  | +0 -27 |  | **Emu68:** Emu68 26.0 (`3428f78`): upstream's own change, as released |
| `src/ppc/support.c` (removed) |  | +0 -459 |  | **Emu68:** Emu68 26.0 (`3428f78`): upstream's own change, as released |
| `src/ppc/support.h` (removed) |  | +0 -87 |  | **Emu68:** Emu68 26.0 (`3428f78`): upstream's own change, as released |
| `src/ppc/version.h.in` (removed) |  | +0 -6 |  | **Emu68:** Emu68 26.0 (`3428f78`): upstream's own change, as released |
| `src/raspi/start_rpi64.c` * | +684 -4 | +298 -141 | +556 -84 | **FRF:** the standalone start: no PiStorm probe, the virtual machine set up<br>**Alice68:** the Pi 4 boot: the splash (status strip, log panels, animation; "based on Emu68" from the version string), the boot log, starting the xHCI driver and the network card |
| `src/raspi/support_rpi.c` * | +22 -0 | +41 -15 | +9 -0 | **FRF:** the boot log on screen<br>**Alice68:** every kernel log line also into the USB card's log ring (for `Alice68-USBLog` and `Alice68-Monitor`) |
| `src/support.c` |  | +360 -6 |  | **Emu68:** Emu68 26.0 (`3428f78`): upstream's own change, as released |
| `src/tlsf.c` |  | +157 -86 |  | **Emu68:** Emu68 26.0 (`3428f78`): upstream's own change, as released |
| `src/virt/start_virt.c` |  | +0 -3 |  | **Emu68:** Emu68 26.0 (`3428f78`): upstream's own change, as released |
| `src/virt/support_virt.c` |  | +5 -0 |  | **Emu68:** Emu68 26.0 (`3428f78`): upstream's own change, as released |
| `toolchains/aarch64-linux-gnu.cmake` |  | +2 -2 |  | **Emu68:** Emu68 26.0 (`3428f78`): upstream's own change, as released |
| `toolchains/ppc-linux-gnu.cmake` |  | +2 -2 |  | **Emu68:** Emu68 26.0 (`3428f78`): upstream's own change, as released |

## 3. New files

| Files | How many | Lines | Whose | What |
|---|---|---|---|---|
| `include/logo/logo_alice.h` | 1 | 2454 | Alice68 | Alice68's emblem (generated by `tools/mklogo_alice.py`) |
| `src/alice/` | 13 | 7300 | Alice68 | Alice68's network card: WiFi (SDIO host, chip bring-up, FullMAC protocol) and Gigabit Ethernet (GENET) |
| `src/boards/alice68hdf.device.h` | 1 | 100145 | Alice68 | `alice68hdf.device`, built from `amiga/hdf/` and embedded in the ROM board (generated) |
| `src/frf_usb/xhci/` | 7 | 2367 | Alice68 | Alice68's xHCI (VL805) driver for the Pi 4's USB-A ports, the Neptune pass-through (the USB card) and the virtual eject |
| `src/raspi/alice_opts*` | 2 | 245 | Alice68 | Alice68's cmdline.txt options, shared by the setup screen and Alice68-Card |
| `src/raspi/alice_setup*` | 2 | 596 | Alice68 | Alice68's setup screen (Del or F2 before AmigaOS starts) |
| `src/raspi/alice_splash*` | 2 | 772 | Alice68 | Alice68's boot splash |
| `(Emu68 26.0)*` | 69 | 23435 | Emu68 (26.0 and `1_1_wip`) | new in Emu68 26.0 (`3428f78`), as released |
| `scripts/` | 9 | 195 | FRF (EMU68AGA Bare Metal) | FRF's build and test scripts, and its joystick map |
| `src/boards/frf_z3ram.c` | 1 | 87 | FRF (EMU68AGA Bare Metal) | FRF's Zorro III RAM board |
| `src/frf_net/` | 6 | 472 | FRF (EMU68AGA Bare Metal) | FRF's network bridge board and SDIO probe (built only with `FRF_NET_Z2_BRIDGE` / `FRF_WIFI_SD1_ENUM`, both off in Alice68) |
| `src/frf_usb/` | 7 | 276 | FRF (EMU68AGA Bare Metal) | FRF's USB board and joystick mapping |
| `src/frf_usb/native/` | 9 | 1271 | FRF (EMU68AGA Bare Metal) | FRF's USB keyboard handling and native DWC2 code |
| `src/frf_usb/tinyusb/` | 12 | 2565 | FRF (EMU68AGA Bare Metal) | FRF's TinyUSB glue: keyboards, mice, pads, USB mass storage |
| `src/frf_wifi/` | 2 | 162 | FRF (EMU68AGA Bare Metal) | FRF's WiFi probes (not built in Alice68) |
| `tests/` | 25 | 1992 | FRF (EMU68AGA Bare Metal) | FRF's tests |
| `third_party/tinyusb/` | 196 | 96893 | FRF (EMU68AGA Bare Metal) | TinyUSB, the USB host stack FRF uses on the Pi's USB-C port (MIT) |

## Keeping it so

- New Emu68 and AGA-PiStorm releases come in on the `upstream` branch (Emu68 plus AGA-PiStorm's patch, nothing of Alice68's) and are merged into `next`; CLAUDE.md's "Bring everything up to date" says how.
- New work goes in files of its own (`src/alice/`, `src/frf_usb/xhci/`, `src/raspi/alice_splash.c`), so Emu68's own files change as little as possible and merges stay small.
- After a merge, run `python3 tools/emu68-changes.py` and commit this page: it stops if a changed file has no note.
