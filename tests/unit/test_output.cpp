#include "wm/core/output.hpp"

#include <iostream>
#include <string>
#include <vector>

namespace {

int g_failures = 0;

void check(bool condition, const char* expr, int line, const std::string& detail = {}) {
    if (condition) {
        return;
    }
    ++g_failures;
    std::cerr << "FAIL line " << line << ": " << expr;
    if (!detail.empty()) {
        std::cerr << " (" << detail << ")";
    }
    std::cerr << '\n';
}

#define CHECK(cond) check((cond), #cond, __LINE__)
#define CHECK_MSG(cond, msg) check((cond), #cond, __LINE__, (msg))

WmOutputInfo make_info(WmOutputId id, uint32_t width, uint32_t height, float scale,
                       uint32_t transform) {
    WmOutputInfo info{};
    info.id = id;
    info.width = width;
    info.height = height;
    info.scale = scale;
    info.transform = transform;
    return info;
}

void test_insert_and_find() {
    wm::OutputRegistry registry;
    CHECK(registry.entries.empty());

    const WmOutputId id = 42;
    wm::Output* inserted = wm::output_registry_upsert(registry, make_info(id, 1920, 1080, 1.5f, 3));
    CHECK(inserted != nullptr);
    CHECK(registry.entries.size() == 1);

    wm::Output* found = wm::output_registry_find(registry, id);
    CHECK(found != nullptr);
    CHECK(found == inserted);
    CHECK(found != nullptr && found->id == id);
    CHECK(found != nullptr && found->width == 1920);
    CHECK(found != nullptr && found->height == 1080);
    CHECK(found != nullptr && found->scale == 1.5f);
    CHECK(found != nullptr && found->transform == 3);

    const wm::OutputRegistry& const_registry = registry;
    const wm::Output* const_found = wm::output_registry_find(const_registry, id);
    CHECK(const_found != nullptr);
    CHECK(const_found == found);
}

void test_full_and_usable_area_mapping() {
    wm::OutputRegistry registry;
    WmOutputInfo info = make_info(7, 1280, 720, 2.0f, 1);
    info.name[0] = 'X';

    wm::Output* out = wm::output_registry_upsert(registry, info);
    CHECK(out != nullptr);
    if (out == nullptr) {
        return;
    }
    CHECK(out->full_area.x == 0.0);
    CHECK(out->full_area.y == 0.0);
    CHECK(out->full_area.width == 1280.0);
    CHECK(out->full_area.height == 720.0);
    CHECK(out->usable_area.x == 0.0);
    CHECK(out->usable_area.y == 0.0);
    CHECK(out->usable_area.width == 1280.0);
    CHECK(out->usable_area.height == 720.0);
}

void test_update_existing() {
    wm::OutputRegistry registry;
    wm::Output* first = wm::output_registry_upsert(registry, make_info(5, 1920, 1080, 1.0f, 0));
    CHECK(first != nullptr);
    if (first == nullptr) {
        return;
    }
    first->full_area.x = 16.0;
    first->full_area.y = 24.0;
    first->usable_area.x = 16.0;
    first->usable_area.y = 24.0;
    first->usable_area.width = 1904.0;
    first->usable_area.height = 1040.0;

    wm::Output* updated =
        wm::output_registry_upsert(registry, make_info(5, 2560, 1440, 1.25f, 6));
    CHECK(updated != nullptr);
    CHECK(updated == first);
    CHECK(registry.entries.size() == 1);

    CHECK(updated != nullptr && updated->id == 5);
    CHECK(updated != nullptr && updated->width == 2560);
    CHECK(updated != nullptr && updated->height == 1440);
    CHECK(updated != nullptr && updated->scale == 1.25f);
    CHECK(updated != nullptr && updated->transform == 6);

    CHECK(updated != nullptr && updated->full_area.x == 16.0);
    CHECK(updated != nullptr && updated->full_area.y == 24.0);
    CHECK(updated != nullptr && updated->full_area.width == 2560.0);
    CHECK(updated != nullptr && updated->full_area.height == 1440.0);

    CHECK(updated != nullptr && updated->usable_area.x == 16.0);
    CHECK(updated != nullptr && updated->usable_area.y == 24.0);
    CHECK(updated != nullptr && updated->usable_area.width == 1904.0);
    CHECK(updated != nullptr && updated->usable_area.height == 1040.0);
}

void test_find_missing() {
    wm::OutputRegistry registry;
    CHECK(wm::output_registry_find(registry, 99) == nullptr);

    wm::output_registry_upsert(registry, make_info(1, 800, 600, 1.0f, 0));
    wm::Output* missing = wm::output_registry_find(registry, 99);
    CHECK(missing == nullptr);

    const wm::OutputRegistry& const_registry = registry;
    CHECK(wm::output_registry_find(const_registry, 99) == nullptr);
}

void test_remove_and_order() {
    wm::OutputRegistry registry;
    wm::output_registry_upsert(registry, make_info(10, 1000, 700, 1.0f, 0));
    wm::output_registry_upsert(registry, make_info(20, 1200, 800, 1.5f, 1));
    wm::output_registry_upsert(registry, make_info(30, 1400, 900, 2.0f, 2));
    CHECK(registry.entries.size() == 3);

    CHECK(wm::output_registry_remove(registry, 999) == false);
    CHECK(registry.entries.size() == 3);

    CHECK(wm::output_registry_remove(registry, 20) == true);
    CHECK(registry.entries.size() == 2);
    CHECK(wm::output_registry_find(registry, 20) == nullptr);
    CHECK(wm::output_registry_find(registry, 10) != nullptr);
    CHECK(wm::output_registry_find(registry, 30) != nullptr);
    CHECK(registry.entries[0].id == 10);
    CHECK(registry.entries[1].id == 30);

    CHECK(wm::output_registry_remove(registry, 20) == false);
    CHECK(registry.entries.size() == 2);

    CHECK(wm::output_registry_remove(registry, 10) == true);
    CHECK(registry.entries.size() == 1);
    CHECK(registry.entries[0].id == 30);

    CHECK(wm::output_registry_remove(registry, 30) == true);
    CHECK(registry.entries.empty());
    CHECK(wm::output_registry_remove(registry, 30) == false);
}

} // namespace

int main() {
    test_insert_and_find();
    test_full_and_usable_area_mapping();
    test_update_existing();
    test_find_missing();
    test_remove_and_order();

    if (g_failures != 0) {
        std::cerr << g_failures << " check(s) failed\n";
        return 1;
    }
    std::cout << "all output tests passed\n";
    return 0;
}
