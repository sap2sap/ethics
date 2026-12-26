#include "wm/config/active.hpp"

#include <mutex>
#include <utility>

namespace wm {

namespace {

struct Holder {
    std::mutex mutex;
    std::shared_ptr<const Config> value;

    Holder() : value(std::make_shared<const Config>(default_config())) {}
};

Holder& holder() {
    static Holder instance;
    return instance;
}

} // namespace

std::shared_ptr<const Config> config_active() {
    Holder& h = holder();
    std::lock_guard<std::mutex> lock(h.mutex);
    return h.value;
}

void config_swap(std::shared_ptr<const Config> next) {
    if (!next) {
        return;
    }
    Holder& h = holder();
    std::shared_ptr<const Config> previous;
    {
        std::lock_guard<std::mutex> lock(h.mutex);
        previous = std::move(h.value);
        h.value = std::move(next);
    }
}

} // namespace wm
