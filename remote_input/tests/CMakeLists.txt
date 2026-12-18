# SPDX-License-Identifier: GPL-3.0-or-later
# Tests of the remote input for the PC. Luma3DS itself doesn't need them.
#   cmake -S remote_input/tests -B /tmp/tests && cmake --build /tmp/tests && ctest --test-dir /tmp/tests --output-on-failure
cmake_minimum_required(VERSION 3.20)
project(remote_input_tests LANGUAGES C CXX)
find_package(Python3 REQUIRED COMPONENTS Interpreter)
enable_testing()

get_filename_component(ROOT "${CMAKE_CURRENT_SOURCE_DIR}/.." ABSOLUTE)
get_filename_component(ARM9 "${ROOT}/../arm9/source" ABSOLUTE)
set(INC "${CMAKE_CURRENT_BINARY_DIR}")
set(WIFI ar6k_boot ar6k_htc ar6k_wmi input_redirection net wifi wpa wpa_crypto)
list(TRANSFORM WIFI PREPEND "${ROOT}/source/wifi/")
list(TRANSFORM WIFI APPEND ".c")

function(add_test_program name)
	add_executable(${name} ${ARGN})
	set_target_properties(${name} PROPERTIES C_STANDARD 11 C_EXTENSIONS ON)
	target_include_directories(${name} PRIVATE "${INC}")
	# The same for all build types: The checks use assert() and the sanitizers need symbols for line numbers.
	target_compile_options(${name} PRIVATE -g -O1 -UNDEBUG -w)
	target_compile_definitions(${name} PRIVATE IO_MAP=0x400000000000ull) # See pc.h
	if(APPLE)
		target_compile_definitions(${name} PRIVATE _XOPEN_SOURCE=700 _DARWIN_C_SOURCE) # For ucontext.h
	endif()
endfunction()

function(sanitize name)
	target_compile_options(${name} PRIVATE ${ARGN} -fno-sanitize=alignment)
	target_link_options(${name} PRIVATE ${ARGN})
endfunction()

function(extract output input)
	add_custom_command(OUTPUT "${INC}/${output}"
		COMMAND Python3::Interpreter "${CMAKE_CURRENT_SOURCE_DIR}/extract.py" "${input}" "${INC}/${output}" ${ARGN}
		DEPENDS "${input}" "${CMAKE_CURRENT_SOURCE_DIR}/extract.py"
		VERBATIM
	)
endfunction()

# The Wi-Fi code against a simulated chip and router.
extract(ar6k_sdio.c "${ROOT}/source/wifi/ar6k_sdio.c" --all --replace 0x04004C04 "(IO_MAP + 0x04004C04)"
	--replace "(g_ioBase + " "(IO_MAP + g_ioBase + ")
list(APPEND WIFI "${INC}/ar6k_sdio.c")
if(APPLE)
	# net.c puts a variable into the section .data, which has another name there. It only matters for the console.
	set_source_files_properties("${ROOT}/source/wifi/net.c" PROPERTIES COMPILE_OPTIONS "-Dsection(x)=unused")
endif()
add_test_program(sim sim.c ${WIFI} "${ROOT}/source/wifi/game_net.c")
target_compile_definitions(sim PRIVATE GAME_NET_DEBUG_REPORTS=1)
add_test_program(sim_arm11 sim.c ${WIFI})
target_compile_definitions(sim_arm11 PRIVATE __ARM11__)
add_dependencies(sim_arm11 sim) # Both use the same extracted file.

# When it connects again and what it does without settings.
extract(arm7_main.inc "${ROOT}/source/arm7/main.c" --all --replace 0x04000006 "(IO_MAP + 0x04000006)")
add_test_program(arm7_test arm7_test.c "${INC}/arm7_main.inc")
add_test_program(arm11_test arm11_test.c)
target_compile_definitions(arm11_test PRIVATE __ARM11__)

# HOME, POWER and the in-game menu of nds-bootstrap in DSi mode.
set(HOST_C "${ROOT}/source/arm7/host.c")
extract(host.inc "${HOST_C}" --defines "(?!REG_)[A-Z_]+ *(\\(|BIT\\()")
extract(host2.inc "${HOST_C}" "static void callCore" "static void checkHomePower" "static void openMenu" "static void lostConnection"
	"static void updateMenuStatus" "static void giveUp" "static void connect" "static uint32_t menuFrame")
add_test_program(host_test host_test.c "${INC}/host.inc" "${INC}/host2.inc")

# Nintendo WFC of DS games next to remote input.
add_test_program(game_wm_test game_wm_test.c "${ROOT}/source/wifi/game_net.c")
# Its lookups in the real code of games, with DS_ARM7_DIR (see below).
add_test_program(game_wm_games_test game_wm_games_test.c "${ROOT}/source/wifi/game_net.c")

# The networks of System Settings as the game's WFC connections. With -DDS_ARM7_DIR=<folder of game.arm7 files> it also
# looks for the functions in the games' code (from ndstool -x game.nds -7 game.arm7, never part of the repository).
# Files are named by game: D_, P_, PL_, HG_, SS_ (Pokémon Gen 4) and MK_ (Mario Kart DS) must be found.
set(DS_ARM7_DIR "" CACHE PATH "ARM7 binaries of games for game_nvram_test and game_wm_games_test")
add_test_program(game_nvram_test game_nvram_test.c)

# How DS games are changed.
extract(launcher.inc "${ROOT}/source/arm7/launcher.c" --defines "(VENEER|LDR_|BX_)" --replace 0x02E00000 "(IO_MAP + 0x02E00000)"
	"static u32* findVblank"
	"static bool isWram" "static u32* findVblankTitle" "static u32 patchKeysTitle" "static u32* findResetTitle"
	"static bool patchKeysArm" "static bool patchKeysThumb" "static u32 patchKeys" "static bool usesSdk5"
	"static void writeMirrorCheck" "static u32* patchMirrorCheck")
add_test_program(launcher_test launcher_test.c "${INC}/launcher.inc")

foreach(name sim sim_arm11 arm7_test arm11_test host_test launcher_test game_wm_test game_wm_games_test game_nvram_test)
	target_include_directories(${name} PRIVATE "${ROOT}/include" "${ROOT}/source")
endforeach()
foreach(name sim sim_arm11 host_test game_wm_test game_wm_games_test game_nvram_test)
	sanitize(${name} -fsanitize=address,undefined)
endforeach()
sanitize(arm7_test -fsanitize=undefined)

# The Arm9 part of Luma: Reading the firmware from a made up system module and the networks from a simulated flash chip.
# The original lzss_decompress() only works with addresses of 32 bits.
extract(lzss.inc "${ARM9}/firm.c" --replace "-(v1 >> 24)" "-(int)(v1 >> 24)" --replace "-(v1 & 0xFFFFFF)" "-(int)(v1 & 0xFFFFFF)"
	"int lzss_decompress")
add_test_program(firmware_test firmware_test.c "${INC}/lzss.inc")
extract(settings.inc "${ARM9}/wifi_settings.c" --defines "(?!REG_)[A-Z_0-9]+ " --replace REG_CFG11_SPI regCfg
	--replace REG_NSPI_CNT regCnt --replace REG_NSPI_CS regCs --replace REG_NSPI_BLKLEN regBlklen --replace REG_NSPI_FIFO regFifo
	--replace REG_NSPI_STAT regStat "static bool waitTransfer" "static bool waitFifo" "static bool readFlash" "static u16 crc16"
	"static u16 get16" "u32 readWifiNetworks" "void setWantedIp")
add_test_program(settings_test settings_test.cpp "${INC}/settings.inc")
foreach(name firmware_test settings_test)
	target_compile_options(${name} PRIVATE -iquote "${ARM9}") # Not -I, it has a strings.h
	sanitize(${name} -fsanitize=address,undefined)
endforeach()

add_test(NAME wifi_arm7 COMMAND sim)
add_test(NAME wifi_arm7_reuse_firmware COMMAND sim reuse)
add_test(NAME wifi_arm7_damaged_firmware COMMAND sim damaged)
add_test(NAME wifi_arm7_reuse_firmware_ds_mode COMMAND sim reuse_ds)
add_test(NAME wifi_arm7_damaged_firmware_ds_mode COMMAND sim damaged_ds)
add_test(NAME wifi_arm7_game_frames COMMAND sim game)
add_test(NAME wifi_arm11 COMMAND sim_arm11)
add_test(NAME reconnect_arm7 COMMAND arm7_test)
add_test(NAME reconnect_arm7_no_networks COMMAND arm7_test config)
add_test(NAME reconnect_arm11 COMMAND arm11_test)
add_test(NAME reconnect_arm11_no_networks COMMAND arm11_test config)
add_test(NAME reconnect_arm11_no_firmware COMMAND arm11_test fw)
add_test(NAME menu COMMAND host_test)
add_test(NAME launcher COMMAND launcher_test)
add_test(NAME game_wfc COMMAND game_wm_test)
if(DS_ARM7_DIR)
	add_test(NAME game_nvram COMMAND game_nvram_test "${DS_ARM7_DIR}")
	add_test(NAME game_wfc_games COMMAND game_wm_games_test "${DS_ARM7_DIR}")
else()
	add_test(NAME game_nvram COMMAND game_nvram_test)
	add_test(NAME game_wfc_games COMMAND game_wm_games_test)
endif()
add_test(NAME firmware COMMAND firmware_test)
add_test(NAME settings COMMAND settings_test)
# The finished program.
add_test(NAME header COMMAND Python3::Interpreter "${CMAKE_CURRENT_SOURCE_DIR}/header_test.py"
	"${ROOT}/bin/twl_remote_input.bin" "${ROOT}/include")
set_property(TEST header PROPERTY SKIP_RETURN_CODE 77)

get_property(names DIRECTORY PROPERTY TESTS)
set_property(TEST ${names} PROPERTY TIMEOUT 60)
