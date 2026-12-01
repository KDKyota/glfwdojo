#include "gl/Texture.h"
#include <stb_image.h>
#include <glad/glad.h>
#include <iostream>

/// ピクセル列を GL_TEXTURE_2D としてアップロードする
void Texture::uploadPixels(unsigned char *pixels, int width, int height, int channels) {
    glBindTexture(GL_TEXTURE_2D, id_);

    const GLenum format = (channels == 4) ? GL_RGBA : GL_RGB;
    if (pixels) {
        // sRGB 復号の対象は RGB のみで アルファはリニアのまま（window.png の閾値判定が依存）
        const GLenum internalFormat = (colorSpace_ == ColorSpace::SRGB)
                                          ? ((channels == 4) ? GL_SRGB8_ALPHA8 : GL_SRGB8)
                                          : format;
        /*glPixelStorei(GL_UNPACK_ALIGNMENT, 1); // 今後 RGB のみの画像を使う場合はコメントアウトを解除*/
        glTexImage2D(GL_TEXTURE_2D, 0, internalFormat, width, height, 0, format, GL_UNSIGNED_BYTE, pixels);
        glGenerateMipmap(GL_TEXTURE_2D);
    }
    // RGBA は繰り返さない1枚絵 RGB はタイル状に繰り返すテクスチャという想定
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, format == GL_RGBA ? GL_CLAMP_TO_EDGE : GL_REPEAT);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, format == GL_RGBA ? GL_CLAMP_TO_EDGE : GL_REPEAT);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
}

Texture::Texture(const DecodedImage &decodedImage)
    : path_(decodedImage.Path()), flip_(decodedImage.Flip()), colorSpace_(decodedImage.GetColorSpace()), id_(0) {
    glGenTextures(1, &id_);
    uploadPixels(decodedImage.Pixels(), decodedImage.Width(), decodedImage.Height(), decodedImage.Channels());
}
Texture::Texture(const char *path, bool flip, ColorSpace colorSpace)
    : Texture(DecodedImage::FromFile(path, flip, colorSpace)) {}

Texture::Texture(const std::string &key, const unsigned char *data, int byteSize, bool flip, ColorSpace colorSpace)
    : Texture(DecodedImage::FromEmbedded(key, data, byteSize, flip, colorSpace)) {}

Texture::~Texture() {
    if (id_ != 0) {
        glDeleteTextures(1, &id_);
    }
}

Texture::Texture(Texture &&other) noexcept
    : id_(other.id_), path_(std::move(other.path_)), flip_(other.flip_), colorSpace_(other.colorSpace_) {
    other.id_ = 0;
}

Texture &Texture::operator=(Texture &&other) noexcept {
    if (this != &other) {
        glDeleteTextures(1, &id_);
        id_ = other.id_;
        path_ = std::move(other.path_);
        flip_ = other.flip_;
        colorSpace_ = other.colorSpace_;

        other.id_ = 0;
    }
    return *this;
}

void Texture::bind(unsigned int unit) const {
    glActiveTexture(GL_TEXTURE0 + unit);
    glBindTexture(GL_TEXTURE_2D, id_);
}

unsigned int Texture::getId() const { return id_; }
