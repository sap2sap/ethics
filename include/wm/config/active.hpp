#pragma once

#include <memory>

#include "wm/config/config.hpp"

namespace wm {

std::shared_ptr<const Config> config_active();
void config_swap(std::shared_ptr<const Config> next);

} // namespace wm
