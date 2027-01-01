#include "asset/Model.h"
#include "asset/MeshDistanceField.h"
#include "asset/MeshDistanceFieldCache.h"
#include "debug/startup_timer.h"

#include <assimp/anim.h>
#include <cmath>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/quaternion.hpp>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <utility>
#define GLM_ENABLE_EXPERIMENTAL

#include <glm/gtx/matrix_decompose.hpp>

namespace
{

// Assimpの行列であるaiMatrix4x4からMat4に変換する
glm::mat4 toGlm(const aiMatrix4x4& m)
{
    return glm::mat4(m.a1, m.b1, m.c1, m.d1, m.a2, m.b2, m.c2, m.d2, m.a3, m.b3, m.c3, m.d3, m.a4, m.b4, m.c4, m.d4);
}

/// 頂点がどのボーンにどれだけついていくかを 頂点の空いているスロットへ1件書き込む
/// Assimpが持つ「ボーン → 頂点」の対応を シェーダーが使う「頂点 → ボーン」の対応へ直す
void addBoneInfluence(gl::Vertex& vertex, int boneIndex, float weight)
{
    if (weight <= 0.0f)
    {
        return;
    }
    // 重み0のスロットを空きとみなし 最初に見つけた空きへ書き込む
    for (int i = 0; i < gl::kMaxBoneInfluence; ++i)
    {
        if (vertex.boneWeights[i] == 0.0f)
        {
            vertex.boneIds[i] = boneIndex;
            vertex.boneWeights[i] = weight;
            return;
        }
    }
    // aiProcess_LimitBoneWeightsで4本へ切り詰めているのであふれてここへ来ることはない
}

// 今の時刻"time"がどのキーとどのキーの間の何割の位置にあるかを返す
template <typename T> std::pair<size_t, float> findSegment(const std::vector<AnimationKey<T>>& keys, float time)
{
    for (size_t i = 0; i + 1 < keys.size(); ++i)
    {
        // timeを初めて超えたキーが区間の後ろ側 その1つ前が前側になる
        if (time < keys[i + 1].time)
        {
            const float span = keys[i + 1].time - keys[i].time;
            // 同じ時刻のキーが並ぶと区間の長さが0になるので0除算を避ける
            return {i, span > 0.0f ? (time - keys[i].time) / span : 0.0f};
        }
    }
    // timeが最後のキー以降なら 最後のキーをそのまま指す
    return {keys.size() - 1, 0.0f};
}

// 今の時刻"time"の位置またはスケールを 前後のキーから補間して求める
glm::vec3 sampleVec3(const std::vector<AnimationKey<glm::vec3>>& keys, float time, const glm::vec3& fallback)
{
    // キーを持たない要素には 呼び出し側が決めた既定値を使う
    if (keys.empty())
        return fallback;
    // 最初のキーは0 tickとは限らないので 範囲外は端の値で固定
    if (time <= keys.front().time)
        return keys.front().value;
    if (time >= keys.back().time)
        return keys.back().value;
    // timeをはさむ2つのキーの間を補間する
    const auto [index, factor] = findSegment(keys, time);
    return glm::mix(keys[index].value, keys[index + 1].value, factor);
}

// 今の時刻"time"の回転を 前後のキーから補間して求める
glm::quat sampleQuat(const std::vector<AnimationKey<glm::quat>>& keys, float time)
{
    // キーを持たなければ無回転とする
    if (keys.empty())
        return glm::quat(1.0f, 0.0f, 0.0f, 0.0f);
    // sampleVec3と同じく 範囲外は端の値で固定
    if (time <= keys.front().time)
        return keys.front().value;
    if (time >= keys.back().time)
        return keys.back().value;

    const auto [index, factor] = findSegment(keys, time);
    return glm::slerp(keys[index].value, keys[index + 1].value, factor);
}
} // namespace

Model::Model(const std::string& path, TextureCache& cache, gl::MeshDistanceFieldCache& sdfCache,
             std::unique_ptr<Assimp::Importer> importer)
    : path_(path), cache_(cache), sdfCache_(sdfCache)
{
    loadModel(path, *importer);
}

std::unique_ptr<Assimp::Importer> ImportModelFile(const std::string& path)
{
    std::unique_ptr<Assimp::Importer> importer = std::make_unique<Assimp::Importer>();
    { // assimpの読み込み処理
        gl::ScopedStartupTimer importTimer("Import " + path, false);
        // LimitBoneWeightsは1頂点あたりの影響を4本へ切り詰める gl::Vertexの枠と一致させるため必須
        importer->ReadFile(path, aiProcess_Triangulate | aiProcess_FlipUVs | aiProcess_CalcTangentSpace |
                                     aiProcess_GenSmoothNormals | aiProcess_LimitBoneWeights);
    }
    return importer;
}

void Model::loadModel(const std::string& path, const Assimp::Importer& importer)
{
    const aiScene* scene = importer.GetScene();

    // 解析の失敗 不完全なシーン ルートノードの欠落のどれかなら読み込みを中止する
    if (!scene || scene->mFlags & AI_SCENE_FLAGS_INCOMPLETE || !scene->mRootNode)
    {
        throw std::runtime_error("ERROR::ASSIMP::" + std::string(importer.GetErrorString()));
    }
    const size_t slash = path.find_last_of("/\\"); // '/'または'\'が最後に出現する位置を探す
    directory_ = (slash == std::string::npos) ? "" : path.substr(0, slash);

    // グローバルからローカル空間への逆変換行列
    globalInverseTransform_ = glm::inverse(toGlm(scene->mRootNode->mTransformation));
    { // ノードの処理
        gl::ScopedStartupTimer meshTimer("Meshes " + path);
        root_ = processNode(scene->mRootNode, scene);
    }

    if (static_cast<int>(bones_.size()) > kMaxBones) // ボーンの数がMaxを超えればエラー出力
        throw std::runtime_error("Too many bones: " + path + " (" + std::to_string(bones_.size()) + ") ");

    // モデルのAABBを計算
    boundsMin_ = glm::vec3(std::numeric_limits<float>::max());
    boundsMax_ = glm::vec3(std::numeric_limits<float>::lowest());
    accumulateBounds(root_, glm::mat4(1.0f));
    { // SDFの距離場を作成
        gl::ScopedStartupTimer sdfTimer("SDF " + path);
        buildStaticDistanceFields(root_, glm::mat4(1.0f));
    }

    loadAnimations(scene);

    // アニメーションのログ出力
    /*std::cout << "path: " << path_ << std::endl;
    for (const auto &animation: animations_) {
        std::cout << "Animation name: " << animation.name << std::endl;
        std::cout << "duration: " << animation.duration << std::endl;
        std::cout << "ticksPerSecond: " << animation.ticksPerSecond << std::endl;
        std::cout << "duration in seconds: " << animation.duration / animation.ticksPerSecond << std::endl;
        for (const auto &channel : animation.channels) {
            std::cout << " node: " << channel.first << std::endl;
            std::cout << "  positions: " << channel.second.positions.size() << std::endl;
            std::cout << "  rotations: " << channel.second.rotations.size() << std::endl;
            std::cout << "  scales: " << channel.second.scales.size() << std::endl;
        }

    }*/

    // UpdateAnimationより先に描画できるように 時刻0の姿勢を計算しておく
    boneMatrices_.assign(bones_.size(), glm::mat4(1.0f));
    updateBoneMatrices(root_, glm::mat4(1.0f), 0.0f);

    // ボーンを持つモデルだけ ボーン行列をシェーダーへ渡すUBOを用意する
    if (!boneMatrices_.empty())
    {
        boneUBO_.create();
        glBindBuffer(GL_UNIFORM_BUFFER, boneUBO_);
        // シェーダーの配列長はMAX_BONES固定なので 実際のボーン数に関わらず枠ぶん確保する
        glBufferData(GL_UNIFORM_BUFFER, kMaxBones * sizeof(glm::mat4), nullptr, GL_DYNAMIC_DRAW);
        glBindBuffer(GL_UNIFORM_BUFFER, 0);
        uploadBoneMatrices();
    }
}

/// バインドポーズのAABBをノード階層をたどって求める
void Model::accumulateBounds(const ModelNode& node, const glm::mat4& parentTransform)
{
    const glm::mat4 worldTransform = parentTransform * node.localTransform;

    for (const unsigned int index : node.meshIndices)
    {
        const Mesh& mesh = meshes_[index];
        // drawNodeと同じ規則で スキンメッシュはノード変換を使わない
        const glm::mat4& transform = mesh.IsSkinned() ? root_.localTransform : worldTransform;
        const glm::vec3& min = mesh.BoundsMin();
        const glm::vec3& max = mesh.BoundsMax();

        // メッシュのAABBの8つの角を変換し それらを囲むようにモデルのAABBを広げる
        for (int corner = 0; corner < 8; ++corner)
        {
            // cornerの下位3ビットがx y zそれぞれminとmaxのどちらを使うかを表す
            const glm::vec3 local((corner & 1) ? max.x : min.x, (corner & 2) ? max.y : min.y,
                                  (corner & 4) ? max.z : min.z);
            const glm::vec3 world = glm::vec3(transform * glm::vec4(local, 1.0f));
            boundsMin_ = glm::min(boundsMin_, world);
            boundsMax_ = glm::max(boundsMax_, world);
        }
    }

    for (const ModelNode& child : node.children)
        accumulateBounds(child, worldTransform);
}

/// ノード階層をたどり 静的メッシュ（ボーン無し）ごとに距離場を焼く 起動時に一度だけ呼ぶ想定
void Model::buildStaticDistanceFields(const ModelNode& node, const glm::mat4& parentTransform)
{
    // メッシュのノード空間からモデルのルート空間への変換　Scene上のワールド変換ではない（SceneModels側でmodelMatrixと合成する）
    const glm::mat4 nodeToModelRoot = parentTransform * node.localTransform;

    for (const unsigned int index : node.meshIndices)
    {
        const Mesh& mesh = meshes_[index];
        // スキンメッシュは形が毎フレーム変わるので 一度だけ焼く距離場の対象から外す
        if (!mesh.IsSkinned())
            staticDistanceFields_.push_back({sdfCache_.get(path_, index, mesh), nodeToModelRoot});
    }

    for (const ModelNode& child : node.children)
        buildStaticDistanceFields(child, nodeToModelRoot);
}

bool Model::isAnimationFinished() const
{
    // 単発再生のアニメーションが末尾まで進んだときだけ終了とみなす
    if (activeAnimation_ >= 0 && !isLoopAnimation_ && animationTime_ >= animations_[activeAnimation_].duration)
    {
        return true;
    }
    return false;
}

/// アニメーションを再生する
void Model::PlayAnimation(const std::string& name, bool isLoopAnimation, float playbackSpeed)
{
    // 探索時に二分木探索をしてもいいかと思ったけど、せいぜい数十個程度のアニメーションしかないので線形探索で十分
    for (size_t i = 0; i < animations_.size(); ++i)
    {
        if (animations_[i].name == name)
        {
            if (activeAnimation_ == static_cast<int>(i))
            {
                return; // すでに再生中
            }
            // 再生対象をnameのアニメーションに切り替えて再生位置をその先頭にする
            activeAnimation_ = static_cast<int>(i);
            animationTime_ = 0.0f;
            isLoopAnimation_ = isLoopAnimation;
            playbackSpeed_ = playbackSpeed;

            blendSourcePose_ = currentPose_; // クロスフェード用に現在のポーズを保存
            blendElapsedTime_ = 0.0f;

            return;
        }
    }
    std::cerr << "Animation not found: " << name << std::endl;
}

/// boneMatrices_をUBOへ書き込む
void Model::uploadBoneMatrices()
{
    glBindBuffer(GL_UNIFORM_BUFFER, boneUBO_);
    // std140のmat4配列は64バイト刻みでglm::mat4の並びとそのまま一致する
    glBufferSubData(GL_UNIFORM_BUFFER, 0, boneMatrices_.size() * sizeof(glm::mat4), boneMatrices_.data());
    glBindBuffer(GL_UNIFORM_BUFFER, 0);
}

/// aiNodeをModelNodeへ変換し 子ノードを再帰的に処理する
ModelNode Model::processNode(const aiNode* node, const aiScene* scene)
{
    ModelNode result;
    result.name = node->mName.C_Str();
    result.localTransform = toGlm(node->mTransformation);

    // このノードが参照するメッシュをAssimpの番号からmeshes_の添字へ置き換える
    for (unsigned int i = 0; i < node->mNumMeshes; ++i)
    {
        const unsigned int aiIndex = node->mMeshes[i];
        const auto found = meshIndexByAiIndex_.find(aiIndex);
        // ほかのノードで変換済みのメッシュは 作り直さずに添字だけ共有する
        if (found != meshIndexByAiIndex_.end())
        {
            result.meshIndices.push_back(found->second);
            continue;
        }
        // 初めて出てきたメッシュは変換してmeshes_へ追加し 対応表に記録する
        const unsigned int ownIndex = static_cast<unsigned int>(meshes_.size());
        meshes_.push_back(processMesh(scene->mMeshes[aiIndex], scene));
        meshIndexByAiIndex_[aiIndex] = ownIndex;
        result.meshIndices.push_back(ownIndex);
    }

    for (unsigned int i = 0; i < node->mNumChildren; ++i)
    {
        result.children.push_back(processNode(node->mChildren[i], scene));
    }
    return result;
}

/// aiMeshから頂点・インデックス・マテリアルを組み立て Meshを作る
Mesh Model::processMesh(const aiMesh* mesh, const aiScene* scene)
{
    std::vector<gl::Vertex> vertices;
    vertices.reserve(mesh->mNumVertices);

    // Assimpでは位置や法線が別々の配列にあるので頂点ごとにgl::Vertexへまとめる
    for (unsigned int i = 0; i < mesh->mNumVertices; ++i)
    {
        gl::Vertex vertex;
        vertex.position = {mesh->mVertices[i].x, mesh->mVertices[i].y, mesh->mVertices[i].z};

        if (mesh->HasNormals())
        {
            vertex.normal = {mesh->mNormals[i].x, mesh->mNormals[i].y, mesh->mNormals[i].z};
        }
        // UVは1頂点に複数組持てるが 先頭の組だけを使う
        if (mesh->mTextureCoords[0])
        {
            vertex.uv = {mesh->mTextureCoords[0][i].x, mesh->mTextureCoords[0][i].y};
        }
        else
        {
            vertex.uv = glm::vec2(0.0f, 0.0f);
        }
        // UVを持たないメッシュではCalcTangentSpaceが接空間を作れず ゼロベクトルのままになる
        if (mesh->HasTangentsAndBitangents())
        {
            vertex.tangent = {mesh->mTangents[i].x, mesh->mTangents[i].y, mesh->mTangents[i].z};
            vertex.bitangent = {mesh->mBitangents[i].x, mesh->mBitangents[i].y, mesh->mBitangents[i].z};
        }
        vertices.push_back(vertex);
    }

    // 面ごとに分かれた頂点番号を1本のインデックス列につなげる
    std::vector<unsigned int> indices;
    for (unsigned int i = 0; i < mesh->mNumFaces; i++)
    {
        const aiFace& face = mesh->mFaces[i];
        for (unsigned int j = 0; j < face.mNumIndices; j++)
        {
            indices.push_back(face.mIndices[j]);
        }
    }

    // 注意: ボーンの影響はverticesへ書き込むのでMeshへ渡す前に呼ぶ
    loadBones(mesh, vertices);

    gl::PbrMaterial material = loadMaterial(scene->mMaterials[mesh->mMaterialIndex], scene);
    return Mesh(std::move(vertices), std::move(indices), std::move(material), mesh->mNumBones > 0);
}

/// ボーン情報を集め 各頂点にボーンの影響を書き込む
void Model::loadBones(const aiMesh* mesh, std::vector<gl::Vertex>& vertices)
{
    for (unsigned int i = 0; i < mesh->mNumBones; ++i)
    {
        const aiBone* bone = mesh->mBones[i];
        const std::string name = bone->mName.C_Str();

        // 同じボーンが複数のメッシュに現れるので モデル全体で通し番号を振る
        const auto inserted = bones_.try_emplace(name);
        BoneInfo& info = inserted.first->second;
        // 初めて出てきたボーンのときだけ 番号とオフセット行列を登録する
        if (inserted.second)
        {
            info.index = static_cast<int>(bones_.size()) - 1;
            // メッシュ空間からボーン空間への変換（バインドポーズでのボーン位置の逆行列）
            info.offset = toGlm(bone->mOffsetMatrix);
        }

        // このボーンが動かす頂点それぞれに ボーン番号と重みを書き込む
        for (unsigned int w = 0; w < bone->mNumWeights; ++w)
        {
            const aiVertexWeight& weight = bone->mWeights[w];
            if (weight.mVertexId < vertices.size())
            {
                addBoneInfluence(vertices[weight.mVertexId], info.index, weight.mWeight);
            }
        }
    }
}

/// aiMaterialからPBRテクスチャとfactor（色や質感を表す係数）を読み取る
gl::PbrMaterial Model::loadMaterial(const aiMaterial* mat, const aiScene* scene)
{
    gl::PbrMaterial material;

    // テクスチャを用途ごとに読み込む 同じ用途でもファイル形式によって登録される種類が違うので順に探す
    // 色を表すテクスチャはSRGB 数値を表すテクスチャはLinearとして扱う

    // 基本の色
    material.baseColorMap = loadTexture(mat, aiTextureType_BASE_COLOR, ColorSpace::SRGB, scene);
    if (!material.baseColorMap) // 無ければobj / mtlなどglTF以前の形式が使うDIFFUSEから探す
    {
        material.baseColorMap = loadTexture(mat, aiTextureType_DIFFUSE, ColorSpace::SRGB, scene);
    }

    // metallicとroughnessをまとめた1枚 Assimpの版によってどの種類で返るかが違う
    material.metallicRoughnessMap = loadTexture(mat, aiTextureType_GLTF_METALLIC_ROUGHNESS, ColorSpace::Linear, scene);
    if (!material.metallicRoughnessMap) // 無ければMETALNESSから探す
    {
        material.metallicRoughnessMap = loadTexture(mat, aiTextureType_METALNESS, ColorSpace::Linear, scene);
    }
    if (!material.metallicRoughnessMap) // それでも無ければDIFFUSE_ROUGHNESSから探す
    {
        material.metallicRoughnessMap = loadTexture(mat, aiTextureType_DIFFUSE_ROUGHNESS, ColorSpace::Linear, scene);
    }

    // 表面の凹凸を表す法線マップ
    material.normalMap = loadTexture(mat, aiTextureType_NORMALS, ColorSpace::Linear, scene);
    if (!material.normalMap) // 無ければobjが法線マップの登録に使うことがあるHEIGHTから探す
    {
        material.normalMap = loadTexture(mat, aiTextureType_HEIGHT, ColorSpace::Linear, scene);
    }

    // 隙間やくぼみへの環境光の届きにくさ
    material.occlusionMap = loadTexture(mat, aiTextureType_AMBIENT_OCCLUSION, ColorSpace::Linear, scene);
    if (!material.occlusionMap) // 無ければAssimpがglTFのocclusionに使うことがあるLIGHTMAPから探す
    {
        material.occlusionMap = loadTexture(mat, aiTextureType_LIGHTMAP, ColorSpace::Linear, scene);
    }

    // 自分で光る部分の色
    material.emissiveMap = loadTexture(mat, aiTextureType_EMISSIVE, ColorSpace::SRGB, scene);

    // factorを読み取る Getが成功するのはファイルに指定があるときで それ以外はPbrMaterialの既定値を使う
    aiColor4D baseColor;
    if (mat->Get(AI_MATKEY_BASE_COLOR, baseColor) == AI_SUCCESS) // 指定があればbasecColorを上書きする
    {
        material.baseColorFactor = {baseColor.r, baseColor.g, baseColor.b};
    }
    float factor = 0.0f;
    if (mat->Get(AI_MATKEY_METALLIC_FACTOR, factor) == AI_SUCCESS) // 指定があればmetaricを上書きする
    {
        material.metallic = factor;
    }
    if (mat->Get(AI_MATKEY_ROUGHNESS_FACTOR, factor) == AI_SUCCESS) // 指定があればroughnessを上書きする
    {
        material.roughness = factor;
    }
    aiColor3D emissive;
    if (mat->Get(AI_MATKEY_COLOR_EMISSIVE, emissive) == AI_SUCCESS) // 指定があればemissiveを上書きする
    {
        material.emissiveFactor = {emissive.r, emissive.g, emissive.b};
    }

    return material;
}

/// typeのテクスチャをTextureCache経由でロードする 無ければnullptr
std::shared_ptr<Texture> Model::loadTexture(const aiMaterial* mat, aiTextureType type, ColorSpace colorSpace,
                                            const aiScene* scene)
{
    if (mat->GetTextureCount(type) == 0)
    {
        return nullptr;
    }

    aiString reference;
    mat->GetTexture(type, 0, &reference);

    // glbはテクスチャの実体がファイルではなくscene->mTexturesにあり パスは"*0"のような参照になる
    if (const aiTexture* embedded = scene->GetEmbeddedTexture(reference.C_Str()))
    {
        if (embedded->mHeight != 0)
        {
            // 非圧縮の生ピクセル glbでは出てこないので未対応にしておく
            std::cerr << "Unsupported uncompressed embedded texture: " << path_ << " " << reference.C_Str()
                      << std::endl;
            return nullptr;
        }
        // mHeight == 0のときmWidthはピクセル数ではなくバイト数
        return cache_.getEmbedded(path_ + "|" + reference.C_Str(),
                                  reinterpret_cast<const unsigned char*>(embedded->pcData),
                                  static_cast<int>(embedded->mWidth), false, colorSpace);
    }

    return cache_.get(directory_ + "/" + reference.C_Str(), false, colorSpace);
}

void Model::Draw(gl::Shader& shader, const glm::mat4& modelMatrix) const
{
    // ボーンを持つモデルだけ 自分のボーン行列をシェーダーの参照先に設定する
    if (!boneMatrices_.empty())
    {
        glBindBufferBase(GL_UNIFORM_BUFFER, kBoneUBOBinding, boneUBO_);
    }
    // ボーン行列はglobalInverseを掛けてroot_.localTransform分を打ち消しているので
    // スキンメッシュにはここでroot_.localTransformを掛け直して辻褄を合わせる
    const glm::mat4 skinnedWorldTransform = modelMatrix * root_.localTransform;
    // 第二引数はノードの親までの累積変換 -> ルートの時点では何もたどらないのでワールド配置のmodelMatrix
    drawNode(root_, modelMatrix, skinnedWorldTransform, shader);

    // 影パスのようにモデル以外と共有するシェーダーではhasBonesを立てたまま抜けるとボーン属性を持たないVAOが既定値
    // aWeights=(0,0,0,1)を読んでfinalBones[0]で変形される
    shader.setBool("hasBones", false);
}

void Model::drawNode(const ModelNode& node, const glm::mat4& parentTransform, const glm::mat4& skinnedWorldTransform,
                     gl::Shader& shader) const
{
    // updateBoneMatricesと同じ変換を辿らないと アニメーションするノードにぶら下がる
    // 非スキンメッシュだけがバインドポーズに取り残される
    const glm::mat4 worldTransform = parentTransform * nodePoseToMatrix(currentPose_.at(node.name));

    for (const unsigned int index : node.meshIndices)
    {
        const Mesh& mesh = meshes_[index];
        shader.setMat4("model", mesh.IsSkinned() ? skinnedWorldTransform : worldTransform);
        shader.setBool("hasBones", mesh.IsSkinned());
        mesh.Draw(shader);
    }

    for (const ModelNode& child : node.children)
    {
        drawNode(child, worldTransform, skinnedWorldTransform, shader);
    }
}

/// aiAnimationをすべて読み込み ノード名で引けるチャンネルにまとめる
void Model::loadAnimations(const aiScene* scene)
{
    for (unsigned int i = 0; i < scene->mNumAnimations; ++i) // ファイルに入っているアニメーションを1本ずつ処理する
    {
        const aiAnimation* source = scene->mAnimations[i];
        // 名前 長さ 1秒あたりのtick数をコピーする
        Animation animation;
        animation.name = source->mName.C_Str();
        animation.duration = static_cast<float>(source->mDuration);
        if (source->mTicksPerSecond != 0.0) // ticks/sの値が0なら既定の25.0fを使う
            animation.ticksPerSecond = static_cast<float>(source->mTicksPerSecond);

        for (unsigned int c = 0; c < source->mNumChannels; ++c) // アニメーションが動かすノードを1つずつ処理する
        {
            // チャンネルは1ノード分の動きで 位置 回転 スケールのキー列を別々に持つ
            const aiNodeAnim* channel = source->mChannels[c];
            NodeAnimation node;

            // 位置のキー列
            node.positions.reserve(channel->mNumPositionKeys);
            for (unsigned int k = 0; k < channel->mNumPositionKeys; ++k) // キーごとに時刻（tick）と位置を写す
            {
                const aiVectorKey& key = channel->mPositionKeys[k];
                node.positions.push_back({static_cast<float>(key.mTime), {key.mValue.x, key.mValue.y, key.mValue.z}});
            }

            // 回転のキー列
            node.rotations.reserve(channel->mNumRotationKeys);
            for (unsigned int k = 0; k < channel->mNumRotationKeys; ++k) // キーごとに時刻（tick）と回転を写す
            {
                const aiQuatKey& key = channel->mRotationKeys[k];
                // glm::quatの引数順は(w, x, y, z) aiQuaternionのメンバ並びと違う
                node.rotations.push_back(
                    {static_cast<float>(key.mTime), glm::quat(key.mValue.w, key.mValue.x, key.mValue.y, key.mValue.z)});
            }

            // スケールのキー列
            node.scales.reserve(channel->mNumScalingKeys);
            for (unsigned int k = 0; k < channel->mNumScalingKeys; ++k) // キーごとに時刻（tick）とスケールを写す
            {
                const aiVectorKey& key = channel->mScalingKeys[k];
                node.scales.push_back({static_cast<float>(key.mTime), {key.mValue.x, key.mValue.y, key.mValue.z}});
            }
            // 再生時にノード名からキー列を引けるように登録する
            animation.channels[channel->mNodeName.C_Str()] = std::move(node);
        }
        animations_.push_back(std::move(animation));
    }

    if (!animations_.empty()) // 1本でもあれば PlayAnimationで指定されるまで先頭のものを再生する
        activeAnimation_ = 0;
}

// glm::mat4 Model::nodeTransform(const ModelNode &node, float time) const {
//     if (activeAnimation_ < 0) return node.localTransform;
//
//     const Animation &animation = animations_[activeAnimation_];
//     const auto found = animation.channels.find(node.name);
//     if (found == animation.channels.end()) return node.localTransform;
//
//     const NodeAnimation &channel = found->second;
//     const glm::vec3 position = sampleVec3(channel.positions, time, glm::vec3(0.0f));
//     const glm::quat rotation = sampleQuat(channel.rotations, time);
//     const glm::vec3 scale = sampleVec3(channel.scales, time, glm::vec3(1.0f));
//
//     return glm::translate(glm::mat4(1.0f), position) * glm::mat4_cast(rotation) * glm::scale(glm::mat4(1.0f), scale);
// }

NodePose Model::nodePose(const ModelNode& node, float time) const
{
    NodePose pose;
    // 再生するアニメーションが無ければ バインドポーズの行列を移動 回転 スケールに分解して使う
    if (activeAnimation_ < 0)
    {
        glm::vec3 skew;
        glm::vec4 perspective;
        glm::decompose(node.localTransform, pose.scale, pose.rotation, pose.translation, skew, perspective);
        return pose;
    }

    const Animation& animation = animations_[activeAnimation_];
    const auto found = animation.channels.find(node.name);
    // 再生中のアニメーションが動かさないノードは バインドポーズを使う
    if (found == animation.channels.end())
    {
        glm::vec3 skew;
        glm::vec4 perspective;
        glm::decompose(node.localTransform, pose.scale, pose.rotation, pose.translation, skew, perspective);
        return pose;
    }
    // アニメーションが動かすノードは キー列を補間してtimeでの姿勢を求める
    const NodeAnimation& channel = found->second;
    pose.translation = sampleVec3(channel.positions, time, glm::vec3(0.0f));
    pose.rotation = sampleQuat(channel.rotations, time);
    pose.scale = sampleVec3(channel.scales, time, glm::vec3(1.0f));
    return pose;
}

glm::mat4 Model::nodePoseToMatrix(const NodePose& pose) const
{
    // 行列は右から順に効くので スケール → 回転 → 移動 の順に適用される
    return glm::translate(glm::mat4(1.0f), pose.translation) * glm::mat4_cast(pose.rotation) *
           glm::scale(glm::mat4(1.0f), pose.scale);
}

void Model::updateBoneMatrices(const ModelNode& node, const glm::mat4& parentTransform, float time)
{
    // ルートノードには親がないので 掛けても影響がないglm::mat4(1.0f)を第二引数として渡す

    // ノードにはボーンではないものも含まれるので 対応するボーンがあるかを調べておく
    const auto found = bones_.find(node.name);
    // 指定ノードの角度等を取り出す
    NodePose& currentPose = currentPose_[node.name] = nodePose(node, time);

    // 前のポーズとブレンドする
    // 重みは0で切り替え前 1で切り替え後の姿勢を表し 1未満の間がクロスフェード中
    if (blendWeight_ < 1.0f)
    {
        // 切り替え前の姿勢が記録されているノードだけを混ぜる
        if (blendSourcePose_.find(node.name) != blendSourcePose_.end())
        {
            const NodePose& sourcePose = blendSourcePose_.at(node.name);
            NodePose blendedPose;
            // 切り替え前の姿勢と混ぜる
            blendedPose.translation = glm::mix(sourcePose.translation, currentPose.translation, blendWeight_);
            blendedPose.rotation = glm::slerp(sourcePose.rotation, currentPose.rotation, blendWeight_);
            blendedPose.scale = glm::mix(sourcePose.scale, currentPose.scale, blendWeight_);
            currentPose_[node.name] = blendedPose;
        }
    }
    // 親ノードの行列をかけてグローバルでの変換行列を作る
    const glm::mat4 globalTransform = parentTransform * nodePoseToMatrix(currentPose);

    // スキンの行列を作る
    if (found != bones_.end())
    {
        const BoneInfo& info = found->second;
        // globalInverseを掛けた分 drawNode側でスキンメッシュにroot_.localTransformを掛け直して辻褄を合わせる
        // 右から順に メッシュ空間 → ボーン空間 → 動かした後の位置 → ルート基準の空間 と変換する
        boneMatrices_[info.index] = globalInverseTransform_ * globalTransform * info.offset;
    }
    // 子ボーンで同じ処理を再帰的に行う
    for (const ModelNode& child : node.children)
        updateBoneMatrices(child, globalTransform, time);
}

void Model::UpdateAnimation(float deltaTime)
{
    // 再生するアニメーションかボーンを持たないモデルは更新の対象外
    if (activeAnimation_ < 0 || boneMatrices_.empty())
        return;

    const Animation& animation = animations_[activeAnimation_];
    // 経過秒をtickに換算して再生位置を進める
    animationTime_ += deltaTime * animation.ticksPerSecond * playbackSpeed_;

    // クロスフェードの進み具合を0〜1の重みにする こちらはtickではなく秒で測る
    blendElapsedTime_ += deltaTime;

    blendWeight_ = std::min(blendElapsedTime_ / kBlendDuration, 1.0f);

    // 単発再生は末尾で止めて 最後の姿勢を保つ
    if (!isLoopAnimation_ && isAnimationFinished())
        animationTime_ = animation.duration;

    // ループ再生は末尾を超えた分だけ先頭から進める 長さ0のアニメーションは剰余を取れないので除く
    if (isLoopAnimation_ && animation.duration > 0.0f)
        animationTime_ = std::fmod(animationTime_, animation.duration);

    // 進めた再生位置でボーン行列を作り直し GPUへ送る
    updateBoneMatrices(root_, glm::mat4(1.0f), animationTime_);
    uploadBoneMatrices();
}
