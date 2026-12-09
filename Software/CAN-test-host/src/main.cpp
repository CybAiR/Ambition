#include "SocketCAN.hpp"

#include <iostream>
#include <iomanip>
#include <exception>

int main()
{
    try
    {
        SocketCAN can;

        can.open("can0");

        std::cout << "CAN-test-host started\n";

        while(true)
        {
            can_frame frame = can.receive();

            std::cout << "ID: 0x" << std::hex << (frame.can_id & CAN_EFF_MASK) << " | DATA: ";

            if (!(frame.can_id & CAN_RTR_FLAG))
            {
                for (int i = 0; i < frame.len; i++)
                {
                    std::cout << std::uppercase << std::setw(2) << std::setfill('0') << static_cast<int>(frame.data[i]) << " ";
                }
            }

            std::cout << std::endl;
        }
    }
    catch (const std::exception& e)
    {
        std::cerr << "Error: " << e.what() << '\n';
        return 1;
    }

    return 0;
}