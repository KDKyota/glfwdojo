#pragma once
#include "render/SceneGeometry.h"
#include "render/ibl/IblMaps.h"
#include "gl/DecodedHDR.h"

namespace gl {

/**
 * @brief 読み込んだHDRからGLコンテキスト処理を行い IBL用のテクスチャを焼いて返す
 *
 * @param geometry 焼き込みでスカイボックス用の立方体と全画面クアッドを描くために使う
 * @param viewportWidth,viewportHeight 焼き終えたあとに戻す画面解像度
 * @param decodedHdr デコード済みのHDR
 */
IblMaps BakeIblMaps(const SceneGeometry &geometry, int viewportWidth, int viewportHeight, const DecodedHDR &decodedHdr);

} // namespace gl
