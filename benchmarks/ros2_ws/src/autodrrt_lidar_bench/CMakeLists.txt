cmake_minimum_required(VERSION 3.16)
project(autodrrt_lidar_bench CXX)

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

# --- plain ROS 2 / DDS paths ------------------------------------------------
add_executable(lidar_ros2_pub src/lidar_ros2_pub.cpp)
ament_target_dependencies(lidar_ros2_pub rclcpp std_msgs sensor_msgs)

add_executable(lidar_ros2_sub src/lidar_ros2_sub.cpp)
ament_target_dependencies(lidar_ros2_sub rclcpp std_msgs sensor_msgs)

# --- autodrrt_comm zero-copy paths ------------------------------------------
# Agnocast (optional, requires agnost.ko + libagnocast_heaphook)
option(AUTODRRT_BENCH_AGNOCAST "Enable Agnocast comparison" OFF)
if(AUTODRRT_BENCH_AGNOCAST)
  find_package(agnocastlib REQUIRED)
endif()

add_executable(lidar_autodrrt_pub src/lidar_autodrrt_pub.cpp)
ament_target_dependencies(lidar_autodrrt_pub std_msgs sensor_msgs autodrrt_comm)

add_executable(lidar_autodrrt_sub src/lidar_autodrrt_sub.cpp)
ament_target_dependencies(lidar_autodrrt_sub std_msgs sensor_msgs autodrrt_comm)

set(LB_TARGETS lidar_ros2_pub lidar_ros2_sub lidar_autodrrt_pub lidar_autodrrt_sub)

if(agnocastlib_FOUND)
  message(STATUS "agnocastlib found: enabling lidar_agnocast_* targets")
  add_executable(lidar_agnocast_pub src/lidar_agnocast_pub.cpp)
  target_link_libraries(lidar_agnocast_pub agnocastlib::agnocast)
  ament_target_dependencies(lidar_agnocast_pub rclcpp std_msgs sensor_msgs)

  add_executable(lidar_agnocast_sub src/lidar_agnocast_sub.cpp)
  target_link_libraries(lidar_agnocast_sub agnocastlib::agnocast)
  ament_target_dependencies(lidar_agnocast_sub rclcpp std_msgs sensor_msgs)
  list(APPEND LB_TARGETS lidar_agnocast_pub lidar_agnocast_sub)
else()
  message(STATUS "agnocastlib not found: skipping lidar_agnocast_* targets")
endif()

install(TARGETS ${LB_TARGETS}
  DESTINATION lib/${PROJECT_NAME}
)

install(PROGRAMS scripts/run_lidar_bench.bash
  DESTINATION lib/${PROJECT_NAME}
)

ament_package()
