#pragma once

#include <string>
#include <string_view>

#include "wm/core/action.hpp"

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
bool server_dispatch_action(const ParsedAction& action);
bool server_dispatch_action_text(std::string_view text);

} // namespace wm
