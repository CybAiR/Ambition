from launch import LaunchDescription
from launch.actions import DeclareLaunchArgument
from launch.substitutions import LaunchConfiguration
from launch_ros.actions import Node
from launch_ros.parameter_descriptions import ParameterValue


def generate_launch_description():
    device_id = DeclareLaunchArgument('device_id', default_value='0')

    joy_node = Node(
        package='joy',
        executable='joy_node',
        name='joy_node',
        output='screen',
        parameters=[{
            'device_id': ParameterValue(LaunchConfiguration('device_id'), value_type=int),
            'deadzone': 0.05,
            'autorepeat_rate': 20.0,
        }],
    )

    teleop_node = Node(
        package='teleop_twist_joy',
        executable='teleop_node',
        name='teleop_twist_joy',
        output='screen',
        parameters=[{
            'axis_linear.x': 1,
            'axis_angular.yaw': 0,
            'scale_linear.x': 0.5,
            'scale_angular.yaw': 0.5,
            'require_enable_button': True,
            'enable_button': 5,
            'publish_stamped_twist': False,
        }],
        remappings=[('cmd_vel', 'cmd_vel_teleop')],
    )

    safety_node = Node(
        package='ambition_remote',
        executable='gamepad_safety_node',
        name='gamepad_safety_node',
        output='screen',
    )

    return LaunchDescription([device_id, joy_node, teleop_node, safety_node])
