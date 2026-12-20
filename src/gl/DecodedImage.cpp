#include "gl/DecodedImage.h"

#include <iostream>
#include <stb_image.h>
#include <utility>

DecodedImage::DecodedImage(std::string path, unsigned char* pixels, int width, int height, int channels, bool flip,
                           ColorSpace colorSpace)
    : path_(std::move(path)), width_(width), height_(height), channels_(channels), flip_(flip), colorSpace_(colorSpace),
      pixels_(pixels)
{
}

DecodedImage DecodedImage::FromFile(const char* path, bool flip, ColorSpace colorSpace)
{
    stbi_set_flip_vertically_on_load_thread(flip);

    int width = 0, height = 0, channels = 0;
    unsigned char* pixels = stbi_load(path, &width, &height, &channels, 0);
    if (!pixels)
    {
        std::cerr << "Failed to load texture: " << path << std::endl;
    }
    return DecodedImage(path, pixels, width, height, channels, flip, colorSpace);
}

DecodedImage DecodedImage::FromEmbedded(const std::string& key, const unsigned char* data, int byteSize, bool flip,
                                        ColorSpace colorSpace)
{
    stbi_set_flip_vertically_on_load_thread(flip);

    int width = 0, height = 0, channels = 0;
    unsigned char* pixels = stbi_load_from_memory(data, byteSize, &width, &height, &channels, 0);
    if (!pixels)
    {
        std::cerr << "Failed to decode embedded texture: " << key << std::endl;
    }
    return DecodedImage(key, pixels, width, height, channels, flip, colorSpace);
}

DecodedImage::~DecodedImage()
{
    if (pixels_)
    {
        stbi_image_free(pixels_);
    }
}

/* これ以降ムーブの定義 */
DecodedImage::DecodedImage(DecodedImage&& other) noexcept
    : path_(std::move(other.path_)), width_(other.width_), height_(other.height_), channels_(other.channels_),
      flip_(other.flip_), colorSpace_(other.colorSpace_), pixels_(other.pixels_)
{
    other.pixels_ = nullptr;
}

DecodedImage& DecodedImage::operator=(DecodedImage&& other) noexcept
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
        flip_ = other.flip_;
        colorSpace_ = other.colorSpace_;
        pixels_ = other.pixels_;

        other.pixels_ = nullptr;
    }
    return *this;
}
