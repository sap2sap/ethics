#pragma once

#include <string>

namespace wm {

struct ServerOptions {
    std::string config_path;
    std::string socket_name;
};

bool server_start(const ServerOptions& options);
int server_run();
void server_stop();
void server_shutdown();
bool server_active();

} // namespace wm
