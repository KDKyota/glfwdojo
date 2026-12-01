#pragma once

#include <string>
#include "ColorSpace.h"

/**
 * @brief GPU へ送る前のデコード済み画素を保持し ワーカースレッドからメインスレッドへ受け渡すための型
 */
class DecodedImage {
  private:
    std::string path_; // ファイルパス 
    int width_;
    int height_;
    int channels_;
    bool flip_;
    ColorSpace colorSpace_;
    unsigned char *pixels_; // stbi が確保した画素データ Texture では data と pixels があったけどここでは統一する

    DecodedImage(std::string path, unsigned char *pixels, int width, int height, int channels, bool flip,
                 ColorSpace colorSpace);

  public:
    /**
     * @brief 画像ファイルを読み込んでデコードする
     *
     * @param flip デコード時に上下を反転するか
     * @param colorSpace 色なら SRGB データなら Linear
     */
    static DecodedImage FromFile(const char *path, bool flip, ColorSpace colorSpace);

    /**
     * @brief glb の埋め込みテクスチャをメモリ上のデータからデコードする
     *
     * @param key キャッシュ上でファイルパスの代わりに使う識別子
     * @param data 圧縮された画像のバイト列
     * @param byteSize data のバイト数
     * @param flip デコード時に上下を反転するか
     * @param colorSpace 色なら SRGB データなら Linear
     */
    static DecodedImage FromEmbedded(const std::string &key, const unsigned char *data, int byteSize, bool flip,
                                     ColorSpace colorSpace);

    /**
     * @brief 保持している画素を解放する
     */
    ~DecodedImage();

    // コピー禁止・ムーブ許可
    DecodedImage(const DecodedImage &) = delete;
    DecodedImage &operator=(const DecodedImage &) = delete;
    DecodedImage(DecodedImage &&other) noexcept;
    DecodedImage &operator=(DecodedImage &&other) noexcept;

    /* これ以降は Getter 関数 */
    const std::string &Path() const { return path_; }
    int Width() const { return width_; }
    int Height() const { return height_; }
    int Channels() const { return channels_; }
    bool Flip() const { return flip_; }
    ColorSpace GetColorSpace() const { return colorSpace_; }
    // デコードに失敗したときは nullptr
    unsigned char *Pixels() const { return pixels_; }
};
