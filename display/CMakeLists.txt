cmake_minimum_required(VERSION 3.5)
set(PROJECT_VER "2.16.0-wifi")
set(EXTRA_COMPONENT_DIRS "${CMAKE_CURRENT_LIST_DIR}/firmware/user_app")
include($ENV{IDF_PATH}/tools/cmake/project.cmake)
project(speaker_ui)

