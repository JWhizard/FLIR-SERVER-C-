cmake_minimum_required(VERSION 3.10)
project(flir_system_v2 CXX C)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS} -Wall -Wextra -O3")

# Find required packages
find_package(Boost REQUIRED COMPONENTS system thread)
find_package(PkgConfig REQUIRED)
pkg_check_modules(OPENCV REQUIRED opencv4)
pkg_check_modules(FFMPEG REQUIRED libavformat libavcodec libavutil libswscale)
find_package(HDF5 REQUIRED COMPONENTS C CXX)
find_package(CURL REQUIRED)

# Google Test (optional, for testing)
find_package(GTest CONFIG QUIET)
if(NOT GTest_FOUND)
  message(STATUS "GTest not found, tests will not be built")
endif()

# Include directories
include_directories(
  ${CMAKE_SOURCE_DIR}/src
  ${CMAKE_SOURCE_DIR}/include
  /usr/include/opencv4
  ${HDF5_INCLUDE_DIRS}
  ${Boost_INCLUDE_DIRS}
  ${CURL_INCLUDE_DIRS}
  ${FFMPEG_INCLUDE_DIRS}
)

# Link directories
link_directories(/usr/lib /usr/lib/aarch64-linux-gnu)

# Source files
set(SOURCES
  src/main.cpp
  src/camera_driver/camera_driver.cpp
  src/camera_driver/ptz_controller.cpp
  src/camera_driver/rtsp_stream.cpp
  src/data_handler/data_handler.cpp
  src/data_handler/h5_writer.cpp
  src/data_handler/png_writer.cpp
  src/data_handler/jpg_writer.cpp
  src/data_handler/raw_writer.cpp
  src/data_handler/metadata_store.cpp
  src/web_server/web_server.cpp
  src/utils/logger.cpp
  src/utils/timestamp.cpp
  src/utils/system_monitor.cpp
)

# Create main executable
add_executable(flir_system_v2 ${SOURCES})

# Copy static web assets next to the binary for easy serving
file(COPY ${CMAKE_SOURCE_DIR}/src/web_server/static DESTINATION ${CMAKE_BINARY_DIR})

# Link libraries
target_link_libraries(flir_system_v2
  ${Boost_LIBRARIES}
  opencv_core
  opencv_videoio
  opencv_imgproc
  opencv_imgcodecs
  ${HDF5_LIBRARIES}
  ${HDF5_CXX_LIBRARIES}
  ${CURL_LIBRARIES}
  ${FFMPEG_LIBRARIES}
  pthread
)


# Tests
if(GTest_FOUND)
  enable_testing()
endif()

# Print build info
message(STATUS "Building FLIR System v2")
message(STATUS "OpenCV version: ${OpenCV_VERSION}")
message(STATUS "Boost version: ${Boost_VERSION}")
message(STATUS "HDF5 version: ${HDF5_VERSION}")


