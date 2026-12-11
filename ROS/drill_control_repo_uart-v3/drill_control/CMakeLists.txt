cmake_minimum_required(VERSION 3.8)
project(drill_control)

if(NOT CMAKE_CXX_STANDARD)
  set(CMAKE_CXX_STANDARD 17)
endif()

if(CMAKE_COMPILER_IS_GNUCXX OR CMAKE_CXX_COMPILER_ID MATCHES "Clang")
  add_compile_options(-Wall -Wextra -Wpedantic)
endif()

find_package(ament_cmake REQUIRED)
find_package(rclcpp REQUIRED)
find_package(rclcpp_action REQUIRED)
find_package(std_msgs REQUIRED)
find_package(sensor_msgs REQUIRED)
find_package(std_srvs REQUIRED)
find_package(rosidl_default_generators REQUIRED)

rosidl_generate_interfaces(${PROJECT_NAME}
  "msg/DrillStatus.msg"
  "srv/SendRawCommand.srv"
  "action/DrillCycle.action"
  DEPENDENCIES std_msgs
)

rosidl_get_typesupport_target(cpp_typesupport_target
  ${PROJECT_NAME} "rosidl_typesupport_cpp"
)

add_executable(drill_driver_node src/drill_driver_node.cpp)
ament_target_dependencies(drill_driver_node
  rclcpp
  rclcpp_action
  std_msgs
  std_srvs
)
target_link_libraries(drill_driver_node "${cpp_typesupport_target}")

add_executable(joy_teleop_node src/joy_teleop_node.cpp)
ament_target_dependencies(joy_teleop_node
  rclcpp
  rclcpp_action
  std_msgs
  sensor_msgs
  std_srvs
)
target_link_libraries(joy_teleop_node "${cpp_typesupport_target}")

install(TARGETS
  drill_driver_node
  joy_teleop_node
  DESTINATION lib/${PROJECT_NAME}
)

install(PROGRAMS
  scripts/stm32_virtual_emulator.py
  scripts/setup_virtual_uart.sh
  scripts/test_uart_protocol.sh
  DESTINATION lib/${PROJECT_NAME}
)

install(DIRECTORY
  launch
  config
  docs
  DESTINATION share/${PROJECT_NAME}
)

ament_export_dependencies(rosidl_default_runtime)
ament_package()
