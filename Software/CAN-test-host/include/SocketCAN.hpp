#pragma once

#include <string>
#include <optional>
#include <linux/can.h>

class SocketCAN
{
public:
    SocketCAN() = default;
    ~SocketCAN();

    SocketCAN(const SocketCAN&) = delete;
    SocketCAN& operator=(const SocketCAN&) = delete;

    void open(const std::string& interface);
    void close();

    void send(const can_frame& frame);

    can_frame receive();

    std::optional<can_frame> receiveFor(int timeoutMs);

private:
    int socketFd_ = -1;
};