#pragma once

#include <string>

/**
 * @brief GPU へ送る前のデコード済みHDR画素を保持し ワーカースレッドからメインスレッドへ受け渡すための型
 */
class DecodedHDR {
  private:
    std::string path_; // ファイルパス 
    int width_;
    int height_;
    int channels_;
    float *pixels_; // stbi が確保した画素データ Texture では data と pixels があったけどここでは統一する

    DecodedHDR(std::string path, float *pixels, int width, int height, int channels);

  public:
    /**
     * @brief HDR画像ファイルを読み込んでデコードする
     *
     * @param path ファイルのパス
     * @param flip 上下反転のフラグ
     */
    static DecodedHDR FromFile(const char *path, bool flip);

    /**
     * @brief 保持しているHDRの画素を解放する
     */
    ~DecodedHDR();

    // コピー禁止・ムーブ許可
    DecodedHDR(const DecodedHDR &) = delete;
    DecodedHDR &operator=(const DecodedHDR &) = delete;
    DecodedHDR(DecodedHDR &&other) noexcept;
    DecodedHDR &operator=(DecodedHDR &&other) noexcept;

    /* これ以降は Getter 関数 */
    const std::string &Path() const { return path_; }
    int Width() const { return width_; }
    int Height() const { return height_; }
    int Channels() const { return channels_; }
    // デコードに失敗したときは nullptr
    float *Pixels() const { return pixels_; }

};