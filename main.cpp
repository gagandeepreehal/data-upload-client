#include "client/client.h"
#include "network/monitor.h"

#include <exception>
#include <iostream>

int main(int argc, char** argv) {
    data_upload::install_signal_handlers();
    try {
        const auto config = data_upload::parse_arguments(argc, argv);
        if (config.help) {
            std::cout << data_upload::usage();
            return 0;
        }
        const auto result = data_upload::run(config);
        return data_upload::interrupted() ? 130 : result;
    } catch (const std::exception& error) {
        if (data_upload::interrupted()) return 130;
        std::cerr << "data-upload: " << error.what() << '\n';
        return 1;
    }
}
