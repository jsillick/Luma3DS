# SPDX-License-Identifier: GPL-3.0-or-later
# Tests of the Wi-Fi code for GBA games for the PC. Luma3DS itself doesn't need them.
#   cmake -S remote_input/tests -B /tmp/tests && cmake --build /tmp/tests && ctest --test-dir /tmp/tests --output-on-failure
cmake_minimum_required(VERSION 3.20)
project(remote_input_tests LANGUAGES C CXX)
find_package(Python3 REQUIRED COMPONENTS Interpreter)
enable_testing()

get_filename_component(ROOT "${CMAKE_CURRENT_SOURCE_DIR}/.." ABSOLUTE)
get_filename_component(ARM9 "${ROOT}/../arm9/source" ABSOLUTE)
set(INC "${CMAKE_CURRENT_BINARY_DIR}")
set(WIFI ar6k_boot ar6k_htc ar6k_sdio ar6k_wmi input_redirection net wifi wpa wpa_crypto)
list(TRANSFORM WIFI PREPEND "${ROOT}/source/wifi/")
list(TRANSFORM WIFI APPEND ".c")

function(add_test_program name)
	add_executable(${name} ${ARGN})
	set_target_properties(${name} PROPERTIES C_STANDARD 11 C_EXTENSIONS ON)
	target_include_directories(${name} PRIVATE "${INC}")
	# The same for all build types: The checks use assert() and the sanitizers need symbols for line numbers.
	target_compile_options(${name} PRIVATE -g -O1 -UNDEBUG -w)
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
add_test_program(sim_arm11 sim.c ${WIFI})
target_compile_definitions(sim_arm11 PRIVATE __ARM11__)

# When it connects again and what it does without settings.
add_test_program(arm11_test arm11_test.c)
target_compile_definitions(arm11_test PRIVATE __ARM11__)

foreach(name sim_arm11 arm11_test)
	target_include_directories(${name} PRIVATE "${ROOT}/include")
endforeach()
sanitize(sim_arm11 -fsanitize=address,undefined)

# The Arm9 part of Luma: Reading the firmware from a made up system module and the networks from a simulated flash chip.
# The original lzss_decompress() only works with addresses of 32 bits.
extract(lzss.inc "${ARM9}/firm.c" --replace "-(v1 >> 24)" "-(int)(v1 >> 24)" --replace "-(v1 & 0xFFFFFF)" "-(int)(v1 & 0xFFFFFF)"
	"int lzss_decompress")
add_test_program(firmware_test firmware_test.c "${INC}/lzss.inc")
extract(settings.inc "${ARM9}/wifi_settings.c" --defines "(?!REG_)[A-Z_0-9]+ " --replace REG_CFG11_SPI regCfg
	--replace REG_NSPI_CNT regCnt --replace REG_NSPI_CS regCs --replace REG_NSPI_BLKLEN regBlklen --replace REG_NSPI_FIFO regFifo
	--replace REG_NSPI_STAT regStat "static bool waitTransfer" "static bool waitFifo" "static bool readFlash" "static u16 crc16"
	"static u16 get16" "u32 readWifiNetworks")
add_test_program(settings_test settings_test.cpp "${INC}/settings.inc")
foreach(name firmware_test settings_test)
	target_compile_options(${name} PRIVATE -iquote "${ARM9}") # Not -I, it has a strings.h
	sanitize(${name} -fsanitize=address,undefined)
endforeach()

add_test(NAME wifi_arm11 COMMAND sim_arm11)
add_test(NAME peer_arm11 COMMAND sim_arm11 peer)
add_test(NAME reconnect_arm11 COMMAND arm11_test)
add_test(NAME reconnect_arm11_no_networks COMMAND arm11_test config)
add_test(NAME reconnect_arm11_no_firmware COMMAND arm11_test fw)
add_test(NAME firmware COMMAND firmware_test)
add_test(NAME settings COMMAND settings_test)
get_property(names DIRECTORY PROPERTY TESTS)
set_property(TEST ${names} PROPERTY TIMEOUT 60)
