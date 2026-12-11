import os
from ament_index_python.packages import get_package_share_directory
from launch import LaunchDescription
from launch.actions import ExecuteProcess, TimerAction
from launch_ros.actions import Node


def generate_launch_description():
    pkg_share = get_package_share_directory("drill_control")
    drill_params = os.path.join(pkg_share, "config", "drill_params.yaml")
    virt_port = "/tmp/ttyACM_virt"

    emulator_proc = ExecuteProcess(
        cmd=[
            "ros2", "run", "drill_control", "stm32_virtual_emulator.py",
            "--symlink", virt_port,
        ],
        output="screen",
    )

    drill_driver = Node(
        package="drill_control",
        executable="drill_driver_node",
        name="drill_driver_node",
        output="screen",
        parameters=[
            drill_params,
            {"serial_port": virt_port},
        ],
    )

    delayed_driver = TimerAction(period=1.0, actions=[drill_driver])

    return LaunchDescription([
        emulator_proc,
        delayed_driver,
    ])
