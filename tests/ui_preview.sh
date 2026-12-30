#!/usr/bin/env bash
# Render the firmware forms on macOS from the vendored LVGL tree.
set -eu
cd "$(dirname "$0")/.."
V="$PWD/managed_components/lvgl__lvgl"
D="$PWD/private/ui"
P="${PNG_PREFIX:-/opt/homebrew/opt/libpng}"
mkdir -p "$D" docs/ui
sed -E 's/^#if 0 \/\* Set this to/#if 1 \/* Set this to/;s/^#define LV_FONT_MONTSERRAT_(20|28|36) 0/#define LV_FONT_MONTSERRAT_\1 1/;s/^#define LV_MEM_SIZE .*/#define LV_MEM_SIZE (128*1024U)/;s/^#define LV_COLOR_DEPTH .*/#define LV_COLOR_DEPTH 16/' "$V/lv_conf_template.h" >"$D/lv_conf.h"
cmake -S "$V" -B "$D/lib" -G Ninja -DLV_BUILD_CONF_PATH="$D/lv_conf.h" -DCONFIG_LV_BUILD_EXAMPLES=OFF -DCONFIG_LV_BUILD_DEMOS=OFF -DLV_BUILD_INSTALL=OFF >"$D/build.log" 2>&1
ninja -C "$D/lib" -j8 lvgl >>"$D/build.log" 2>&1
clang -std=c11 -Wall -Werror -O2 -DLV_CONF_PATH=\"$D/lv_conf.h\" -DLV_KCONFIG_IGNORE -DLV_LVGL_H_INCLUDE_SIMPLE -I"$V" -I"$V/include" -I"$P/include" tests/ui_preview.c "$D/lib/liblvgl.a" -L"$P/lib" -lpng -lc++ -o "$D/render"
(cd docs/ui && "$D/render")
