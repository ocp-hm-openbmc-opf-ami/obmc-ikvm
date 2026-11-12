#include "kvm_dbus-interface.hpp"
#include "kvm_dbus-monitor.hpp"

#include <iostream>

int main(int argc, char* argv[])
{
    uint8_t instanceId = 0;

    for (int index = 1; index < argc; ++index)
    {
        const std::string arg = argv[index];

        if ((arg == "-i" || arg == "--instance") && index + 1 < argc)
        {
            const std::string val = argv[++index];
            if (val == "0")
            {
                instanceId = 0;
            }
            else if (val == "1")
            {
                instanceId = 1;
            }
            else
            {
                std::cerr << "Invalid instance id: " << val
                          << " (allowed: 0 or 1)" << std::endl;
                return 1;
            }
        }
    }

    kvmDbus::configureDbusInstance(instanceId);

    boost::asio::io_context ioc;
    auto conn = std::make_shared<sdbusplus::asio::connection>(ioc);
    conn->request_name(kvmDbus::ServiceName.c_str());
    sdbusplus::asio::object_server objServer(conn);

    kvmDbus::Interface interface(objServer);
    interface.initialize();

    kvmDbus::Monitor monitor;
    monitor.initialize(conn);

    ioc.run();

    return 0;
}
