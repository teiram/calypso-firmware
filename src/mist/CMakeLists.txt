set (MIST_FW_PATH ../../libs/mist-firmware)

#Assumed by mist firmware
add_compile_options(-fsigned-char 
	-Wno-error=implicit-function-declaration
	-Wno-error=incompatible-pointer-types
)

string(TIMESTAMP TODAY "%Y%m%d")

add_library(mist STATIC
	db9.cxx
	mmc.cxx
	spi.cxx
	fpga.cxx
	hid.cxx
	ps2_keyboard.cxx
	ps2_mouse.cxx
	buttons.cxx
	midireceiver.cxx
	usbdev.c
	compat.c
	usbrtc.c
	${MIST_FW_PATH}/arc_file.c
	${MIST_FW_PATH}/archie.c
	${MIST_FW_PATH}/boot.c
	${MIST_FW_PATH}/idx_files.c
	${MIST_FW_PATH}/cdc_control.c
	${MIST_FW_PATH}/config.c
	${MIST_FW_PATH}/cue_parser.c
	${MIST_FW_PATH}/data_io.c
	${MIST_FW_PATH}/fat_compat.c
	${MIST_FW_PATH}/fdd.c
	${MIST_FW_PATH}/font.c
	${MIST_FW_PATH}/fpga.c
	${MIST_FW_PATH}/hdd.c
	${MIST_FW_PATH}/idxfile.c
	${MIST_FW_PATH}/ikbd.c
	${MIST_FW_PATH}/ini_parser.c
	${MIST_FW_PATH}/menu-8bit.c
	${MIST_FW_PATH}/menu.c
	${MIST_FW_PATH}/menu-minimig.c
	${MIST_FW_PATH}/menu_info.c
	${MIST_FW_PATH}/mist_cfg.c
	${MIST_FW_PATH}/neocd.c
	${MIST_FW_PATH}/osd.c
	${MIST_FW_PATH}/pcecd.c
	${MIST_FW_PATH}/settings.c
	${MIST_FW_PATH}/state.c
	${MIST_FW_PATH}/snes.c
	${MIST_FW_PATH}/swap.c
	${MIST_FW_PATH}/tos.c
	${MIST_FW_PATH}/user_io.c
	${MIST_FW_PATH}/serial_sink.c
	${MIST_FW_PATH}/cbmdos.c
	${MIST_FW_PATH}/iec.c
	${MIST_FW_PATH}/utils.c
	${MIST_FW_PATH}/xmodem.c
	${MIST_FW_PATH}/zx_col.c
	${MIST_FW_PATH}/FatFs/diskio.c
	${MIST_FW_PATH}/FatFs/ff.c
	${MIST_FW_PATH}/FatFs/ffsystem.c
	${MIST_FW_PATH}/FatFs/ffunicode.c
	${MIST_FW_PATH}/usb/joymapping.c
	${MIST_FW_PATH}/usb/hidparser.c
	ace_processor.c
	tap_processor.cxx
	midi_processor.cxx
	mounted.c
	launcher.c
	osd_status.c
	FirmwareUpdate.cxx
	MistHIDUSBController.cxx
	MistUSBKeyboardHandler.cxx
	MistUSBMouseHandler.cxx
	MistUSBJoystickHandler.cxx
	PS3USBHIDDriver.cxx
	MistUtil.cxx
	MistService.cxx
	FileStreamAdaptor.cxx
)
target_compile_options(mist PRIVATE
  "-DVDATE=\"${TODAY}\""
  "-DVFIRM=\"${FVERSION}\""
  "-DMIST"
  "-DHAVE_IEC"
  "-DMIST_ROOT=\"/\""
  "-DCOREEXT=\"RBF\""
  "-DCOREEXTOTHER=\"NP1\""
  "-DCONFIG_ARCH_ARM"
  "-Duprintf=printf"
)

target_include_directories(mist PRIVATE 
	.
	../core
	../tape
	../midi
	../../libs
	../../libs/mist-firmware
	../../libs/mist-firmware/arch
	../../libs/mist-firmware/usb
	usbhost)
target_link_libraries(mist
	pico_stdio_uart
	pico_stdlib
	hardware_spi
	hardware_pio
	hardware_flash
	hardware_dma
	tinyusb_board
	tinyusb_host
	pico_audio
)

# When enabled, the /FIRMWARE.UPG update path validates and stages the image
# but skips the final flash programming (safe to try on real hardware).
option(UPDATE_DRY_RUN "Update from SD: validate and stage only, do not flash" OFF)
if (UPDATE_DRY_RUN)
	target_compile_definitions(mist PRIVATE FIRMWARE_UPDATE_DRY_RUN=1)
endif()
