#include <cmath>
#include <memory>
#include <sstream>
#include <string>
#include <vector>

#include "rclcpp/rclcpp.hpp"
#include "rclcpp_action/rclcpp_action.hpp"
#include "sensor_msgs/msg/joy.hpp"
#include "std_msgs/msg/string.hpp"

#include "drill_control/action/drill_cycle.hpp"
#include "drill_control/msg/drill_status.hpp"

namespace drill_control
{

class JoyTeleopNode : public rclcpp::Node
{
public:
  using DrillCycle = drill_control::action::DrillCycle;

  JoyTeleopNode()
  : Node("joy_teleop_node"),
    prev_deadman_(false),
    prev_reset_(false),
    prev_estop_(false),
    prev_stop_all_(false),
    prev_bts_start_(false),
    prev_bts_stop_(false),
    prev_bts_fwd_(false),
    prev_bts_rev_(false),
    prev_auto_cycle_(false),
    bts_started_(false),
    controller_locked_(true),
    last_axis1_cmd_("AXIS1 STOP"),
    last_axis2_cmd_("AXIS2 STOP")
  {
    this->declare_parameter<int>("deadman_button", 4);
    this->declare_parameter<int>("reset_button", 7);
    this->declare_parameter<int>("estop_button", 1);
    this->declare_parameter<int>("stop_all_button", 2);
    this->declare_parameter<int>("bts_start_button", 5);
    this->declare_parameter<int>("bts_stop_button", 6);
    this->declare_parameter<int>("bts_forward_button", 0);
    this->declare_parameter<int>("bts_reverse_button", 3);
    this->declare_parameter<int>("auto_cycle_button", 10);
    this->declare_parameter<int>("axis1_vertical_axis", 1);
    this->declare_parameter<int>("dpad_vertical_axis", 7);
    this->declare_parameter<int>("axis2_vertical_axis", 4);
    this->declare_parameter<double>("axis_deadzone", 0.35);
    this->declare_parameter<double>("default_feed_sec", 3.0);
    this->declare_parameter<double>("default_retract_sec", 3.0);
    this->declare_parameter<bool>("debug_joy_events", false);

    deadman_btn_ = this->get_parameter("deadman_button").as_int();
    reset_btn_ = this->get_parameter("reset_button").as_int();
    estop_btn_ = this->get_parameter("estop_button").as_int();
    stop_all_btn_ = this->get_parameter("stop_all_button").as_int();
    bts_start_btn_ = this->get_parameter("bts_start_button").as_int();
    bts_stop_btn_ = this->get_parameter("bts_stop_button").as_int();
    bts_fwd_btn_ = this->get_parameter("bts_forward_button").as_int();
    bts_rev_btn_ = this->get_parameter("bts_reverse_button").as_int();
    auto_cycle_btn_ = this->get_parameter("auto_cycle_button").as_int();
    axis1_idx_ = this->get_parameter("axis1_vertical_axis").as_int();
    dpad_vert_idx_ = this->get_parameter("dpad_vertical_axis").as_int();
    axis2_idx_ = this->get_parameter("axis2_vertical_axis").as_int();
    deadzone_ = this->get_parameter("axis_deadzone").as_double();
    default_feed_sec_ = static_cast<float>(this->get_parameter("default_feed_sec").as_double());
    default_retract_sec_ = static_cast<float>(this->get_parameter("default_retract_sec").as_double());
    debug_joy_events_ = this->get_parameter("debug_joy_events").as_bool();

    cmd_pub_ = this->create_publisher<std_msgs::msg::String>("/drill/cmd_ascii", 20);
    cycle_client_ = rclcpp_action::create_client<DrillCycle>(this, "/drill/execute_cycle");

    joy_sub_ = this->create_subscription<sensor_msgs::msg::Joy>(
      "/joy", 10,
      std::bind(&JoyTeleopNode::onJoy, this, std::placeholders::_1));

    status_sub_ = this->create_subscription<drill_control::msg::DrillStatus>(
      "/drill/status", 10,
      std::bind(&JoyTeleopNode::onStatus, this, std::placeholders::_1));

    RCLCPP_INFO(
      this->get_logger(),
      "JoyTeleopNode ready (8BitDo Ultimate 2.4G X-Input): "
      "Start(btn %d)=RESET, LB(btn %d)=Deadman, B(btn %d)=ESTOP, X(btn %d)=STOP, "
      "A/Y=Drill FWD/REV, LeftStick/DPad=AXIS1, RightStick=AXIS2.",
      reset_btn_, deadman_btn_, estop_btn_, stop_all_btn_);
  }

private:
  void sendAscii(const std::string & cmd)
  {
    RCLCPP_INFO(this->get_logger(), "[PAD -> UART] Sending command: '%s'", cmd.c_str());
    std_msgs::msg::String msg;
    msg.data = cmd;
    cmd_pub_->publish(msg);
  }

  void onStatus(const drill_control::msg::DrillStatus::SharedPtr msg)
  {
    controller_locked_ = msg->estop_active;
    if (msg->drill_state == "STOPPED") {
      bts_started_ = false;
    }
  }

  static bool getButton(const sensor_msgs::msg::Joy::SharedPtr & msg, int idx)
  {
    if (idx < 0 || static_cast<size_t>(idx) >= msg->buttons.size()) {
      return false;
    }
    return msg->buttons[idx] != 0;
  }

  static double getAxis(const sensor_msgs::msg::Joy::SharedPtr & msg, int idx)
  {
    if (idx < 0 || static_cast<size_t>(idx) >= msg->axes.size()) {
      return 0.0;
    }
    return static_cast<double>(msg->axes[idx]);
  }

  void triggerAutoCycle()
  {
    if (!cycle_client_->wait_for_action_server(std::chrono::milliseconds(100))) {
      RCLCPP_WARN(this->get_logger(), "DrillCycle action server unavailable.");
      return;
    }
    auto goal = DrillCycle::Goal();
    goal.feed_duration_sec = default_feed_sec_;
    goal.retract_duration_sec = default_retract_sec_;
    goal.use_axis2 = false;
    cycle_client_->async_send_goal(goal);
    RCLCPP_INFO(this->get_logger(), "Triggered automated DrillCycle via gamepad.");
  }

  void logDebugJoy(const sensor_msgs::msg::Joy::SharedPtr & msg)
  {
    std::ostringstream oss;
    oss << "Pressed buttons: [";
    bool any_btn = false;
    for (size_t i = 0; i < msg->buttons.size(); ++i) {
      if (msg->buttons[i] != 0) {
        if (any_btn) oss << ", ";
        oss << i;
        any_btn = true;
      }
    }
    oss << "] | Active axes: [";
    bool any_ax = false;
    for (size_t i = 0; i < msg->axes.size(); ++i) {
      if (std::fabs(msg->axes[i]) > 0.25f) {
        if (any_ax) oss << ", ";
        oss << i << "=" << msg->axes[i];
        any_ax = true;
      }
    }
    oss << "]";
    if (any_btn || any_ax) {
      RCLCPP_INFO_THROTTLE(this->get_logger(), *this->get_clock(), 300, "%s", oss.str().c_str());
    }
  }

  void onJoy(const sensor_msgs::msg::Joy::SharedPtr msg)
  {
    if (debug_joy_events_) {
      logDebugJoy(msg);
    }

    const bool reset = getButton(msg, reset_btn_);
    const bool estop = getButton(msg, estop_btn_);
    const bool stop_all = getButton(msg, stop_all_btn_);
    const bool bts_stop = getButton(msg, bts_stop_btn_);
    const bool deadman = getButton(msg, deadman_btn_);

    // 1. Safe & unlock commands work unconditionally WITHOUT holding deadman (LB):
    if (reset && !prev_reset_) {
      sendAscii("RESET");
      controller_locked_ = false;
      bts_started_ = false;
      last_axis1_cmd_ = "AXIS1 STOP";
      last_axis2_cmd_ = "AXIS2 STOP";
    }
    prev_reset_ = reset;

    if (estop && !prev_estop_) {
      sendAscii("ESTOP");
      controller_locked_ = true;
      bts_started_ = false;
      last_axis1_cmd_ = "AXIS1 STOP";
      last_axis2_cmd_ = "AXIS2 STOP";
    }
    prev_estop_ = estop;

    if (stop_all && !prev_stop_all_) {
      sendAscii("STOP");
      bts_started_ = false;
      last_axis1_cmd_ = "AXIS1 STOP";
      last_axis2_cmd_ = "AXIS2 STOP";
    }
    prev_stop_all_ = stop_all;

    if (bts_stop && !prev_bts_stop_) {
      sendAscii("BTS STOP");
      bts_started_ = false;
    }
    prev_bts_stop_ = bts_stop;

    // 2. Deadman release -> failsafe STOP
    if (!deadman && prev_deadman_) {
      sendAscii("STOP");
      bts_started_ = false;
      last_axis1_cmd_ = "AXIS1 STOP";
      last_axis2_cmd_ = "AXIS2 STOP";
    }
    prev_deadman_ = deadman;

    const bool bts_start = getButton(msg, bts_start_btn_);
    const bool bts_fwd = getButton(msg, bts_fwd_btn_);
    const bool bts_rev = getButton(msg, bts_rev_btn_);
    const bool auto_cycle = getButton(msg, auto_cycle_btn_);

    double a1 = getAxis(msg, axis1_idx_);
    const double dpad_y = getAxis(msg, dpad_vert_idx_);
    if (std::fabs(dpad_y) > std::fabs(a1)) {
      a1 = dpad_y;
    }
    const double a2 = getAxis(msg, axis2_idx_);

    if (!deadman) {
      if ((bts_fwd && !prev_bts_fwd_) || (bts_rev && !prev_bts_rev_) ||
          (bts_start && !prev_bts_start_) || std::fabs(a1) > deadzone_ || std::fabs(a2) > deadzone_)
      {
        RCLCPP_WARN_THROTTLE(
          this->get_logger(), *this->get_clock(), 3000,
          "Motion ignored: hold Deadman button LB (btn %d) while moving sticks or pressing A/Y!",
          deadman_btn_);
      }
      prev_bts_start_ = bts_start;
      prev_bts_fwd_ = bts_fwd;
      prev_bts_rev_ = bts_rev;
      prev_auto_cycle_ = auto_cycle;
      return;
    }

    if (controller_locked_) {
      RCLCPP_WARN_THROTTLE(
        this->get_logger(), *this->get_clock(), 2500,
        "STM32 is in LOCKED/ESTOP state! Press Start/+ (btn %d) to send RESET first.",
        reset_btn_);
    }

    // 3. Drill motor (BTS7960) commands (while LB is held)
    if (bts_start && !prev_bts_start_) {
      sendAscii("BTS START");
      bts_started_ = true;
    }
    if (bts_fwd && !prev_bts_fwd_) {
      if (!bts_started_) {
        sendAscii("BTS START");
        bts_started_ = true;
      }
      sendAscii("BTS FORWARD");
    }
    if (bts_rev && !prev_bts_rev_) {
      if (!bts_started_) {
        sendAscii("BTS START");
        bts_started_ = true;
      }
      sendAscii("BTS REVERSE");
    }
    if (auto_cycle && !prev_auto_cycle_) {
      triggerAutoCycle();
    }

    prev_bts_start_ = bts_start;
    prev_bts_fwd_ = bts_fwd;
    prev_bts_rev_ = bts_rev;
    prev_auto_cycle_ = auto_cycle;

    // 4. Axis 1 control (Left Stick Y or D-Pad Y)
    std::string desired_a1 = "AXIS1 STOP";
    if (a1 > deadzone_) desired_a1 = "AXIS1 UP";
    else if (a1 < -deadzone_) desired_a1 = "AXIS1 DOWN";

    if (desired_a1 != last_axis1_cmd_) {
      sendAscii(desired_a1);
      last_axis1_cmd_ = desired_a1;
    }

    // 5. Axis 2 control (Right Stick Y)
    std::string desired_a2 = "AXIS2 STOP";
    if (a2 > deadzone_) desired_a2 = "AXIS2 UP";
    else if (a2 < -deadzone_) desired_a2 = "AXIS2 DOWN";

    if (desired_a2 != last_axis2_cmd_) {
      sendAscii(desired_a2);
      last_axis2_cmd_ = desired_a2;
    }
  }

  int deadman_btn_;
  int reset_btn_;
  int estop_btn_;
  int stop_all_btn_;
  int bts_start_btn_;
  int bts_stop_btn_;
  int bts_fwd_btn_;
  int bts_rev_btn_;
  int auto_cycle_btn_;
  int axis1_idx_;
  int dpad_vert_idx_;
  int axis2_idx_;
  double deadzone_;
  float default_feed_sec_;
  float default_retract_sec_;
  bool debug_joy_events_;

  bool prev_deadman_;
  bool prev_reset_;
  bool prev_estop_;
  bool prev_stop_all_;
  bool prev_bts_start_;
  bool prev_bts_stop_;
  bool prev_bts_fwd_;
  bool prev_bts_rev_;
  bool prev_auto_cycle_;
  bool bts_started_;
  bool controller_locked_;

  std::string last_axis1_cmd_;
  std::string last_axis2_cmd_;

  rclcpp::Publisher<std_msgs::msg::String>::SharedPtr cmd_pub_;
  rclcpp::Subscription<sensor_msgs::msg::Joy>::SharedPtr joy_sub_;
  rclcpp::Subscription<drill_control::msg::DrillStatus>::SharedPtr status_sub_;
  rclcpp_action::Client<DrillCycle>::SharedPtr cycle_client_;
};

}  // namespace drill_control

int main(int argc, char ** argv)
{
  rclcpp::init(argc, argv);
  auto node = std::make_shared<drill_control::JoyTeleopNode>();
  rclcpp::spin(node);
  rclcpp::shutdown();
  return 0;
}
