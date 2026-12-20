#pragma once
#include "asset/MeshDistanceFieldCache.h"
#include "asset/Model.h"
#include "gl/Shader.h"
#include "gl/TextureCache.h"
#include "scene/Character.h"
#include "scene/SceneLayout.h"
#include <exec/ensure_started.hpp>
#include <exec/static_thread_pool.hpp>
#include <glm/glm.hpp>
#include <memory>
#include <stdexec/execution.hpp>
#include <vector>

namespace gl
{

/**
 * @brief SDF 遮蔽物として使う 静的メッシュ1つぶんのワールド空間での情報
 */
struct StaticSdfInstance
{
    GLuint textureId;
    // ワールド座標を このメッシュの距離場テクスチャのローカル座標へ変換する（ワールド変換の逆行列）
    glm::mat4 worldToLocalMatrix;
    glm::vec3 boundsMin, boundsMax; // ローカル座標での AABB
};

/**
 * @brief 読み込んだモデルとその配置行列 および操作対象のキャラクターを持つ
 *
 * Shadow パスと Geometry パスの両方が同じモデル列を別のシェーダーで描く
 */
class SceneModels
{
public:
    /**
     * @brief SceneLayout の modelSpawns に従って各モデルを読み込む
     *
     * @param[in,out] cache テクスチャの共有キャッシュ 読み込んだテクスチャが登録される
     * @param[in,out] sdfCache 距離場の共有キャッシュ 焼いた距離場が登録される
     */
    explicit SceneModels(TextureCache& cache, MeshDistanceFieldCache& sdfCache,
                         std::vector<std::unique_ptr<Assimp::Importer>>&& importer);

    /// アニメーションを進める
    void UpdateAnimation(float deltaTime);

    /// 操作対象のモデル行列を現在の位置と向きから作り直す
    void SyncPlayerMatrix();

    void Draw(Shader& shader) const;

    // 操作対象 読み込めていなければ nullptr
    Character* PlayerCharacter() { return character_.get(); }

    /// 三人称カメラの追従先となるキャラクターの位置を返す 読み込めていなければ nullptr
    const glm::vec3* FollowTargetPosition() const { return character_ ? &character_->Position() : nullptr; }

    /// SDF 遮蔽物として使う 静的メッシュの情報を 全モデルから集める
    std::vector<StaticSdfInstance> CollectStaticSdfInstances() const;

private:
    std::vector<std::unique_ptr<Model>> models_; // テクスチャやボーン・アニメーションなどの描画情報を持つ
    // models_ と添字が一対一で対応する 読み込みに失敗したモデルは両方に積まれない
    std::vector<glm::mat4> modelMatrices_; // 描画用のモデルのデータ（どこにどの向きで描くか）
    std::unique_ptr<Character> character_; // キャラクターのゲーム上の状態
    // 操作対象のモデル 読み込めていなければ -1
    int playerModelIndex_ = -1;
    // 操作対象の正面軸の補正とスケール 毎フレーム yaw を左から掛けて使う
    glm::mat4 playerBaseTransform_{1.0f}; // yaw 以外の回転とスケールを畳んだ行列

    bool isPlayingLandAnimation_ = false;                               // ジャンプ着地アニメーションを再生中かどうか
    CharacterMotionState prevMotionState_ = CharacterMotionState::Idle; // 前フレームでのモーション状態

    bool IsPrevFallNowLand() const
    {
        return (prevMotionState_ == CharacterMotionState::Fall &&
                character_->MotionState() == CharacterMotionState::Idle);
    }
};

/// @brief モデルファイルの読み込みを始める関数 Sceneコンストラクタの最初でワーカースレッドで開始し、最後に受け取る想定
inline auto StartImportModel(exec::static_thread_pool::scheduler scheduler)
{
    // 準備作業を並列化（現時点では地形が一つしかないのであまり意味はない）
    // clang-format off
    auto ImportModelTask = stdexec::schedule(scheduler)
        | stdexec::then([] {
            std::vector<std::unique_ptr<Assimp::Importer>> prepareImportModel(gl::layout::modelSpawns.size());
            return prepareImportModel;
        })
        | stdexec::bulk(stdexec::par, gl::layout::modelSpawns.size(), [](std::size_t i, std::vector<std::unique_ptr<Assimp::Importer>>& prepared){
            prepared[i] = ImportModelFile(gl::layout::modelSpawns[i].path);
        }
        )
        | exec::ensure_started();
    // clang-format on
    return ImportModelTask;
}

} // namespace gl
