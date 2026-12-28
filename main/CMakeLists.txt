# SPDX-FileCopyrightText: 2026 Anne Jan Brouwer
# SPDX-License-Identifier: CC0-1.0
idf_component_register(
	SRCS "main.c" "panel.c" "draw.c" "sound.c" "screen.c" "show.c" "raster.c" "glow.c" "stb_vorbis.c"
	PRIV_REQUIRES esp_app_format esp_driver_i2s esp_driver_dma esp_lcd esp_mm esp_timer esp_hal_wdt esp_rom nvs_flash fatfs badge-bsp tpk_crashlog tpk_sdlog tpk_heartbeat
	INCLUDE_DIRS "."
)
target_compile_options(${COMPONENT_LIB} PRIVATE -Wno-misleading-indentation -Wno-parentheses)
set_source_files_properties("show.c" "raster.c" "glow.c" "draw.c" PROPERTIES COMPILE_OPTIONS "-O3;-fno-math-errno")
set_source_files_properties("stb_vorbis.c" PROPERTIES COMPILE_OPTIONS "-O3;-fno-math-errno;-w" COMPILE_DEFINITIONS "STB_VORBIS_NO_STDIO;STB_VORBIS_NO_PUSHDATA_API")
set_source_files_properties("sound.c" PROPERTIES COMPILE_DEFINITIONS "STB_VORBIS_NO_STDIO;STB_VORBIS_NO_PUSHDATA_API")
if(TEST)
	target_compile_definitions(${COMPONENT_LIB} PRIVATE TEST=1)
endif()
if(RELEASE)
	target_compile_definitions(${COMPONENT_LIB} PRIVATE RELEASE=1)
endif()
# The DPI driver has one set of callbacks and the BSP holds it: panel.c keeps the BSP's and adds the refresh
target_link_libraries(${COMPONENT_LIB} INTERFACE
	"-Wl,--wrap=esp_lcd_dpi_panel_register_event_callbacks"
	"-Wl,-u,__wrap_esp_lcd_dpi_panel_register_event_callbacks")
