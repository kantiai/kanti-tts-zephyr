# SPDX-License-Identifier: Apache-2.0
cmake_minimum_required(VERSION 3.20)
find_package(Zephyr REQUIRED HINTS $ENV{ZEPHYR_BASE})
project(kanti_sentences)
target_sources(app PRIVATE src/main.c)
set(gen ${CMAKE_CURRENT_BINARY_DIR}/gen)
execute_process(COMMAND ${PYTHON_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/table.py ${gen}
                COMMAND_ERROR_IS_FATAL ANY)
target_include_directories(app PRIVATE ${gen})
