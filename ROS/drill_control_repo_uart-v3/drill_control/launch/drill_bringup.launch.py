import os
from ament_index_python.packages import get_package_share_directory
from launch import LaunchDescription
from launch.actions import DeclareLaunchArgument
from launch.substitutions import LaunchConfiguration
from launch_ros.actions import Node


def generate_launch_description():
    pkg_share = get_package_share_directory("drill_control")
    drill_params = os.path.join(pkg_share, "config", "drill_params.yaml")
    joy_params = os.path.join(pkg_share, "config", "joy_teleop.yaml")

    serial_port_arg = DeclareLaunchArgument(
        "serial_port",
        default_value="/dev/ttyACM0",
        description="UART over USB device path for STM32 Nucleo-L432KC",
    )

    joy_dev_arg = DeclareLaunchArgument(
        "joy_dev",
        default_value="/dev/input/js0",
        description="Joystick device path for 8BitDo Ultimate 2.4G Wireless Controller",
    )

    drill_driver = Node(
        package="drill_control",
        executable="drill_driver_node",
        name="drill_driver_node",
        output="screen",
        parameters=[
            drill_params,
            {"serial_port": LaunchConfiguration("serial_port")},
        ],
    )

    joy_node = Node(
        package="joy",
        executable="joy_node",
        name="joy_node",
        output="screen",
        parameters=[
            {
                "dev": LaunchConfiguration("joy_dev"),
                "deadzone": 0.05,
                "autorepeat_rate": 20.0,
            }
        ],
    )

    joy_teleop = Node(
        package="drill_control",
        executable="joy_teleop_node",
        name="joy_teleop_node",
        output="screen",
        parameters=[joy_params],
    )

    return LaunchDescription([
        serial_port_arg,
        joy_dev_arg,
        drill_driver,
        joy_node,
        joy_teleop,
    ])
