# Deskbar firmware for the Waveshare ESP32-S3-Touch-LCD-3.49 (172x640 bar).
# Build: . ~/esp/esp-idf-v5.4/export.sh && idf.py build flash monitor
cmake_minimum_required(VERSION 3.16)
set(PROJECT_VER "1.1")
include($ENV{IDF_PATH}/tools/cmake/project.cmake)
project(deskbar)
