cmake_minimum_required(VERSION 3.16)

if (CMAKE_VERSION VERSION_GREATER_EQUAL "3.24.0")
  cmake_policy(SET CMP0135 NEW)
endif()

project(ai5-retrom-deps)

include(ExternalProject)

set(AI5_SOURCE_DIR "${CMAKE_CURRENT_LIST_DIR}/../../.." CACHE PATH "ai5-sdl2 root")
get_filename_component(AI5_SOURCE_DIR "${AI5_SOURCE_DIR}" ABSOLUTE)
set(AI5_DOWNLOAD_DIR "${CMAKE_CURRENT_BINARY_DIR}/downloads" CACHE PATH "dependency download cache")
set(AI5_STAGE_DIR "${CMAKE_CURRENT_BINARY_DIR}/stage" CACHE PATH "staged static deps prefix")
set(AI5_INSTALL_DIR "${CMAKE_CURRENT_BINARY_DIR}/install" CACHE PATH "ai5 wasm output dir")
set(AI5_VCS_TAG "retrom" CACHE STRING "deterministic VCS tag")

set(COMMON_FLAGS "-sWASM_WORKERS=1 -pthread --use-port=ogg --use-port=vorbis --use-port=libpng -ffile-prefix-map=${AI5_SOURCE_DIR}=. -ffile-prefix-map=${CMAKE_CURRENT_BINARY_DIR}=/build")

set(COMMON_CMAKE_ARGS
  -DCMAKE_BUILD_TYPE=${CMAKE_BUILD_TYPE}
  -DCMAKE_TOOLCHAIN_FILE=${CMAKE_TOOLCHAIN_FILE}
  -DCMAKE_FIND_ROOT_PATH=${AI5_STAGE_DIR}
  -DCMAKE_STAGING_PREFIX:PATH=${AI5_STAGE_DIR}
  -DCMAKE_INSTALL_PREFIX:PATH=${AI5_STAGE_DIR}
  -DCMAKE_C_FLAGS=${COMMON_FLAGS}
  -DCMAKE_CXX_FLAGS=${COMMON_FLAGS}
)

ExternalProject_Add(
  libsndfile
  DOWNLOAD_DIR ${AI5_DOWNLOAD_DIR}
  GIT_REPOSITORY https://github.com/kichikuou/libsndfile.git
  GIT_TAG be82f4be73c77f1e759bda9dfe1625204441465a
  CMAKE_ARGS ${COMMON_CMAKE_ARGS}
             -DCMAKE_MODULE_PATH=${AI5_SOURCE_DIR}/cmake
             -DBUILD_SHARED_LIBS=OFF
             -DBUILD_PROGRAMS=OFF
             -DBUILD_EXAMPLES=OFF
             -DBUILD_TESTING=OFF
             -DENABLE_CPACK=OFF
)

ExternalProject_Add(
  ai5
  SOURCE_DIR ${AI5_SOURCE_DIR}
  CMAKE_ARGS ${COMMON_CMAKE_ARGS}
             -DCMAKE_MODULE_PATH=${AI5_SOURCE_DIR}/cmake
             -DAI5_VCS_TAG=${AI5_VCS_TAG}
             -DAI5_INSTALL_DIR=${AI5_INSTALL_DIR}
  BUILD_ALWAYS YES
)

ExternalProject_Add_StepDependencies(ai5 configure libsndfile)
