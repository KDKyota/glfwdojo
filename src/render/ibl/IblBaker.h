#pragma once
#include "debug/startup_timer.h"
#include "gl/DecodedHDR.h"
#include "render/SceneGeometry.h"
#include "render/ibl/IblMaps.h"
#include <exec/ensure_started.hpp>
#include <exec/static_thread_pool.hpp>
#include <optional>
#include <stdexec/execution.hpp>

namespace gl
{

/**
 * @brief 読み込んだHDRからGLコンテキスト処理を行い IBL用のテクスチャを焼いて返す
 *
 * @param geometry 焼き込みでスカイボックス用の立方体と全画面クアッドを描くために使う
 * @param viewportWidth,viewportHeight 焼き終えたあとに戻す画面解像度
 * @param decodedHdr デコード済みのHDR
 */
IblMaps BakeIblMaps(const SceneGeometry& geometry, int viewportWidth, int viewportHeight, const DecodedHDR& decodedHdr);

/// @brief BakeIblMapsの前に行う準備段階
/// @param scheduler 並列処理のスケジューラー
/// @return Ibl準備の並列処理センダー
inline auto StartBakeIblMaps(exec::static_thread_pool::scheduler scheduler)
{
    // clang-format off
    return stdexec::schedule(scheduler)
        | stdexec::then([] {
            // 注意: ワーカースレッドには GL コンテキストがないので GPU の完了は待たない
            return MeasureStartupStage(
                "IBL HDR decode",
                [] { return DecodedHDR::FromFile("resources/textures/skybox/studio_small_03_4k.hdr", true); },
                false);
        })
        | exec::ensure_started();
    // clang-format on
}

} // namespace gl
