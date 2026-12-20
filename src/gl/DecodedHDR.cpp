#include "gl/DecodedHDR.h"
#include <iostream>
#include <stb_image.h>
#include <utility>

DecodedHDR::DecodedHDR(std::string path, float* pixels, int width, int height, int channels)
    : path_(std::move(path)), width_(width), height_(height), channels_(channels), pixels_(pixels)
{
}

DecodedHDR DecodedHDR::FromFile(const char* path, bool flip)
{
    stbi_set_flip_vertically_on_load_thread(flip);

    int width = 0, height = 0, channels = 0;
    float* pixels = stbi_loadf(path, &width, &height, &channels, 0);
    if (!pixels)
    {
        std::cerr << "Failed to load texture: " << path << std::endl;
    }
    return DecodedHDR(path, pixels, width, height, channels);
}

DecodedHDR::~DecodedHDR()
{
    if (pixels_)
    {
        stbi_image_free(pixels_);
    }
}

/* これ以降ムーブの定義 */
DecodedHDR::DecodedHDR(DecodedHDR&& other) noexcept
    : path_(std::move(other.path_)), width_(other.width_), height_(other.height_), channels_(other.channels_),
      pixels_(other.pixels_)
{
    other.pixels_ = nullptr;
}

DecodedHDR& DecodedHDR::operator=(DecodedHDR&& other) noexcept
{
    if (this != &other)
    {
        if (pixels_)
        {
            stbi_image_free(pixels_);
        }
        path_ = std::move(other.path_);
        width_ = other.width_;
        height_ = other.height_;
        channels_ = other.channels_;
        pixels_ = other.pixels_;

        other.pixels_ = nullptr;
    }
    return *this;
}