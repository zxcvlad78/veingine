#pragma once
#include <stddef.h>
#include <stdint.h>
namespace veingine::examples::veinbash {
enum class ProfileBoundary : unsigned { start, shadow_end, color_end, post_end, ui_end, count };
struct ClientProfile {
    uint32_t query[unsigned(ProfileBoundary::count)]{};
    uint64_t *samples{};
    size_t capacity{}, count{};
};
bool profile_create(ClientProfile *,size_t frames);
void profile_destroy(ClientProfile *);
void profile_mark(const ClientProfile &,ProfileBoundary);
bool profile_collect(ClientProfile *);
void profile_report(ClientProfile *);
}
