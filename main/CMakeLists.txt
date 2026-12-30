idf_component_register(SRCS "main.c" INCLUDE_DIRS "." EMBED_FILES "pattern.jpg")
target_link_libraries(${COMPONENT_LIB} INTERFACE "-Wl,--wrap=lvgl_port_add_disp_dsi" "-Wl,--wrap=esp_lcd_new_panel_dpi")
target_link_libraries(${COMPONENT_LIB} INTERFACE "-Wl,--wrap=esp_lcd_touch_get_data")
# ESP-IDF 5.5 DMA2D framebuffer copy interface. Retain CPU fallback on other SDKs.
target_include_directories(${COMPONENT_LIB} PRIVATE "$ENV{IDF_PATH}/components/esp_lcd/priv_include")
