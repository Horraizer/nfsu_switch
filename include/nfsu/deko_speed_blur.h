#pragma once

namespace nfsu {
// The effect does not require antialiasing or a scaled scene. Both native
// swap images and separate single-sample scene images are texture sources.
inline bool deko_speed_blur_enabled(bool presentation, bool race_environment,
                                    bool msaa, bool split, bool borrowed) noexcept {
    return presentation && race_environment && !msaa && !split && borrowed;
}

// Share the image selected for world rendering with the blur descriptors.
// This borrows an existing image; it never adds a full-resolution target.
template<class Image>
inline const Image& deko_single_sample_color(bool upscale, bool fxaa,
                                             const Image& scene, const Image& present) noexcept {
    return upscale || fxaa ? scene : present;
}
} // namespace nfsu
