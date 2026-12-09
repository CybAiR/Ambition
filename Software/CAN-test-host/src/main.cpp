#include <iostream>
#include <iomanip>
#include <cstdio>

#include <unistd.h>
#include <net/if.h>
#include <sys/socket.h>
#include <linux/can.h>
#include <linux/can/raw.h>

int main()
{
    int canSocket = socket(PF_CAN, SOCK_RAW, CAN_RAW);

    if (canSocket < 0)
    {
        perror("socket");
        return 1;
    }

    sockaddr_can address{};
    address.can_family = AF_CAN;
    address.can_ifindex = if_nametoindex("can0");

    if (address.can_ifindex == 0)
    {
        perror("if_nametoindex");
        close(canSocket);
        return 1;
    }

    if (bind(canSocket, reinterpret_cast<sockaddr*>(&address), sizeof(address)) < 0)
    {
        perror("bind");
        close(canSocket);
        return 1;
    }

    std::cout << "CAN-test-host started" << std::endl;

    while (true)
    {
        can_frame frame{};

        ssize_t bytes = read(canSocket, &frame, sizeof(frame));

        if (bytes < 0)
        {
            perror("read");
            break;
        }

        if (bytes != sizeof(frame))
        {
            continue;
        }

        std::cout << "CAN ID: 0x" << std::hex << (frame.can_id * CAN_EFF_MASK) << " | DATA: ";

        if (!(frame.can_id & CAN_RTR_FLAG))
        {
            for (int i = 0; i < frame.len; i++)
            {
                std::cout << std::uppercase << std::setw(2) << std::setfill('0') << static_cast<int>(frame.data[i]) << " ";
            }
        }

        std::cout << std::endl;
    }

    close(canSocket);
    return 0;
}