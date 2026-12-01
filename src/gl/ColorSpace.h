#pragma once

// bool を並べると flip と取り違えるため enum にしている
/**
 * @brief ピクセル値が sRGB エンコードされているか リニアなデータかを表す
 */
enum class ColorSpace {
    Linear,
    SRGB
};