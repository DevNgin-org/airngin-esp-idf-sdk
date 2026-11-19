cmake_minimum_required(VERSION 3.16)
set(EXTRA_COMPONENT_DIRS "${CMAKE_CURRENT_LIST_DIR}/../../components/airngin")
include($ENV{IDF_PATH}/tools/cmake/project.cmake)
project(airngin_external_network_consumer)
