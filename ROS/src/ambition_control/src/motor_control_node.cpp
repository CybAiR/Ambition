#include "rclcpp/rclcpp.hpp"
#include <geometry_msgs/msg/twist.hpp>

#include "candle_ros2/srv/add_devices.hpp"
#include "candle_ros2/srv/generic.hpp"
#include "candle_ros2/srv/set_mode.hpp"

#include "candle_ros2/msg/motion_cmd.hpp"
#include "candle_ros2/msg/velocity_pid_cmd.hpp"

#include <atomic>
#include <cmath>
#include <csignal>
#include <cstdlib>
#include <thread>

namespace
{
    std::atomic<bool> g_stop_requested{false};

    void onStopSignal(int)
    {
        g_stop_requested = true;
    }

    bool stopRequested()
    {
        return g_stop_requested || !rclcpp::ok();
    }
}  // namespace

class MotorControlNode : public rclcpp::Node
{
  public:
    MotorControlNode() : Node("motor_control_node")
    {
        using namespace std::chrono_literals;
        using std::placeholders::_1;

        this->declare_parameter<double>("kv", 1);
        this->declare_parameter<double>("kw", 1);
        this->declare_parameter<double>("v_max", 10);
        this->declare_parameter<double>("wheel_base", 10);
        this->declare_parameter<double>("wheel_radius", 0.105);
        this->declare_parameter<std::vector<int64_t>>("device_ids", {509, 510, 511, 512});
        this->declare_parameter<double>("max_torque", 9.0);
        this->declare_parameter<double>("vel_pid_kp", 0.35);
        this->declare_parameter<double>("vel_pid_ki", 0.5);
        this->declare_parameter<double>("vel_pid_kd", 0.0);
        this->declare_parameter<double>("vel_pid_windup", 1.5);

        kv_             = this->get_parameter("kv").as_double();
        kw_             = this->get_parameter("kw").as_double();
        v_max_          = this->get_parameter("v_max").as_double();
        wheel_base_     = this->get_parameter("wheel_base").as_double();
        wheel_radius_   = this->get_parameter("wheel_radius").as_double();
        max_torque_     = this->get_parameter("max_torque").as_double();
        vel_pid_kp_     = this->get_parameter("vel_pid_kp").as_double();
        vel_pid_ki_     = this->get_parameter("vel_pid_ki").as_double();
        vel_pid_kd_     = this->get_parameter("vel_pid_kd").as_double();
        vel_pid_windup_ = this->get_parameter("vel_pid_windup").as_double();
        auto tmp_vec    = this->get_parameter("device_ids").as_integer_array();

        if (tmp_vec.size() != 4)
        {
            RCLCPP_ERROR(this->get_logger(), "Wrong number of device ids");
            return;
        }

        device_ids_ = std::vector<uint16_t>(tmp_vec.begin(), tmp_vec.end());

        pAdd_devices_client_ = create_client<candle_ros2::srv::AddDevices>("/md/add_mds");
        pEnable_client_      = create_client<candle_ros2::srv::Generic>("/md/enable");
        pDisable_client_     = create_client<candle_ros2::srv::Generic>("/md/disable");
        pSetMode_client_     = create_client<candle_ros2::srv::SetMode>("/md/set_mode");

        pMotion_publisher_ =
            this->create_publisher<candle_ros2::msg::MotionCmd>("/md/motion_command", 10);
        pVelocityPid_publisher_ =
            this->create_publisher<candle_ros2::msg::VelocityPidCmd>("/md/velocity_command", 10);

        pCmdVel_subscriber_ = this->create_subscription<geometry_msgs::msg::Twist>(
            "/cmd_vel", 10, std::bind(&MotorControlNode::cmdVelCallback, this, _1));

        pClock_            = this->get_clock();
        last_cmd_vel_time_ = pClock_->now();

        pWatchdog_timer_ =
            this->create_wall_timer(100ms, std::bind(&MotorControlNode::watchdogCallback, this));
    };

    ~MotorControlNode() = default;

    [[nodiscard]] bool init()
    {
        if (!std::isfinite(max_torque_) || max_torque_ <= 0.0 || max_torque_ > kPeakTorque)
        {
            RCLCPP_ERROR(this->get_logger(),
                         "max_torque %.2f Nm is outside (0, %.1f] Nm",
                         max_torque_,
                         kPeakTorque);
            return false;
        }

        for (double gain : {vel_pid_kp_, vel_pid_ki_, vel_pid_kd_, vel_pid_windup_})
        {
            if (!std::isfinite(gain) || gain < 0.0)
            {
                RCLCPP_ERROR(
                    this->get_logger(),
                    "vel_pid_kp/ki/kd/windup must be finite and >= 0, got %.3f/%.3f/%.3f/%.3f",
                    vel_pid_kp_,
                    vel_pid_ki_,
                    vel_pid_kd_,
                    vel_pid_windup_);
                return false;
            }
        }

        // addDevice
        {
            while (!pAdd_devices_client_->wait_for_service(std::chrono::seconds(1)))
            {
                if (stopRequested())
                {
                    RCLCPP_ERROR(this->get_logger(), "Interrupted while waiting for service");
                    return false;
                }

                RCLCPP_INFO(this->get_logger(), "Waiting for /md/add_mds service...");
            }

            auto request        = std::make_shared<candle_ros2::srv::AddDevices::Request>();
            request->device_ids = device_ids_;

            auto future = pAdd_devices_client_->async_send_request(request);
            auto result = waitForResponse(future);

            if (result != rclcpp::FutureReturnCode::SUCCESS)
            {
                RCLCPP_ERROR(this->get_logger(), "Service call failed");
                return false;
            }

            auto response = future.get();

            bool all_ok = true;
            for (size_t i = 0; i < response->success.size(); ++i)
                if (!response->success[i])
                {
                    all_ok = false;
                    RCLCPP_ERROR(
                        this->get_logger(), "Failed to add motor %d", request->device_ids[i]);
                }

            if (!all_ok)
            {
                RCLCPP_ERROR(this->get_logger(), "Motor initialization failed");
                return false;
            }

            RCLCPP_INFO(this->get_logger(), "Added motors successfully");
        }

        // enable
        {
            while (!pEnable_client_->wait_for_service(std::chrono::seconds(1)))
            {
                if (stopRequested())
                {
                    RCLCPP_ERROR(this->get_logger(), "Interrupted while waiting for service");
                    return false;
                }

                RCLCPP_INFO(this->get_logger(), "Waiting for /md/enable service...");
            }

            auto request        = std::make_shared<candle_ros2::srv::Generic::Request>();
            request->device_ids = device_ids_;

            enable_sent_ = true;
            auto future  = pEnable_client_->async_send_request(request);
            auto result  = waitForResponse(future);

            if (result != rclcpp::FutureReturnCode::SUCCESS)
            {
                RCLCPP_ERROR(this->get_logger(), "Service call failed");
                return false;
            }

            auto response = future.get();

            bool all_ok = true;
            for (size_t i = 0; i < response->success.size(); ++i)
                if (!response->success[i])
                {
                    all_ok = false;
                    RCLCPP_ERROR(
                        this->get_logger(), "Failed to enable motor %d", request->device_ids[i]);
                }

            if (!all_ok)
            {
                RCLCPP_INFO(this->get_logger(), "Motor initialization failed");
                return false;
            }

            RCLCPP_INFO(this->get_logger(), "Enabled motors successfully");
        }

        // setMode
        {
            while (!pSetMode_client_->wait_for_service(std::chrono::seconds(1)))
            {
                if (stopRequested())
                {
                    RCLCPP_ERROR(this->get_logger(), "Interrupted while waiting for service");
                    return false;
                }

                RCLCPP_INFO(this->get_logger(), "Waiting for /md/set_mode service...");
            }

            auto request        = std::make_shared<candle_ros2::srv::SetMode::Request>();
            request->device_ids = device_ids_;
            request->mode       = {"VELOCITY_PID", "VELOCITY_PID", "VELOCITY_PID", "VELOCITY_PID"};

            auto future = pSetMode_client_->async_send_request(request);
            auto result = waitForResponse(future);

            if (result != rclcpp::FutureReturnCode::SUCCESS)
            {
                RCLCPP_ERROR(this->get_logger(), "Service call failed");
                return false;
            }

            auto response = future.get();

            bool all_ok = true;
            for (size_t i = 0; i < response->success.size(); ++i)
                if (!response->success[i])
                {
                    all_ok = false;
                    RCLCPP_ERROR(
                        this->get_logger(), "Failed set motor %d mode", request->device_ids[i]);
                }

            if (!all_ok)
            {
                RCLCPP_INFO(this->get_logger(), "Motor initialization failed");
                return false;
            }

            if (!sendTorqueLimit())
                return false;

            RCLCPP_INFO(this->get_logger(), "Motor initialization completed successfully");
            last_cmd_vel_time_ = pClock_->now();
            initialized_       = true;
            return true;
        }
    }

    void disableDrives()
    {
        if (!enable_sent_)
            return;

        publishZeroVelocity();

        // disable drives
        if (!pDisable_client_->wait_for_service(std::chrono::seconds(1)))
        {
            RCLCPP_INFO(this->get_logger(), "Disable service not available, skipping cleanup.");
            return;
        }

        auto request        = std::make_shared<candle_ros2::srv::Generic::Request>();
        request->device_ids = device_ids_;

        auto future = pDisable_client_->async_send_request(request);
        auto result =
            rclcpp::spin_until_future_complete(shared_from_this(), future, std::chrono::seconds(1));

        if (result != rclcpp::FutureReturnCode::SUCCESS)
        {
            RCLCPP_ERROR(this->get_logger(), "Disable service call failed");
            return;
        }

        auto response = future.get();

        bool all_ok = true;
        for (size_t i = 0; i < response->success.size(); ++i)
            if (!response->success[i])
            {
                all_ok = false;
                RCLCPP_ERROR(
                    this->get_logger(), "Failed to disable motor %d", request->device_ids[i]);
            }

        if (!all_ok)
        {
            RCLCPP_INFO(this->get_logger(), "Failed to disable motors");
            return;
        }

        RCLCPP_INFO(this->get_logger(), "Motors disabled successfully");
    }

  private:
    std::vector<uint16_t> device_ids_ = {509, 510, 511, 512};

    rclcpp::Client<candle_ros2::srv::AddDevices>::SharedPtr pAdd_devices_client_ = nullptr;
    rclcpp::Client<candle_ros2::srv::Generic>::SharedPtr    pEnable_client_      = nullptr;
    rclcpp::Client<candle_ros2::srv::Generic>::SharedPtr    pDisable_client_     = nullptr;
    rclcpp::Client<candle_ros2::srv::SetMode>::SharedPtr    pSetMode_client_     = nullptr;

    rclcpp::Publisher<candle_ros2::msg::MotionCmd>::SharedPtr      pMotion_publisher_ = nullptr;
    rclcpp::Publisher<candle_ros2::msg::VelocityPidCmd>::SharedPtr pVelocityPid_publisher_ =
        nullptr;
    rclcpp::Subscription<geometry_msgs::msg::Twist>::SharedPtr pCmdVel_subscriber_ = nullptr;

    rclcpp::TimerBase::SharedPtr pWatchdog_timer_ = nullptr;
    rclcpp::Clock::SharedPtr     pClock_          = nullptr;
    rclcpp::Time                 last_cmd_vel_time_{0};
    rclcpp::Duration             watchdog_timeout_{0, 500000000};

    double kv_           = 1.0;
    double kw_           = 1.0;
    float  v_max_        = 10.0;
    double wheel_base_   = 1;
    double wheel_radius_ = 0.105;

    static constexpr double kPeakTorque = 18.0;

    double max_torque_     = 9.0;
    double vel_pid_kp_     = 0.35;
    double vel_pid_ki_     = 0.5;
    double vel_pid_kd_     = 0.0;
    double vel_pid_windup_ = 1.5;

    bool enable_sent_ = false;
    bool initialized_ = false;

  private:
    template <typename FutureT>
    rclcpp::FutureReturnCode waitForResponse(FutureT& future)
    {
        while (!stopRequested())
        {
            auto result = rclcpp::spin_until_future_complete(
                shared_from_this(), future, std::chrono::milliseconds(100));
            if (result != rclcpp::FutureReturnCode::TIMEOUT)
                return result;
        }
        return rclcpp::FutureReturnCode::INTERRUPTED;
    }

    bool sendTorqueLimit()
    {
        for (int i = 0; i < 20 && pVelocityPid_publisher_->get_subscription_count() == 0; ++i)
        {
            if (stopRequested())
                return false;
            std::this_thread::sleep_for(std::chrono::milliseconds(100));
        }

        if (pVelocityPid_publisher_->get_subscription_count() == 0)
        {
            RCLCPP_ERROR(this->get_logger(),
                         "Nobody subscribes /md/velocity_command, torque limit not sent");
            return false;
        }

        candle_ros2::msg::Pid pid;
        pid.kp         = static_cast<float>(vel_pid_kp_);
        pid.ki         = static_cast<float>(vel_pid_ki_);
        pid.kd         = static_cast<float>(vel_pid_kd_);
        pid.i_windup   = static_cast<float>(vel_pid_windup_);
        pid.max_output = static_cast<float>(max_torque_);

        auto msg         = candle_ros2::msg::VelocityPidCmd();
        msg.device_ids   = device_ids_;
        msg.velocity_pid = std::vector<candle_ros2::msg::Pid>(device_ids_.size(), pid);
        pVelocityPid_publisher_->publish(msg);

        RCLCPP_INFO(this->get_logger(), "Torque limit set to %.2f Nm", max_torque_);
        return true;
    }

    void publishZeroVelocity()
    {
        auto pub_msg            = candle_ros2::msg::MotionCmd();
        pub_msg.device_ids      = std::vector<uint32_t>(device_ids_.begin(), device_ids_.end());
        pub_msg.target_position = {0.0, 0.0, 0.0, 0.0};
        pub_msg.target_torque   = {0.0, 0.0, 0.0, 0.0};
        pub_msg.target_velocity = {0.0, 0.0, 0.0, 0.0};

        pMotion_publisher_->publish(pub_msg);
    }

    void cmdVelCallback(const geometry_msgs::msg::Twist::SharedPtr msg)
    {
        if (!initialized_ || stopRequested())
            return;

        // update the timestamp
        last_cmd_vel_time_ = pClock_->now();

        double v = kv_ * msg->linear.x;
        double w = kw_ * msg->angular.z;

        float v_left  = (v - (wheel_base_ / 2.0) * w) / wheel_radius_;
        float v_right = (v + (wheel_base_ / 2.0) * w) / wheel_radius_;

        v_left  = std::clamp(v_left, -v_max_, v_max_);
        v_right = std::clamp(v_right, -v_max_, v_max_);

        auto pub_msg            = candle_ros2::msg::MotionCmd();
        pub_msg.device_ids      = std::vector<uint32_t>(device_ids_.begin(), device_ids_.end());
        pub_msg.target_position = {0.0, 0.0, 0.0, 0.0};
        pub_msg.target_torque   = {0.0, 0.0, 0.0, 0.0};
        pub_msg.target_velocity = {v_left, -v_right, v_left, -v_right};

        pMotion_publisher_->publish(pub_msg);
    }

    void watchdogCallback()
    {
        if ((pClock_->now() - last_cmd_vel_time_) < watchdog_timeout_)

            return;

        RCLCPP_WARN_THROTTLE(this->get_logger(),
                             *pClock_,
                             1000,
                             "Watchdog triggered: No cmd_vel received. Elapsed: %f, timeout %f",
                             (pClock_->now() - last_cmd_vel_time_).seconds(),
                             watchdog_timeout_.seconds());

        // stop motors
        publishZeroVelocity();
    }
};

int main(int argc, char* argv[])
{
    rclcpp::init(argc, argv, rclcpp::InitOptions(), rclcpp::SignalHandlerOptions::None);
    std::signal(SIGINT, onStopSignal);
    std::signal(SIGTERM, onStopSignal);

    auto node = std::make_shared<MotorControlNode>();

    // spin only when succesfully initialized
    const bool initialized = node->init();
    if (initialized)
    {
        rclcpp::executors::SingleThreadedExecutor executor;
        executor.add_node(node);
        while (!stopRequested())
            executor.spin_once(std::chrono::milliseconds(100));
        executor.remove_node(node);
    }

    node->disableDrives();

    rclcpp::shutdown();
    return (initialized || g_stop_requested) ? EXIT_SUCCESS : EXIT_FAILURE;
}