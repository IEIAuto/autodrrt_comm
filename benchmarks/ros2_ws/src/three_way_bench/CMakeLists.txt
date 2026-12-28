cmake_minimum_required(VERSION 3.16)
project(three_way_bench CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release)
endif()

find_package(ament_cmake REQUIRED)
find_package(rclcpp REQUIRED)
find_package(std_msgs REQUIRED)
find_package(autodrrt_comm REQUIRED)
find_package(autodrrt_bench_common REQUIRED)
include_directories(${autodrrt_bench_common_INCLUDE_DIRS})

# P2: Agnocast comparison is opt-in. Without an Agnocast install the package
# still builds the ROS2/autodrrt_comm benches (clean machines / CI).
option(AUTODRRT_BENCH_AGNOCAST "Enable Agnocast comparison" OFF)
if(AUTODRRT_BENCH_AGNOCAST)
  find_package(agnocastlib REQUIRED)
endif()
if(agnocastlib_FOUND)
  message(STATUS "agnocastlib found, Agnocast bench targets enabled")
else()
  message(STATUS "agnocastlib not found, skipping tb_agnocast_* targets")
endif()

include_directories(src ${autodrrt_comm_INCLUDE_DIRS})

add_executable(tb_ros2_pub src/tb_ros2_pub.cpp)
ament_target_dependencies(tb_ros2_pub rclcpp std_msgs)

add_executable(tb_ros2_sub src/tb_ros2_sub.cpp)
ament_target_dependencies(tb_ros2_sub rclcpp std_msgs)

add_executable(tb_autodrrt_pub src/tb_autodrrt_pub.cpp)
ament_target_dependencies(tb_autodrrt_pub std_msgs autodrrt_comm)


add_executable(tb_autodrrt_sub src/tb_autodrrt_sub.cpp)
ament_target_dependencies(tb_autodrrt_sub std_msgs autodrrt_comm)


set(TB_TARGETS tb_ros2_pub tb_ros2_sub tb_autodrrt_pub tb_autodrrt_sub)

if(agnocastlib_FOUND)
  add_executable(tb_agnocast_pub src/tb_agnocast_pub.cpp)
  target_link_libraries(tb_agnocast_pub agnocastlib::agnocast)
  ament_target_dependencies(tb_agnocast_pub rclcpp std_msgs)

  add_executable(tb_agnocast_sub src/tb_agnocast_sub.cpp)
  target_link_libraries(tb_agnocast_sub agnocastlib::agnocast)
  ament_target_dependencies(tb_agnocast_sub rclcpp std_msgs)

  list(APPEND TB_TARGETS tb_agnocast_pub tb_agnocast_sub)
endif()

install(TARGETS ${TB_TARGETS}
  DESTINATION lib/${PROJECT_NAME}
)

ament_package()
