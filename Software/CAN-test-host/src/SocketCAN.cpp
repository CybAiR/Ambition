#include "SocketCAN.hpp"

#include <cerrno>
#include <system_error>

#include <unistd.h>
#include <net/if.h>
#include <sys/socket.h>
#include <linux/can/raw.h>

SocketCAN::~SocketCAN()
{
    close();
}

void SocketCAN::open(const std::string& interface)
{
    close();

    socketFd_ = socket(PF_CAN, SOCK_RAW, CAN_RAW);

    if (socketFd_ < 0)
    {
        throw std::system_error(errno, std::generic_category(), "socket");
    }

    sockaddr_can address{};

    address.can_family = AF_CAN;
    address.can_ifindex = if_nametoindex(interface.c_str());

    if (address.can_ifindex == 0)
    {
        int error = errno;
        close();

        throw std::system_error(error, std::generic_category(), "interface");
    }

    if (bind(socketFd_, reinterpret_cast<sockaddr*>(&address), sizeof(address)) < 0)
    {
        int error = errno;
        close();

        throw std::system_error(error, std::generic_category(), "bind");
    }
}

void SocketCAN::close()
{
    if (socketFd_ >= 0)
    {
        ::close(socketFd_);
        socketFd_ = -1;
    }
}

can_frame SocketCAN::receive()
{
    can_frame frame{};

    ssize_t bytes = read(socketFd_, &frame, sizeof(frame));

    if (bytes < 0)
    {
        throw std::system_error(errno, std::generic_category(), "read");
    }

    if (bytes != sizeof(frame))
    {
        throw std::system_error(EIO, std::generic_category(), "CAN frame");
    }

    return frame;
}