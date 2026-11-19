cmake_minimum_required(VERSION 3.16)
# Uses only the distributable component; copy components/airngin next to this project instead
# of EXTRA_COMPONENT_DIRS if you prefer a self-contained tree.
set(EXTRA_COMPONENT_DIRS "${CMAKE_CURRENT_LIST_DIR}/../../components/airngin")
include($ENV{IDF_PATH}/tools/cmake/project.cmake)
project(airngin_minimal_consumer)
