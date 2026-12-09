#include <string>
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

    can_frame receive();

private:
    int socketFd_ = -1;
};