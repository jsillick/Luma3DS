# SPDX-License-Identifier: GPL-3.0-or-later
# Tests of the Wi-Fi core for DS games on the PC. Luma3DS itself doesn't need them.
#   cmake -S ds_wifi/tests -B /tmp/tests && cmake --build /tmp/tests && ctest --test-dir /tmp/tests --output-on-failure
cmake_minimum_required(VERSION 3.20)
project(ds_wifi_tests LANGUAGES C)
find_package(Python3 REQUIRED COMPONENTS Interpreter)
enable_testing()

get_filename_component(ROOT "${CMAKE_CURRENT_SOURCE_DIR}/.." ABSOLUTE)
set(INC "${CMAKE_CURRENT_BINARY_DIR}")
set(WIFI ar6k_boot ar6k_htc ar6k_wmi net wifi wpa wpa_crypto)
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
extract(ar6k_sdio.c "${ROOT}/source/wifi/ar6k_sdio.c" --all --replace 0x04004C04 "(IO_MAP + 0x04004C04)")
list(APPEND WIFI "${INC}/ar6k_sdio.c")
add_test_program(sim sim.c ${WIFI} "${ROOT}/source/wifi/game_net.c")
target_compile_definitions(sim PRIVATE GAME_NET_DEBUG_REPORTS=1)

# When it connects again and what it does without settings.
extract(arm7_main.inc "${ROOT}/source/arm7/main.c" --all --replace 0x04000006 "(IO_MAP + 0x04000006)")
add_test_program(arm7_test arm7_test.c "${INC}/arm7_main.inc")

# When host.c connects, gives up and goes back to waiting for the game.
set(HOST_C "${ROOT}/source/arm7/host.c")
extract(host.inc "${HOST_C}" --defines "(?!REG_)[A-Z_]+ *(\\(|BIT\\()")
extract(host2.inc "${HOST_C}" "static void callCore" "static void lostConnection" "static void giveUp" "static void connect")
add_test_program(host_test host_test.c "${INC}/host.inc" "${INC}/host2.inc")

# Nintendo WFC of DS games over our connection.
add_test_program(game_wm_test game_wm_test.c "${ROOT}/source/wifi/game_net.c")
# Its lookups in the real code of games, with DS_ARM7_DIR (see below).
add_test_program(game_wm_games_test game_wm_games_test.c "${ROOT}/source/wifi/game_net.c")

# The networks of System Settings as the game's WFC connections. With -DDS_ARM7_DIR=<folder of game.arm7 files> it also
# looks for the functions in the games' code (from ndstool -x game.nds -7 game.arm7, never part of the repository).
# Files are named by game: D_, P_, PL_, HG_, SS_ (Pokémon Gen 4) must be found.
set(DS_ARM7_DIR "" CACHE PATH "ARM7 binaries of games for game_nvram_test and game_wm_games_test")
add_test_program(game_nvram_test game_nvram_test.c)

# How DS games are changed.
extract(launcher.inc "${ROOT}/source/arm7/launcher.c" --defines "(VENEER|LDR_|BX_)" --replace 0x02E00000 "(IO_MAP + 0x02E00000)"
	"static u32* findVblank"
	"static bool patchKeysArm" "static bool patchKeysThumb" "static u32 patchKeys" "static bool usesSdk5"
	"static void writeMirrorCheck" "static u32* patchMirrorCheck")
add_test_program(launcher_test launcher_test.c "${INC}/launcher.inc")

foreach(name sim arm7_test host_test launcher_test game_wm_test game_wm_games_test game_nvram_test)
	target_include_directories(${name} PRIVATE "${ROOT}/include" "${ROOT}/source")
endforeach()
foreach(name sim host_test game_wm_test game_wm_games_test game_nvram_test)
	sanitize(${name} -fsanitize=address,undefined)
endforeach()
sanitize(arm7_test -fsanitize=undefined)

add_test(NAME wifi_arm7 COMMAND sim)
add_test(NAME wifi_arm7_reuse_firmware COMMAND sim reuse)
add_test(NAME wifi_arm7_damaged_firmware COMMAND sim damaged)
add_test(NAME wifi_arm7_reuse_firmware_ds_mode COMMAND sim reuse_ds)
add_test(NAME wifi_arm7_damaged_firmware_ds_mode COMMAND sim damaged_ds)
add_test(NAME wifi_arm7_game_frames COMMAND sim game)
add_test(NAME reconnect_arm7 COMMAND arm7_test)
add_test(NAME reconnect_arm7_no_networks COMMAND arm7_test config)
add_test(NAME host COMMAND host_test)
add_test(NAME launcher COMMAND launcher_test)
add_test(NAME game_wfc COMMAND game_wm_test)
if(DS_ARM7_DIR)
	add_test(NAME game_nvram COMMAND game_nvram_test "${DS_ARM7_DIR}")
	add_test(NAME game_wfc_games COMMAND game_wm_games_test "${DS_ARM7_DIR}")
else()
	add_test(NAME game_nvram COMMAND game_nvram_test)
	add_test(NAME game_wfc_games COMMAND game_wm_games_test)
endif()
# The finished program.
add_test(NAME header COMMAND Python3::Interpreter "${CMAKE_CURRENT_SOURCE_DIR}/header_test.py"
	"${ROOT}/bin/twl_wifi.bin" "${ROOT}/include")
set_property(TEST header PROPERTY SKIP_RETURN_CODE 77)

get_property(names DIRECTORY PROPERTY TESTS)
set_property(TEST ${names} PROPERTY TIMEOUT 60)
