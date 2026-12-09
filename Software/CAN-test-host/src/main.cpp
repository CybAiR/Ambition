#include "SocketCAN.hpp"

#include <iostream>
#include <iomanip>
#include <chrono>
#include <thread>
#include <cstdint>
#include <exception>

int main()
{
    using namespace std::chrono;

    try
    {
        SocketCAN can;
        can.open("can0");

        std::cout << "CAN-test-host started\n";

        uint8_t sequence = 0;

        while (true)
        {
            can_frame ping{};

            ping.can_id = 0x100;
            ping.len = 1;
            ping.data[0] = sequence;

            std::cout << "TX PING | Seq: " << static_cast<int>(sequence) << std::endl;

            auto start = steady_clock::now();

            can.send(ping);

            bool received = false;

            auto deadline = start + milliseconds(1000);

            while (steady_clock::now() < deadline)
            {
                auto remaining = ceil<milliseconds>(deadline - steady_clock::now()).count();

                if (remaining <= 0)
                {
                    break;
                }

                auto frame = can.receiveFor(static_cast<int>(remaining));

                if (!frame)
                {
                    break;
                }

                if (frame->can_id == 0x101 && frame->len == 1 && frame->data[0] == sequence)
                {
                    auto end = steady_clock::now();

                    double rtt = duration<double, std::milli>(end - start).count();

                    std::cout << "RX PONG | Seq: " << static_cast<int>(sequence) << " | RTT: " << std::fixed << std::setprecision(3) << rtt << " ms" << std::endl;

                    received = true;
                    break;
                }
            }

            if (!received)
            {
                std::cout << "PONG timeout\n";
            }

            ++sequence;

            std::this_thread::sleep_for(seconds(1));
        }
    }
    catch (const std::exception& e)
    {
        std::cerr << "Error: " << e.what() << '\n';
        return 1;
    }

    return 0;
}