#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstring>
#include <deque>
#include <errno.h>
#include <fcntl.h>
#include <functional>
#include <memory>
#include <mutex>
#include <poll.h>
#include <sstream>
#include <string>
#include <termios.h>
#include <thread>
#include <unistd.h>
#include <unordered_set>
#include <vector>

#include "rclcpp/rclcpp.hpp"
#include "rclcpp_action/rclcpp_action.hpp"
#include "std_msgs/msg/string.hpp"
#include "std_srvs/srv/trigger.hpp"

#include "drill_control/action/drill_cycle.hpp"
#include "drill_control/msg/drill_status.hpp"
#include "drill_control/srv/send_raw_command.hpp"

using namespace std::chrono_literals;

namespace drill_control
{

// Official ASCII UART commands defined in ICD_DRILL v1.0 (+ RESET unlock command)
static const std::unordered_set<std::string> kValidCommands = {
  "BTS START",
  "BTS FORWARD",
  "BTS REVERSE",
  "BTS STOP",
  "AXIS1 UP",
  "AXIS1 DOWN",
  "AXIS1 STOP",
  "AXIS2 UP",
  "AXIS2 DOWN",
  "AXIS2 STOP",
  "STOP",
  "ESTOP",
  "PING",
  "STATUS",
  "LIMITS",
  "WATCH ON",
  "WATCH OFF",
  "TEST",
  "HELP",
  "RESET"
};

class DrillDriverNode : public rclcpp::Node
{
public:
  using DrillCycle = drill_control::action::DrillCycle;
  using GoalHandleDrillCycle = rclcpp_action::ServerGoalHandle<DrillCycle>;

  DrillDriverNode()
  : Node("drill_driver_node"),
    serial_fd_(-1),
    running_(true),
    connected_(false),
    estop_active_(false),
    watchdog_enabled_(false),
    drill_state_("STOPPED"),
    axis1_state_("STOPPED"),
    axis2_state_("STOPPED"),
    axis1_limit_top_(false),
    axis1_limit_bottom_(false),
    axis2_limit_top_(false),
    axis2_limit_bottom_(false)
  {
    this->declare_parameter<std::string>("serial_port", "/dev/ttyACM0");
    this->declare_parameter<int>("baud_rate", 115200);
    this->declare_parameter<int>("command_timeout_ms", 250);
    this->declare_parameter<int>("ping_interval_ms", 250);
    this->declare_parameter<double>("telemetry_rate_hz", 5.0);
    this->declare_parameter<bool>("enable_watchdog_on_start", true);
    this->declare_parameter<bool>("auto_reconnect", true);

    serial_port_ = this->get_parameter("serial_port").as_string();
    baud_rate_ = this->get_parameter("baud_rate").as_int();
    command_timeout_ms_ = this->get_parameter("command_timeout_ms").as_int();
    ping_interval_ms_ = this->get_parameter("ping_interval_ms").as_int();
    telemetry_rate_hz_ = this->get_parameter("telemetry_rate_hz").as_double();
    enable_watchdog_on_start_ = this->get_parameter("enable_watchdog_on_start").as_bool();
    auto_reconnect_ = this->get_parameter("auto_reconnect").as_bool();

    status_pub_ = this->create_publisher<drill_control::msg::DrillStatus>("/drill/status", 10);
    raw_rx_pub_ = this->create_publisher<std_msgs::msg::String>("/drill/raw_rx", 20);

    cmd_sub_ = this->create_subscription<std_msgs::msg::String>(
      "/drill/cmd_ascii", 20,
      std::bind(&DrillDriverNode::onAsciiCommandMsg, this, std::placeholders::_1));

    raw_cmd_srv_ = this->create_service<drill_control::srv::SendRawCommand>(
      "/drill/send_raw_command",
      std::bind(&DrillDriverNode::onSendRawCommandSrv, this, std::placeholders::_1, std::placeholders::_2));

    estop_srv_ = this->create_service<std_srvs::srv::Trigger>(
      "/drill/estop",
      std::bind(&DrillDriverNode::onEstopSrv, this, std::placeholders::_1, std::placeholders::_2));

    stop_all_srv_ = this->create_service<std_srvs::srv::Trigger>(
      "/drill/stop_all",
      std::bind(&DrillDriverNode::onStopAllSrv, this, std::placeholders::_1, std::placeholders::_2));

    action_server_ = rclcpp_action::create_server<DrillCycle>(
      this,
      "/drill/execute_cycle",
      std::bind(&DrillDriverNode::handleGoal, this, std::placeholders::_1, std::placeholders::_2),
      std::bind(&DrillDriverNode::handleCancel, this, std::placeholders::_1),
      std::bind(&DrillDriverNode::handleAccepted, this, std::placeholders::_1));

    rx_thread_ = std::thread(&DrillDriverNode::serialReadLoop, this);

    if (openSerialPort()) {
      initializeController();
    } else {
      RCLCPP_WARN(
        this->get_logger(),
        "Could not open %s at startup. Will retry automatically if auto_reconnect=true.",
        serial_port_.c_str());
    }

    ping_timer_ = this->create_wall_timer(
      std::chrono::milliseconds(std::max(50, ping_interval_ms_)),
      std::bind(&DrillDriverNode::onPingTimer, this));

    const auto telemetry_period = std::chrono::milliseconds(
      static_cast<int>(1000.0 / std::max(0.5, telemetry_rate_hz_)));
    telemetry_timer_ = this->create_wall_timer(
      telemetry_period,
      std::bind(&DrillDriverNode::onTelemetryTimer, this));

    RCLCPP_INFO(
      this->get_logger(),
      "DrillDriverNode initialized (ICD_DRILL v1.0, port=%s, baud=%d, %zu commands active).",
      serial_port_.c_str(), baud_rate_, kValidCommands.size());
  }

  ~DrillDriverNode() override
  {
    if (connected_.load()) {
      std::string reply;
      sendCommand("STOP", &reply, 100);
      if (watchdog_enabled_.load()) {
        sendCommand("WATCH OFF", &reply, 100);
      }
    }
    running_.store(false);
    closeSerialPort();
    if (rx_thread_.joinable()) {
      rx_thread_.join();
    }
  }

private:
  static std::string trimAndUpper(const std::string & input)
  {
    size_t first = input.find_first_not_of(" \t\r\n");
    if (first == std::string::npos) {
      return "";
    }
    size_t last = input.find_last_not_of(" \t\r\n");
    std::string out = input.substr(first, last - first + 1);
    std::transform(out.begin(), out.end(), out.begin(), ::toupper);
    return out;
  }

  bool openSerialPort()
  {
    std::lock_guard<std::mutex> lock(fd_mutex_);
    if (serial_fd_ >= 0) {
      return true;
    }

    int fd = ::open(serial_port_.c_str(), O_RDWR | O_NOCTTY | O_NONBLOCK);
    if (fd < 0) {
      connected_.store(false);
      return false;
    }

    struct termios tty;
    std::memset(&tty, 0, sizeof(tty));
    if (tcgetattr(fd, &tty) != 0) {
      ::close(fd);
      connected_.store(false);
      return false;
    }

    cfmakeraw(&tty);
    speed_t speed = B115200;
    if (baud_rate_ == 9600) speed = B9600;
    else if (baud_rate_ == 57600) speed = B57600;
    else if (baud_rate_ == 115200) speed = B115200;
    else if (baud_rate_ == 230400) speed = B230400;

    cfsetispeed(&tty, speed);
    cfsetospeed(&tty, speed);

    tty.c_cflag = (tty.c_cflag & ~CSIZE) | CS8;  // 8 data bits
    tty.c_cflag &= ~(PARENB | PARODD);           // No parity
    tty.c_cflag &= ~CSTOPB;                      // 1 stop bit (8N1)
    tty.c_cflag &= ~CRTSCTS;                     // No hardware flow control
    tty.c_cflag |= (CLOCAL | CREAD);

    tty.c_cc[VMIN] = 0;
    tty.c_cc[VTIME] = 1;

    if (tcsetattr(fd, TCSANOW, &tty) != 0) {
      ::close(fd);
      connected_.store(false);
      return false;
    }

    tcflush(fd, TCIOFLUSH);
    serial_fd_ = fd;
    connected_.store(true);
    RCLCPP_INFO(this->get_logger(), "Connected to STM32 UART on %s (%d 8N1)", serial_port_.c_str(), baud_rate_);
    return true;
  }

  void closeSerialPort()
  {
    std::lock_guard<std::mutex> lock(fd_mutex_);
    if (serial_fd_ >= 0) {
      ::close(serial_fd_);
      serial_fd_ = -1;
    }
    connected_.store(false);
  }

  void initializeController()
  {
    std::string reply;
    if (sendCommand("PING", &reply, command_timeout_ms_)) {
      RCLCPP_INFO(this->get_logger(), "STM32 Handshake OK: %s", reply.c_str());
    }
    sendCommand("STOP", &reply, command_timeout_ms_);
    if (enable_watchdog_on_start_) {
      if (sendCommand("WATCH ON", &reply, command_timeout_ms_)) {
        watchdog_enabled_.store(true);
        RCLCPP_INFO(this->get_logger(), "STM32 Watchdog enabled: %s", reply.c_str());
      }
    }
    sendCommand("STATUS", &reply, command_timeout_ms_);
    sendCommand("LIMITS", &reply, command_timeout_ms_);
  }

  bool sendCommand(const std::string & raw_cmd, std::string * reply_out = nullptr, int timeout_ms = 250)
  {
    const std::string cmd = trimAndUpper(raw_cmd);
    if (kValidCommands.find(cmd) == kValidCommands.end()) {
      RCLCPP_WARN(this->get_logger(), "Blocked non-ICD command: '%s'", raw_cmd.c_str());
      if (reply_out) {
        *reply_out = "ERR INVALID_ICD_COMMAND";
      }
      return false;
    }

    if (!connected_.load()) {
      if (!auto_reconnect_ || !openSerialPort()) {
        if (reply_out) {
          *reply_out = "ERR PORT_DISCONNECTED";
        }
        return false;
      }
    }

    std::unique_lock<std::mutex> tx_lock(tx_mutex_);

    {
      std::lock_guard<std::mutex> rx_lock(rx_mutex_);
      rx_queue_.clear();
    }

    const std::string wire_frame = cmd + "\n";
    {
      std::lock_guard<std::mutex> fd_lock(fd_mutex_);
      if (serial_fd_ < 0) {
        connected_.store(false);
        return false;
      }
      ssize_t written = ::write(serial_fd_, wire_frame.data(), wire_frame.size());
      if (written != static_cast<ssize_t>(wire_frame.size())) {
        RCLCPP_ERROR(this->get_logger(), "UART write error on %s: %s", serial_port_.c_str(), strerror(errno));
        ::close(serial_fd_);
        serial_fd_ = -1;
        connected_.store(false);
        if (reply_out) {
          *reply_out = "ERR WRITE_FAILED";
        }
        return false;
      }
      tcdrain(serial_fd_);
    }

    if (cmd == "ESTOP") {
      estop_active_.store(true);
      drill_state_ = "STOPPED";
      axis1_state_ = "STOPPED";
      axis2_state_ = "STOPPED";
    } else if (cmd == "WATCH ON") {
      watchdog_enabled_.store(true);
    } else if (cmd == "WATCH OFF") {
      watchdog_enabled_.store(false);
    }

    std::unique_lock<std::mutex> rx_lock(rx_mutex_);
    bool got_reply = rx_cv_.wait_for(
      rx_lock,
      std::chrono::milliseconds(timeout_ms),
      [this]() { return !rx_queue_.empty() || !running_.load(); });

    if (got_reply && !rx_queue_.empty()) {
      std::string line = rx_queue_.front();
      rx_queue_.pop_front();
      if (reply_out) {
        *reply_out = line;
      }
      return line.rfind("ERR", 0) != 0;
    }

    if (reply_out) {
      *reply_out = "ERR TIMEOUT";
    }
    return false;
  }

  void serialReadLoop()
  {
    std::string line_buffer;
    char buf[256];

    while (running_.load()) {
      int fd = -1;
      {
        std::lock_guard<std::mutex> lock(fd_mutex_);
        fd = serial_fd_;
      }

      if (fd < 0) {
        std::this_thread::sleep_for(50ms);
        continue;
      }

      struct pollfd pfd;
      pfd.fd = fd;
      pfd.events = POLLIN;
      int ret = ::poll(&pfd, 1, 50);

      if (ret > 0 && (pfd.revents & POLLIN)) {
        ssize_t n = ::read(fd, buf, sizeof(buf));
        if (n > 0) {
          for (ssize_t i = 0; i < n; ++i) {
            char c = buf[i];
            if (c == '\r') {
              continue;
            }
            if (c == '\n') {
              if (!line_buffer.empty()) {
                processIncomingLine(line_buffer);
                line_buffer.clear();
              }
            } else {
              line_buffer.push_back(c);
            }
          }
        } else if (n == 0 || (n < 0 && errno != EAGAIN && errno != EWOULDBLOCK)) {
          RCLCPP_WARN(this->get_logger(), "UART connection lost on %s", serial_port_.c_str());
          closeSerialPort();
          line_buffer.clear();
        }
      }
    }
  }

  void processIncomingLine(const std::string & line)
  {
    std_msgs::msg::String raw_msg;
    raw_msg.data = line;
    raw_rx_pub_->publish(raw_msg);

    {
      std::lock_guard<std::mutex> state_lock(state_mutex_);
      last_response_ = line;

      if (line.rfind("STATUS", 0) == 0) {
        parseKeyValueTokens(line);
      } else if (line.rfind("LIMITS", 0) == 0) {
        parseLimitsTokens(line);
      } else if (
        line.find("ERR LOCKED") != std::string::npos ||
        (line.find("ESTOP") != std::string::npos && line.find("ESTOP=0") == std::string::npos))
      {
        estop_active_.store(true);
        drill_state_ = "STOPPED";
        axis1_state_ = "STOPPED";
        axis2_state_ = "STOPPED";
      } else if (line.rfind("OK ", 0) == 0) {
        updateStateFromAck(line.substr(3));
      } else if (line == "RESET OK" || line == "UNLOCKED") {
        estop_active_.store(false);
      }
    }

    {
      std::lock_guard<std::mutex> rx_lock(rx_mutex_);
      rx_queue_.push_back(line);
    }
    rx_cv_.notify_one();
  }

  void updateStateFromAck(const std::string & ack_cmd)
  {
    if (ack_cmd == "BTS START" || ack_cmd == "RESET") {
      estop_active_.store(false);
    } else if (ack_cmd == "BTS FORWARD") {
      drill_state_ = "FORWARD";
    } else if (ack_cmd == "BTS REVERSE") {
      drill_state_ = "REVERSE";
    } else if (ack_cmd == "BTS STOP") {
      drill_state_ = "STOPPED";
    } else if (ack_cmd == "AXIS1 UP") {
      axis1_state_ = "UP";
    } else if (ack_cmd == "AXIS1 DOWN") {
      axis1_state_ = "DOWN";
    } else if (ack_cmd == "AXIS1 STOP") {
      axis1_state_ = "STOPPED";
    } else if (ack_cmd == "AXIS2 UP") {
      axis2_state_ = "UP";
    } else if (ack_cmd == "AXIS2 DOWN") {
      axis2_state_ = "DOWN";
    } else if (ack_cmd == "AXIS2 STOP") {
      axis2_state_ = "STOPPED";
    } else if (ack_cmd == "STOP") {
      drill_state_ = "STOPPED";
      axis1_state_ = "STOPPED";
      axis2_state_ = "STOPPED";
    } else if (ack_cmd == "ESTOP") {
      estop_active_.store(true);
      drill_state_ = "STOPPED";
      axis1_state_ = "STOPPED";
      axis2_state_ = "STOPPED";
    } else if (ack_cmd == "WATCH ON") {
      watchdog_enabled_.store(true);
    } else if (ack_cmd == "WATCH OFF") {
      watchdog_enabled_.store(false);
    }
  }

  void parseKeyValueTokens(const std::string & line)
  {
    std::istringstream iss(line);
    std::string token;
    while (iss >> token) {
      auto eq = token.find('=');
      if (eq == std::string::npos) continue;
      std::string key = token.substr(0, eq);
      std::string val = token.substr(eq + 1);
      if (key == "DRILL") drill_state_ = val;
      else if (key == "AXIS1") axis1_state_ = val;
      else if (key == "AXIS2") axis2_state_ = val;
      else if (key == "ESTOP") estop_active_.store(val == "1" || val == "TRUE");
      else if (key == "WATCH") watchdog_enabled_.store(val == "1" || val == "TRUE");
    }
  }

  void parseLimitsTokens(const std::string & line)
  {
    std::istringstream iss(line);
    std::string token;
    while (iss >> token) {
      auto eq = token.find('=');
      if (eq == std::string::npos) continue;
      std::string key = token.substr(0, eq);
      std::string val = token.substr(eq + 1);
      bool active = (val == "1" || val == "TRUE");
      if (key == "A1_TOP") axis1_limit_top_ = active;
      else if (key == "A1_BOT") axis1_limit_bottom_ = active;
      else if (key == "A2_TOP") axis2_limit_top_ = active;
      else if (key == "A2_BOT") axis2_limit_bottom_ = active;
    }
  }

  void onAsciiCommandMsg(const std_msgs::msg::String::SharedPtr msg)
  {
    std::string reply;
    if (!sendCommand(msg->data, &reply, command_timeout_ms_)) {
      RCLCPP_WARN(this->get_logger(), "Command '%s' failed -> %s", msg->data.c_str(), reply.c_str());
    }
  }

  void onSendRawCommandSrv(
    const std::shared_ptr<drill_control::srv::SendRawCommand::Request> request,
    std::shared_ptr<drill_control::srv::SendRawCommand::Response> response)
  {
    std::string reply;
    bool ok = sendCommand(request->command, &reply, command_timeout_ms_);
    response->success = ok;
    response->response = reply;
  }

  void onEstopSrv(
    const std::shared_ptr<std_srvs::srv::Trigger::Request>,
    std::shared_ptr<std_srvs::srv::Trigger::Response> response)
  {
    std::string reply;
    bool ok = sendCommand("ESTOP", &reply, command_timeout_ms_);
    response->success = ok;
    response->message = reply;
  }

  void onStopAllSrv(
    const std::shared_ptr<std_srvs::srv::Trigger::Request>,
    std::shared_ptr<std_srvs::srv::Trigger::Response> response)
  {
    std::string reply;
    bool ok = sendCommand("STOP", &reply, command_timeout_ms_);
    response->success = ok;
    response->message = reply;
  }

  void onPingTimer()
  {
    if (!connected_.load()) {
      if (auto_reconnect_ && openSerialPort()) {
        initializeController();
      }
      return;
    }
    std::string reply;
    if (!sendCommand("PING", &reply, command_timeout_ms_)) {
      RCLCPP_WARN_THROTTLE(this->get_logger(), *this->get_clock(), 2000, "PING heartbeat failed: %s", reply.c_str());
    }
  }

  void onTelemetryTimer()
  {
    if (connected_.load()) {
      std::string reply;
      sendCommand("STATUS", &reply, command_timeout_ms_);
      sendCommand("LIMITS", &reply, command_timeout_ms_);
    }

    drill_control::msg::DrillStatus status_msg;
    status_msg.header.stamp = this->now();
    status_msg.header.frame_id = "drill_base_link";
    status_msg.connected = connected_.load();
    status_msg.estop_active = estop_active_.load();
    status_msg.watchdog_enabled = watchdog_enabled_.load();

    {
      std::lock_guard<std::mutex> lock(state_mutex_);
      status_msg.drill_state = drill_state_;
      status_msg.axis1_state = axis1_state_;
      status_msg.axis2_state = axis2_state_;
      status_msg.axis1_limit_top = axis1_limit_top_;
      status_msg.axis1_limit_bottom = axis1_limit_bottom_;
      status_msg.axis2_limit_top = axis2_limit_top_;
      status_msg.axis2_limit_bottom = axis2_limit_bottom_;
      status_msg.last_response = last_response_;
    }

    status_pub_->publish(status_msg);
  }

  rclcpp_action::GoalResponse handleGoal(
    const rclcpp_action::GoalUUID &,
    std::shared_ptr<const DrillCycle::Goal> goal)
  {
    if (!connected_.load() || estop_active_.load()) {
      RCLCPP_WARN(this->get_logger(), "Rejecting DrillCycle goal: disconnected or ESTOP/LOCKED active.");
      return rclcpp_action::GoalResponse::REJECT;
    }
    if (goal->feed_duration_sec <= 0.0f || goal->retract_duration_sec <= 0.0f) {
      return rclcpp_action::GoalResponse::REJECT;
    }
    return rclcpp_action::GoalResponse::ACCEPT_AND_EXECUTE;
  }

  rclcpp_action::CancelResponse handleCancel(const std::shared_ptr<GoalHandleDrillCycle>)
  {
    RCLCPP_INFO(this->get_logger(), "Received DrillCycle cancel request -> stopping actuators.");
    std::string reply;
    sendCommand("STOP", &reply, command_timeout_ms_);
    return rclcpp_action::CancelResponse::ACCEPT;
  }

  void handleAccepted(const std::shared_ptr<GoalHandleDrillCycle> goal_handle)
  {
    std::thread{std::bind(&DrillDriverNode::executeCycle, this, std::placeholders::_1), goal_handle}.detach();
  }

  bool waitPhaseWithSafety(
    const std::shared_ptr<GoalHandleDrillCycle> & goal_handle,
    const std::string & phase_name,
    float duration_sec,
    const rclcpp::Time & cycle_start,
    bool check_bottom_limit,
    bool check_top_limit,
    bool use_axis2)
  {
    auto feedback = std::make_shared<DrillCycle::Feedback>();
    const auto phase_start = this->now();
    rclcpp::Rate rate(20.0);

    while (rclcpp::ok()) {
      if (goal_handle->is_canceling() || estop_active_.load() || !connected_.load()) {
        std::string reply;
        sendCommand("STOP", &reply, command_timeout_ms_);
        return false;
      }

      {
        std::lock_guard<std::mutex> lock(state_mutex_);
        if (check_bottom_limit && ((!use_axis2 && axis1_limit_bottom_) || (use_axis2 && axis2_limit_bottom_))) {
          RCLCPP_INFO(this->get_logger(), "Bottom limit switch reached during %s.", phase_name.c_str());
          break;
        }
        if (check_top_limit && ((!use_axis2 && axis1_limit_top_) || (use_axis2 && axis2_limit_top_))) {
          RCLCPP_INFO(this->get_logger(), "Top limit switch reached during %s.", phase_name.c_str());
          break;
        }
      }

      double phase_elapsed = (this->now() - phase_start).seconds();
      if (phase_elapsed >= static_cast<double>(duration_sec)) {
        break;
      }

      feedback->current_phase = phase_name;
      feedback->elapsed_sec = static_cast<float>((this->now() - cycle_start).seconds());
      goal_handle->publish_feedback(feedback);
      rate.sleep();
    }
    return true;
  }

  void executeCycle(const std::shared_ptr<GoalHandleDrillCycle> goal_handle)
  {
    const auto goal = goal_handle->get_goal();
    auto result = std::make_shared<DrillCycle::Result>();
    const auto cycle_start = this->now();
    std::string reply;

    const std::string axis_down = goal->use_axis2 ? "AXIS2 DOWN" : "AXIS1 DOWN";
    const std::string axis_up = goal->use_axis2 ? "AXIS2 UP" : "AXIS1 UP";
    const std::string axis_stop = goal->use_axis2 ? "AXIS2 STOP" : "AXIS1 STOP";

    if (!sendCommand("BTS START", &reply, command_timeout_ms_) ||
        !sendCommand("BTS FORWARD", &reply, command_timeout_ms_))
    {
      sendCommand("STOP", &reply, command_timeout_ms_);
      result->success = false;
      result->message = "Failed to start drill motor: " + reply;
      goal_handle->abort(result);
      return;
    }

    if (!sendCommand(axis_down, &reply, command_timeout_ms_)) {
      sendCommand("STOP", &reply, command_timeout_ms_);
      result->success = false;
      result->message = "Failed to start feed axis: " + reply;
      goal_handle->abort(result);
      return;
    }

    if (!waitPhaseWithSafety(goal_handle, "FEED_DOWN", goal->feed_duration_sec, cycle_start, true, false, goal->use_axis2)) {
      result->success = false;
      result->message = "Cycle aborted or canceled during FEED_DOWN";
      if (goal_handle->is_canceling()) goal_handle->canceled(result);
      else goal_handle->abort(result);
      return;
    }
    sendCommand(axis_stop, &reply, command_timeout_ms_);

    sendCommand("BTS REVERSE", &reply, command_timeout_ms_);
    if (!sendCommand(axis_up, &reply, command_timeout_ms_)) {
      sendCommand("STOP", &reply, command_timeout_ms_);
      result->success = false;
      result->message = "Failed to start retract axis: " + reply;
      goal_handle->abort(result);
      return;
    }

    if (!waitPhaseWithSafety(goal_handle, "RETRACT_UP", goal->retract_duration_sec, cycle_start, false, true, goal->use_axis2)) {
      result->success = false;
      result->message = "Cycle aborted or canceled during RETRACT_UP";
      if (goal_handle->is_canceling()) goal_handle->canceled(result);
      else goal_handle->abort(result);
      return;
    }

    sendCommand(axis_stop, &reply, command_timeout_ms_);
    sendCommand("BTS STOP", &reply, command_timeout_ms_);

    result->success = true;
    result->message = "DrillCycle completed safely.";
    goal_handle->succeed(result);
  }

  std::string serial_port_;
  int baud_rate_;
  int command_timeout_ms_;
  int ping_interval_ms_;
  double telemetry_rate_hz_;
  bool enable_watchdog_on_start_;
  bool auto_reconnect_;

  int serial_fd_;
  std::mutex fd_mutex_;
  std::mutex tx_mutex_;
  std::mutex rx_mutex_;
  std::mutex state_mutex_;
  std::condition_variable rx_cv_;
  std::deque<std::string> rx_queue_;

  std::atomic<bool> running_;
  std::atomic<bool> connected_;
  std::atomic<bool> estop_active_;
  std::atomic<bool> watchdog_enabled_;

  std::string drill_state_;
  std::string axis1_state_;
  std::string axis2_state_;
  bool axis1_limit_top_;
  bool axis1_limit_bottom_;
  bool axis2_limit_top_;
  bool axis2_limit_bottom_;
  std::string last_response_;

  std::thread rx_thread_;
  rclcpp::Publisher<drill_control::msg::DrillStatus>::SharedPtr status_pub_;
  rclcpp::Publisher<std_msgs::msg::String>::SharedPtr raw_rx_pub_;
  rclcpp::Subscription<std_msgs::msg::String>::SharedPtr cmd_sub_;
  rclcpp::Service<drill_control::srv::SendRawCommand>::SharedPtr raw_cmd_srv_;
  rclcpp::Service<std_srvs::srv::Trigger>::SharedPtr estop_srv_;
  rclcpp::Service<std_srvs::srv::Trigger>::SharedPtr stop_all_srv_;
  rclcpp_action::Server<DrillCycle>::SharedPtr action_server_;
  rclcpp::TimerBase::SharedPtr ping_timer_;
  rclcpp::TimerBase::SharedPtr telemetry_timer_;
};

}  // namespace drill_control

int main(int argc, char ** argv)
{
  rclcpp::init(argc, argv);
  auto node = std::make_shared<drill_control::DrillDriverNode>();
  rclcpp::spin(node);
  rclcpp::shutdown();
  return 0;
}
