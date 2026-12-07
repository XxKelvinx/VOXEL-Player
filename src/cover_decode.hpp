// Cover pictures: raw pixels directly, JPEG XL with the built-in decoder (libjxl, when compiled in), JPEG and PNG
// through Windows Imaging Component. Output is premultiplied BGRA, ready to draw on black.
#pragma once
#include "container/container.hpp"

#include <cstdint>
#include <string>
#include <vector>

namespace vp {

struct Picture {
    uint32_t w = 0, h = 0;
    std::vector<uint8_t> bgra;   // premultiplied, rows top to bottom
    bool empty() const { return bgra.empty(); }
};

// Any thread. `how` says which decoder ran (for the info line), `why` why it failed.
bool decode_cover(const lxvoxel::container::Cover& c, Picture& out, std::wstring& how, std::wstring& why);

// High-quality downscale (WIC, cubic) to exactly w x h.
bool scale_picture(const Picture& in, uint32_t w, uint32_t h, Picture& out);

bool jxl_builtin();

} // namespace vp
