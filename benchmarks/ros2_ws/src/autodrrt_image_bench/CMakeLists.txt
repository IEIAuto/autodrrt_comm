cmake_minimum_required(VERSION 3.16)
project(autodrrt_image_bench CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release)
endif()

find_package(ament_cmake REQUIRED)
find_package(rclcpp REQUIRED)
find_package(std_msgs REQUIRED)
find_package(sensor_msgs REQUIRED)
find_package(autodrrt_comm REQUIRED)
find_package(autodrrt_bench_common REQUIRED)
include_directories(${autodrrt_bench_common_INCLUDE_DIRS})

include_directories(src ${autodrrt_comm_INCLUDE_DIRS})

add_executable(img_ros2_pub src/img_ros2_pub.cpp)
ament_target_dependencies(img_ros2_pub rclcpp std_msgs sensor_msgs)

add_executable(img_ros2_sub src/img_ros2_sub.cpp)
ament_target_dependencies(img_ros2_sub rclcpp std_msgs sensor_msgs)

# Agnocast (optional, requires agnocast.ko + libagnocast_heaphook)
option(AUTODRRT_BENCH_AGNOCAST "Enable Agnocast comparison" OFF)
if(AUTODRRT_BENCH_AGNOCAST)
  find_package(agnocastlib REQUIRED)
endif()

add_executable(img_autodrrt_pub src/img_autodrrt_pub.cpp)
ament_target_dependencies(img_autodrrt_pub std_msgs sensor_msgs autodrrt_comm)

add_executable(img_autodrrt_sub src/img_autodrrt_sub.cpp)
ament_target_dependencies(img_autodrrt_sub std_msgs sensor_msgs autodrrt_comm)

set(IB_TARGETS img_ros2_pub img_ros2_sub img_autodrrt_pub img_autodrrt_sub)

if(agnocastlib_FOUND)
  message(STATUS "agnocastlib found: enabling img_agnocast_* targets")
  add_executable(img_agnocast_pub src/img_agnocast_pub.cpp)
  target_link_libraries(img_agnocast_pub agnocastlib::agnocast)
  ament_target_dependencies(img_agnocast_pub rclcpp std_msgs sensor_msgs)

  add_executable(img_agnocast_sub src/img_agnocast_sub.cpp)
  target_link_libraries(img_agnocast_sub agnocastlib::agnocast)
  ament_target_dependencies(img_agnocast_sub rclcpp std_msgs sensor_msgs)
  list(APPEND IB_TARGETS img_agnocast_pub img_agnocast_sub)
else()
  message(STATUS "agnocastlib not found: skipping img_agnocast_* targets")
endif()

install(TARGETS ${IB_TARGETS}
  DESTINATION lib/${PROJECT_NAME}
)

install(PROGRAMS scripts/run_image_bench.bash
  DESTINATION lib/${PROJECT_NAME}
)

ament_package()
