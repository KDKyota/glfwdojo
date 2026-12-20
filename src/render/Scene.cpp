#include "render/Scene.h"

#include "core/SceneUnits.h"
#include "debug/startup_timer.h"
#include "render/GeometryData.h"
#include "render/ibl/IblBaker.h"
#include "scene/HeightField.h"
#include "scene/SceneLayout.h"
#include "scene/SceneTerrain.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <exec/static_thread_pool.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/type_ptr.hpp>
#include <stdexec/execution.hpp>
#include <thread>

namespace
{
// 全パスが view / projection を読む binding
constexpr GLuint kMatricesUboBinding = 0;
// 反射の解像度を画面の何分の1にするか 上げるとシーンをもう一度描く画素数がそのぶん減る
constexpr int kReflectionResolutionDivisor = 2;

// IBL の HDR は 1 枚だけなのでデコード用のプールも 1 スレッドで足りる
constexpr std::uint32_t kIblHdrDecodeThreadCount = 1;

/// 長い仕事用のプールのスレッド数 bulk の要素がそれぞれ別のスレッドに乗るよう要素数ぶん用意する
std::uint32_t threadCountForTasks(std::size_t taskCount)
{
    return taskCount > 0 ? static_cast<std::uint32_t>(taskCount) : 1;
}

std::uint32_t terrainPrepareThreadCount()
{
    return threadCountForTasks(gl::layout::heightMapSpawns.size());
}
std::uint32_t modelImportThreadCount()
{
    return threadCountForTasks(gl::layout::modelSpawns.size());
}

/// bulkTaskPool_ のスレッド数 メインスレッドと長い仕事のぶんのコアを空けておく
std::uint32_t computeBulkTaskThreadCount()
{
    const std::uint32_t hardwareThreads = std::thread::hardware_concurrency();
    const std::uint32_t reservedThreads =
        1 + terrainPrepareThreadCount() + kIblHdrDecodeThreadCount + modelImportThreadCount();
    return hardwareThreads > reservedThreads ? hardwareThreads - reservedThreads : 1;
}
} // namespace

Scene::Scene(std::shared_ptr<Camera> camera, int scrWidth, int scrHeight)
    // clang-format off
    : scrWidth_(scrWidth), scrHeight_(scrHeight), camera_(camera),
      terrainPreparePool_(terrainPrepareThreadCount()), 
      iblHdrDecodePool_(kIblHdrDecodeThreadCount),
      modelImportPool_(modelImportThreadCount()), 
      bulkTaskPool_(computeBulkTaskThreadCount()),
      terrainPrepareSender_(gl::StartPrepareTerrain(terrainPreparePool_.get_scheduler())),
      bakeIblPrepareSender_(gl::StartBakeIblMaps(iblHdrDecodePool_.get_scheduler())),
      importModelSender_(gl::StartImportModel(modelImportPool_.get_scheduler())),
      // 注意: 計測用のラムダは一時オブジェクトを直接 return すること 名前付き変数を返すとムーブが必要になる
      geometry_(gl::MeasureStartupStage("Geometry", [this]() { return gl::SceneGeometry(cache_, bulkTaskPool_.get_scheduler()); })),
      models_(gl::MeasureStartupStage("Models", [this]() { 
        auto [modelImportResult] = stdexec::sync_wait(std::move(importModelSender_)).value();

        return gl::SceneModels(cache_, sdfCache_, std::move(modelImportResult)); })),

      terrain_(gl::MeasureStartupStage("Terrain", [this]() { 
        auto [prepareTerrainResult] = stdexec::sync_wait(std::move(terrainPrepareSender_)).value();

        return gl::SceneTerrain(cache_, std::move(prepareTerrainResult)); })),

      gBuffer_(scrWidth, scrHeight), hdrTarget_(scrWidth, scrHeight),
      // 注意: 深度を Blit で受け渡すので反射ターゲットと反射用 G-Buffer は同じサイズにすること
      reflectionTarget_(scrWidth / kReflectionResolutionDivisor, scrHeight / kReflectionResolutionDivisor),
      reflectionGBuffer_(scrWidth / kReflectionResolutionDivisor, scrHeight / kReflectionResolutionDivisor),
      ssaoTarget_(scrWidth, scrHeight, "SSAO"),
      // SDF は数m規模の低周波な遮蔽しか拾わないので半解像度で足りる
      sdfOcclusionTarget_(scrWidth / 2, scrHeight / 2, "SDF_OCCLUSION", 2),
      // skyboxVAO と screen quad が必要なので geometry_ より後に置くこと
      iblMaps_(gl::MeasureStartupStage("IBL", [this, scrWidth, scrHeight]() { 
        auto [prepareBakeIblResult] = stdexec::sync_wait(std::move(bakeIblPrepareSender_)).value();
        return gl::BakeIblMaps(geometry_, scrWidth, scrHeight, prepareBakeIblResult); 
        })),
      // models_ が先に構築されている前提（Scene.h でのメンバ宣言順を参照）
      sdfOcclusionPass_(
          gl::MeasureStartupStage("SdfOcclusionPass", [this]() { return gl::SdfOcclusionPass(models_); })),
      bloomPass_(scrWidth, scrHeight)
{
    // clang-format on
    frameArena_.Init(kFrameArenaBytes);
    // 既定の 0.5 では環境が高いミップまでぼけ 浅い角度で白い靄になる
    settings_.glassMaterial.roughness = 0.08f;

    initColliders();
    initMatricesUBO();
    profiler_.Init();
}

void Scene::initColliders()
{
    constexpr float half = gl::units::floorHalfExtent;
    // 平面のままだと厚みが 0 で押し出す向きが決まらないので外側へ伸ばす
    constexpr float wallThickness = 5.0f;

    colliders_.Add({{-half, gl::units::floorY, -half - wallThickness}, {half, gl::units::wallTopY, -half}});
    colliders_.Add({{-half, gl::units::floorY, half}, {half, gl::units::wallTopY, half + wallThickness}});

    std::vector<const gl::HeightField*> heightFields =
        terrain_.getHeightFields(); // terrains_ メンバを代入するための vector

    for (const auto heightField : heightFields)
    {
        colliders_.Add(heightField);
    }

    // cubeVertices は ±0.5 なので中心から半分ずつ広げる
    constexpr float cubeHalf = 0.5f;
    for (const glm::vec3& center : gl::layout::cubePositions)
        colliders_.Add({center - glm::vec3(cubeHalf), center + glm::vec3(cubeHalf)});

    colliders_.Add({{-half, gl::units::floorY - 0.1f, -half}, {half, gl::units::floorY, half}}); // 床
}

void Scene::initMatricesUBO()
{
    matricesUBO_.create();
    glBindBuffer(GL_UNIFORM_BUFFER, matricesUBO_);
    glBufferData(GL_UNIFORM_BUFFER, 2 * sizeof(glm::mat4), nullptr, GL_STATIC_DRAW);
    glBindBufferBase(GL_UNIFORM_BUFFER, kMatricesUboBinding, matricesUBO_);
    glBindBuffer(GL_UNIFORM_BUFFER, 0);
}

void Scene::Render(float deltaTime, float heightScale)
{
    models_.SyncPlayerMatrix();
    models_.UpdateAnimation(deltaTime);

    // 前フレームの frameArena_ 確保をここで無効化する（末尾ではなく先頭でリセット）
    frameArena_.Reset();
    updateTransparentInstances();

    profiler_.BeginFrame();

    const std::size_t windowCount = transparentPositions_.size();

    // [1] 光源視点の深度とガラスの透過色（4灯ぶん）
    profiler_.Measure(gl::GpuPass::Shadow, [&] {
        shadowPass_.Execute(shadowTargets_, geometry_, models_, windowCount, settings_.shadowMapStaticCasters,
                            terrain_);
    });
    // [2] view / projection を UBO へ 以降の全パスが参照する SDFの UBO は定数の集まりなのでupdateしない
    updateMatricesUBO();

    const gl::RenderView mainView{camera_->GetViewMatrix(), camera_->GetViewPosition()};
    // [3] 不透明物の幾何情報を G-Buffer へ
    profiler_.Measure(gl::GpuPass::Geometry, [&] {
        geometryPass_.Execute(gBuffer_, geometry_, models_, mainView, settings_, heightScale, windowCount, terrain_);
    });
    // [3.5] 床で折り返した鏡像カメラからシーンを描く
    if (settings_.planarReflection)
    {
        profiler_.Measure(gl::GpuPass::Reflection, [&] {
            reflectionPass_.Execute(reflectionTarget_, reflectionGBuffer_, geometryPass_, deferredLightingPass_,
                                    forwardPass_, geometry_, models_, shadowTargets_, ssaoTarget_, sdfOcclusionTarget_,
                                    iblMaps_, *camera_, settings_, matricesUBO_, heightScale, windowCount, terrain_,
                                    gBuffer_);
        });
        updateMatricesUBO(); // 注意: 反射パスが UBO の view を書き換えるので戻す
    }
    // [4] G-Buffer から遮蔽率を求めてブラーまで
    profiler_.Measure(gl::GpuPass::Ssao, [&] { ssaoPass_.Execute(ssaoTarget_, gBuffer_, noise_, geometry_); });
    // [4.5] SSAO が届かない数m規模の遮蔽を SDF から求める
    profiler_.Measure(gl::GpuPass::SdfOcclusion, [&] {
        sdfOcclusionPass_.Execute(sdfOcclusionTarget_, gBuffer_, noise_, geometry_, *camera_, settings_);
    });
    // [5] G-Buffer の深度を hdrTarget_ へ複製（前方描画の深度テスト用）
    profiler_.Measure(gl::GpuPass::BlitDepth, [&] { gBuffer_.BlitDepthTo(hdrTarget_.Fbo()); });
    // [6] G-Buffer + 影 + AO を合成
    profiler_.Measure(gl::GpuPass::Lighting, [&] {
        const GLuint reflectionColor = settings_.planarReflection ? reflectionTarget_.Color() : 0;
        const GLuint reflectionGPosition = settings_.planarReflection ? reflectionGBuffer_.Position() : 0;
        const GLuint reflectionGNormal = settings_.planarReflection ? reflectionGBuffer_.Normal() : 0;
        deferredLightingPass_.Execute(hdrTarget_.View(), gBuffer_, shadowTargets_, ssaoTarget_, sdfOcclusionTarget_,
                                      iblMaps_, geometry_, mainView, settings_, reflectionColor, reflectionGPosition,
                                      reflectionGNormal);
    });
    // [7] G-Buffer に入れられないもの（ライトキューブ・空・ガラス）
    profiler_.Measure(gl::GpuPass::Forward, [&] {
        forwardPass_.Execute(hdrTarget_, geometry_, iblMaps_, shadowTargets_, *camera_, settings_, windowCount,
                             collisionDebugDraw_, models_.PlayerCharacter());
    });
    // [8] 明るい部分をぼかして Bloom の素材を作る
    profiler_.Measure(gl::GpuPass::Bloom, [&] { bloomPass_.Execute(hdrTarget_, geometry_); });
    // [9] トーンマッピングとガンマ補正をしてデフォルトFBOへ
    profiler_.Measure(gl::GpuPass::ToScreen,
                      [&] { tonemapPass_.Execute(hdrTarget_, bloomPass_.Result(), geometry_, settings_); });

    profiler_.EndFrame();
}

// 現在のガラスは乗算／加算ブレンドなので この並べ替えは正しさには影響しない
void Scene::updateTransparentInstances()
{
    const auto& windowPositions = gl::layout::windowPositions;
    auto sorted = frameArena_.Allocate<gl::TransparentDraw>(windowPositions.size());
    for (unsigned int i = 0; i < windowPositions.size(); ++i)
        sorted.data[i] = {glm::length(camera_->GetViewPosition() - windowPositions[i]), i};
    std::sort(sorted.begin(), sorted.end(),
              [](const gl::TransparentDraw& a, const gl::TransparentDraw& b) { return a.distance > b.distance; });
    transparentPositions_.clear();
    for (const auto& draw : sorted)
        transparentPositions_.push_back(windowPositions[draw.index]);

    geometry_.UploadWindowInstances(transparentPositions_);
}

void Scene::updateMatricesUBO()
{
    glm::mat4 view = camera_->GetViewMatrix();
    glm::mat4 projection =
        glm::perspective(glm::radians(camera_->GetZoomValue()), (float)scrWidth_ / (float)scrHeight_, 0.1f, 100.0f);
    glBindBuffer(GL_UNIFORM_BUFFER, matricesUBO_);
    glBufferSubData(GL_UNIFORM_BUFFER, 0, sizeof(glm::mat4), glm::value_ptr(view));
    glBufferSubData(GL_UNIFORM_BUFFER, sizeof(glm::mat4), sizeof(glm::mat4), glm::value_ptr(projection));
    glBindBuffer(GL_UNIFORM_BUFFER, 0);
}
