#pragma once
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <type_traits>
#include <vector>

namespace gl
{

/**
 * @brief FrameArena::Allocate が返す 寿命がフレーム内に限られる配列への参照
 */
template <typename T> struct ArraySpan
{
    T* data = nullptr;
    std::size_t size = 0;

    // std::vector と同様に最初と最後+1のアドレスを返す
    T* begin() const { return data; }
    T* end() const { return data + size; }
};

/**
 * @brief 寿命が1フレームのデータ専用のバンプアロケータ
 *
 * 個別解放は無く フレーム先頭の Reset で offset を 0 に戻してまとめて無効化する
 */
class FrameArena
{
public:
    /// 起動時に一度だけ固定バッファを確保する
    void Init(std::size_t bytes)
    {
        buffer_.resize(bytes);
        offset_ = 0;
    }

    /// フレーム先頭で呼び 前フレームの確保をまとめて無効化する
    void Reset() { offset_ = 0; }

    /**
     * @brief アライメントを合わせた領域を offset から切り出す
     *
     * 容量を超えると abort する
     * @tparam T 確保する要素の型 リセット時にデストラクタを呼ばないので自明に破棄できる型に限る
     * @param count バイト数ではなく要素数
     * @return 次の Reset まで有効な配列
     */
    template <typename T> ArraySpan<T> Allocate(std::size_t count)
    {
        static_assert(std::is_trivially_destructible_v<T>, "FrameArena はリセット時にデストラクタを呼ばない");

        if (buffer_.empty())
        {
            std::fprintf(stderr, "FrameArena: Init() が呼ばれていません\n");
            std::abort();
        }

        auto base = reinterpret_cast<std::uintptr_t>(buffer_.data() + offset_);
        std::uintptr_t aligned = (base + alignof(T) - 1) & ~(static_cast<std::uintptr_t>(alignof(T)) - 1);
        std::size_t padding = static_cast<std::size_t>(aligned - base);
        std::size_t bytes = padding + sizeof(T) * count;

        if (offset_ + bytes > buffer_.size())
        {
            std::fprintf(stderr, "FrameArena: %zu bytes requested, %zu free of %zu\n", bytes, buffer_.size() - offset_,
                         buffer_.size());
            std::abort();
        }

        T* ptr = reinterpret_cast<T*>(buffer_.data() + offset_ + padding);
        offset_ += bytes;
        return {ptr, count};
    }

private:
    std::vector<std::byte> buffer_;
    std::size_t offset_ = 0; // buffer_ のうち使用済みのバイト数
};

} // namespace gl
