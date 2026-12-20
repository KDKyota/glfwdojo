#include "scene/SceneModels.h"

#include "asset/MeshDistanceFieldCache.h"
#include "scene/SceneLayout.h"

#include <glm/gtc/matrix_transform.hpp>
#include <iostream>

namespace gl
{

SceneModels::SceneModels(TextureCache& cache, MeshDistanceFieldCache& sdfCache,
                         std::vector<std::unique_ptr<Assimp::Importer>>&& importer)
{
    /* for (const layout::ModelSpawn &spawn : layout::modelSpawns) { */
    for (int i = 0; i < gl::layout::modelSpawns.size(); ++i)
    {
        gl::layout::ModelSpawn spawn = gl::layout::modelSpawns[i];
        try
        {
            models_.push_back(std::make_unique<Model>(spawn.path, cache, sdfCache, std::move(importer[i])));
        }
        catch (const std::exception& e)
        {
            std::cout << "Skipped model: " << spawn.path << " (" << e.what() << ")" << std::endl;
            continue;
        }
        glm::mat4 orientation =
            glm::rotate(glm::mat4(1.0f), glm::radians(spawn.rotationDegrees.x), glm::vec3(1.0f, 0.0f, 0.0f));
        orientation = glm::rotate(orientation, glm::radians(spawn.rotationDegrees.y), glm::vec3(0.0f, 1.0f, 0.0f));
        orientation = glm::rotate(orientation, glm::radians(spawn.rotationDegrees.z), glm::vec3(0.0f, 0.0f, 1.0f));
        orientation = glm::scale(orientation, glm::vec3(spawn.scale));

        // 注意: T * R * S の順を崩すとモデルが原点まわりに公転する
        modelMatrices_.push_back(glm::translate(glm::mat4(1.0f), spawn.position) * orientation);

        if (spawn.followTarget)
        {
            playerModelIndex_ = static_cast<int>(models_.size()) - 1;
            playerBaseTransform_ = orientation;
            character_ = std::make_unique<Character>(spawn.position, models_.back()->Height() * spawn.scale);
        }
    }
}

void SceneModels::UpdateAnimation(float deltaTime)
{
    for (size_t i = 0; i < models_.size(); ++i)
    {
        if (static_cast<int>(i) == playerModelIndex_ && character_)
        { // 念のため int にキャスト

            if (IsPrevFallNowLand()) // 着地の瞬間に Land アニメーションを再生する
                isPlayingLandAnimation_ = true;

            // Lnad アニメーションが再生中に Idle に戻ったら Land アニメーションが終わったとみなす
            if (isPlayingLandAnimation_ &&
                (character_->MotionState() != CharacterMotionState::Idle || models_[i]->isAnimationFinished()))
            {
                isPlayingLandAnimation_ = false;
            }

            if (isPlayingLandAnimation_)
            {
                std::string clipName = "Jump_Land";
                models_[i]->PlayAnimation(clipName, false, 2.0f);
            }
            else
            {
                switch (character_->MotionState())
                {
                case CharacterMotionState::Walk: {
                    std::string clipName = "Walk_Loop";
                    models_[i]->PlayAnimation(clipName);
                    break;
                }
                case CharacterMotionState::Run: {

                    std::string clipname = "Sprint_Loop";
                    models_[i]->PlayAnimation(clipname);
                    break;
                }
                case CharacterMotionState::Jump_Start: {
                    std::string clipName = "Jump_Start";
                    models_[i]->PlayAnimation(clipName, false, 2.0f);
                    break;
                }
                case CharacterMotionState::Jump:
                case CharacterMotionState::Fall:
                case CharacterMotionState::Slide: {
                    std::string clipName = "Jump_Loop";
                    models_[i]->PlayAnimation(clipName);
                    break;
                }
                default: {
                    // 停止中はアニメーションを巻き戻す
                    std::string clipName = "Idle_Loop";
                    models_[i]->PlayAnimation(clipName);
                }
                }
            }

            models_[i]->UpdateAnimation(deltaTime);

            prevMotionState_ = character_->MotionState();
        }
        else
        {
            models_[i]->UpdateAnimation(deltaTime);
        }
    }
}

void SceneModels::SyncPlayerMatrix()
{
    if (!character_ || playerModelIndex_ < 0)
        return;

    modelMatrices_[playerModelIndex_] = glm::translate(glm::mat4(1.0f), character_->Position()) *
                                        glm::rotate(glm::mat4(1.0f), character_->Yaw(), glm::vec3(0.0f, 1.0f, 0.0f)) *
                                        playerBaseTransform_;
}

void SceneModels::Draw(Shader& shader) const
{
    for (size_t i = 0; i < models_.size(); ++i)
        models_[i]->Draw(shader, modelMatrices_[i]);
}

std::vector<StaticSdfInstance> SceneModels::CollectStaticSdfInstances() const
{
    std::vector<StaticSdfInstance> instances;
    for (size_t i = 0; i < models_.size(); ++i)
    {
        for (const StaticMeshDistanceField& sdf : models_[i]->StaticDistanceFields())
        {
            // モデルの配置行列 × メッシュのノード変換 = このメッシュのローカル→ワールド変換
            const glm::mat4 localToWorldMatrix = modelMatrices_[i] * sdf.nodeToModelRoot;
            instances.push_back(
                {sdf.field->texture, glm::inverse(localToWorldMatrix), sdf.field->boundsMin, sdf.field->boundsMax});
        }
    }
    return instances;
}

} // namespace gl
