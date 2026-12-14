#include "rclcpp/rclcpp.hpp"
#include "sensor_msgs/msg/joy.hpp"
#include <functional>
#include <memory>
#include "geometry_msgs/msg/twist.hpp"
#include <chrono>

class GamepadSafetyNode : public rclcpp::Node{

private:
rclcpp::Subscription<sensor_msgs::msg::Joy>::SharedPtr joy_subscription;

rclcpp::Publisher<geometry_msgs::msg::Twist>::SharedPtr cmd_vel_publisher;

rclcpp::Subscription<geometry_msgs::msg::Twist>::SharedPtr cmd_vel_subscription;
bool enable_button_pressed = false;
geometry_msgs::msg::Twist latest_cmd;

rclcpp::Time last_joy_time;
rclcpp::Time last_cmd_time{0, 0, RCL_ROS_TIME};
rclcpp::TimerBase::SharedPtr watchdog_timer;
rclcpp::Duration time = rclcpp::Duration::from_seconds(0.2);
bool joy_received = false;

bool require_button_release = false;

bool watchdog_triggered = false;
public:
GamepadSafetyNode() : Node("gamepad_safety_node"){
RCLCPP_INFO(this->get_logger(), "Gamepad safety node started");

joy_subscription = this->create_subscription<sensor_msgs::msg::Joy>("/joy",10,
std::bind(&GamepadSafetyNode::joy_callback, this,std::placeholders::_1));

cmd_vel_subscription = this->create_subscription<geometry_msgs::msg::Twist>("/cmd_vel_teleop",10,
std::bind(&GamepadSafetyNode::cmd_vel_callback, this,std::placeholders::_1));

cmd_vel_publisher = this->create_publisher<geometry_msgs::msg::Twist>("/cmd_vel",10);


watchdog_timer = this->create_wall_timer(
    std::chrono::milliseconds(50),
    std::bind(&GamepadSafetyNode::watchdog_callback, this)
);

}

void watchdog_callback(){
if (joy_received) {
        auto elapsed = (this->now() - last_joy_time).seconds();

        RCLCPP_INFO_THROTTLE(
            this->get_logger(),
            *this->get_clock(),
            1000,
            "JOY age: %.3f seconds",
            elapsed
        );
    }

if ((!joy_received || (this->now() - last_joy_time) > time)  && !watchdog_triggered){

latest_cmd = geometry_msgs::msg::Twist();
enable_button_pressed=false;
cmd_vel_publisher->publish(latest_cmd);
require_button_release = true;

watchdog_triggered = true;
RCLCPP_WARN(this->get_logger(), "WATCHDOG TRIGGERED");
}


if (enable_button_pressed && (this->now() - last_cmd_time) > time) {
  latest_cmd = geometry_msgs::msg::Twist();
  cmd_vel_publisher->publish(latest_cmd);
}
}

void joy_callback(const sensor_msgs::msg::Joy::SharedPtr msg){
 if (msg->buttons.size() <= 5) {
joy_received = false;
enable_button_pressed = false;
latest_cmd = geometry_msgs::msg::Twist();
require_button_release = true;

if (!watchdog_triggered){
    RCLCPP_WARN(this->get_logger(), "INVALID JOY: PUBLISHING ZERO");

cmd_vel_publisher->publish(latest_cmd);
 watchdog_triggered = true;
 }
return;
}

if (require_button_release) {
    if (msg->buttons[5] == 0) {
require_button_release = false;
watchdog_triggered = false;
    }
    enable_button_pressed = false;
}
else {
    enable_button_pressed = (msg->buttons[5] == 1);
}
RCLCPP_INFO_THROTTLE(
    this->get_logger(),
    *this->get_clock(),
    1000,
    "Button 5: %d | Enabled: %d | Lockout: %d",
    msg->buttons[5],
    enable_button_pressed,
    require_button_release
);
last_joy_time = this->now();
joy_received = true;

geometry_msgs::msg::Twist cmd;



if (enable_button_pressed){
cmd_vel_publisher->publish(latest_cmd);
}
else{
latest_cmd = cmd;
cmd_vel_publisher->publish(cmd);
}
}
void cmd_vel_callback(geometry_msgs::msg::Twist::SharedPtr msg){

if (enable_button_pressed) {
last_cmd_time = this->now();
latest_cmd = *msg;
cmd_vel_publisher->publish(latest_cmd);
}
else {
latest_cmd = geometry_msgs::msg::Twist();
}
}
};

int main(int argc,char** argv){

rclcpp::init(argc, argv);
auto node = std::make_shared<GamepadSafetyNode>();
rclcpp::spin(node);
rclcpp::shutdown();
return 0;
}


