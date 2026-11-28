#include "app/Callbacks.h"
#include "scene/Camera.h"
#include "app/Gui.h"
#include "app/InputState.h"
#include "app/Mouse.h"
#include "render/Scene.h"
#include "gl/Shader.h"
#include "app/Window.h"
#include "debug/startup_timer.h"

#include <imgui.h>

constexpr int SCR_WIDTH = 1600;
constexpr int SCR_HEIGHT = 900;

std::shared_ptr<Camera> camera = std::make_shared<Camera>();
std::shared_ptr<MouseState> mouse = std::make_shared<MouseState>();
std::shared_ptr<InputState> input = std::make_shared<InputState>();
float heightScale = 0.1f; // Parallax Mapping の強さ（矢印キー↑↓で調整）
int main(void) {
    // インスタンスを作成
    std::unique_ptr<Window> window;
    gl::MeasureStartupStage("window",[&window](){ // Window の生成時間を計測
        window = std::make_unique<Window>(SCR_WIDTH, SCR_HEIGHT, "learnopengl");
    });
    std::unique_ptr<Scene> scene;
    gl::MeasureStartupStage("Scene", [&scene, &window]() {
        scene = std::make_unique<Scene>(camera, window->GetWidth(), window->GetHeight());
    });
    // ImGui は既存のコールバックを保存して連鎖させるので 必ず登録がすべて済んだ後に生成する
    std::unique_ptr<Gui> gui;
    gl::MeasureStartupStage("GUI", [&gui, &window]() {
        gui = std::make_unique<Gui>(window->Get());
    });

    struct {
        float delta = 0.0f, last = 0.0f;
    } frametime; // ループごとの経過時間を確認する構造体

    // UI は Scene の描画結果に重ねるため gui->Render() は最後に呼ぶ
    while (!window->ShouldClose()) {
        float currentFrame = static_cast<float>(glfwGetTime());
        // ポーズ中は経過時間を止める last の更新は止めないこと（復帰の1フレームに全時間が乗る）
        frametime.delta = input->IsPaused() ? 0.0f : currentFrame - frametime.last;
        frametime.last = currentFrame;

        if (input->ConsumeModeChanged()) {
            window->SetCursorCaptured(input->IsGameplay());
            mouse->Reset();
        }

        processInput(window->Get(), frametime.delta, scene->PlayerCharacter(), scene->Colliders());

        // SetFollowTarget は processInput の後に呼ぶ 前だとカメラが1フレーム遅れて追従した
        if (const glm::vec3 *target = scene->FollowTargetPosition())
            camera->SetFollowTarget(*target);

        camera->Update(frametime.delta);

        // ImGui:: の呼び出しより前に必ず1回
        gui->NewFrame();

        // FPS だけは常時表示する NoInputs なのでカーソルを掴んだままでも掴まれない
        {
            const ImGuiViewport *viewport = ImGui::GetMainViewport();
            ImGui::SetNextWindowPos(
                ImVec2(viewport->WorkPos.x + viewport->WorkSize.x - 10.0f,
                       viewport->WorkPos.y + 10.0f),
                ImGuiCond_Always, ImVec2(1.0f, 0.0f));
            ImGui::SetNextWindowBgAlpha(0.35f);
            ImGui::Begin("FPS", nullptr,
                         ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove |
                             ImGuiWindowFlags_NoInputs |
                             ImGuiWindowFlags_NoSavedSettings |
                             ImGuiWindowFlags_AlwaysAutoResize);
            ImGui::Text("%.1f FPS (%.2f ms)", ImGui::GetIO().Framerate,
                        1000.0f / ImGui::GetIO().Framerate);
            ImGui::Separator();

            // 表示している値は数フレーム前のもの GPU の完了を待たないため
            const gl::GpuProfiler &profiler = scene->Profiler();
            for (std::size_t i = 0; i < gl::GpuProfiler::kPassCount; ++i) {
                const gl::GpuPass pass = static_cast<gl::GpuPass>(i);
                ImGui::Text("%-9s %6.3f ms", gl::GpuProfiler::Name(pass), profiler.Milliseconds(pass));
            }
            ImGui::Separator();
            ImGui::Text("%-9s %6.3f ms", "GPU total", profiler.TotalMilliseconds());
            ImGui::End();
        }

        // 操作を伴う UI はポーズ中だけ NewFrame / Render は毎フレーム呼び続ける
        if (input->IsPaused()) {
            ImGui::Begin("Paused");
            {
                ImGui::Text("Esc: resume");
                if (ImGui::Button("Exit"))
                    glfwSetWindowShouldClose(window->Get(), GLFW_TRUE);
            }
            ImGui::End();

            // TODO(Phase 4): ライトや SSAO のパラメータもここに追加する
            ImGui::Begin("Debug");
            {
                ImGui::Text("Camera: %s  [F] to toggle",
                            camera->Mode() == CameraMode::ThirdPerson ? "Third person" : "Free look");
                const glm::vec3 viewPos = camera->GetViewPosition();
                const glm::vec3 viewFront = camera->GetViewFront();
                ImGui::Text("pos (%.2f, %.2f, %.2f)  front (%.2f, %.2f, %.2f)", viewPos.x, viewPos.y, viewPos.z,
                            viewFront.x, viewFront.y, viewFront.z);
                ImGui::Separator();

                static const char *kDebugModes[] = {
                    "0: Normal lighting",
                    "1: Shadow (light 0)",
                    "2: shadowMap[0] raw",
                    "3: G-Buffer Albedo",
                    "4: G-Buffer Normal",
                    "5: G-Buffer Position",
                    "6: Split view",
                    "7: SSAO",
                    "8: Shadow color[0]",
                    "9: G-Buffer Metallic",
                    "10: G-Buffer Roughness",
                    "11: IBL Irradiance",
                    "12: IBL Prefilter",
                    "13: IBL BRDF LUT",
                    "14: SDF visibility",
                    "15: SDF soft shadow (light 0)",
                    "16: SDF steps",
                    "17: SDF spec visibility",
                    "18: SDF spec steps",
                    "19: SDF spec visibility (half-res)"
                };
                gl::RenderSettings &settings = scene->Settings();
                ImGui::Combo("View", &settings.debugMode, kDebugModes,
                             IM_ARRAYSIZE(kDebugModes));

                // G-Buffer や AO を見るときはトーンマッピングを切らないと階調が潰れる
                ImGui::Checkbox("Raw output (skip tonemap/bloom)",
                                &settings.debugRawOutput);
                ImGui::Checkbox("Show collision shape", &settings.debugCollision);
                ImGui::Checkbox("Checker floor", &settings.debugCheckerFloor);
                ImGui::SameLine();
                ImGui::Checkbox("Invert", &settings.debugCheckerInvert);
                ImGui::Separator();

                ImGui::Checkbox("Planar reflection (floor)", &settings.planarReflection);
                if (settings.planarReflection) {
                    ImGui::Indent();
                    ImGui::Checkbox("Apply SDF specular occlusion", &settings.floorSdfSpecularOcclusion);
                    // GL のテクスチャは下が原点なので UV を上下反転する
                    ImGui::Image((ImTextureID)(intptr_t)scene->ReflectionColor(), ImVec2(320, 180), ImVec2(0, 1),
                                 ImVec2(1, 0));
                    ImGui::Unindent();
                }
                ImGui::Separator();

                ImGui::SliderFloat(("SDF azimuth"), &settings.sdfDebugAzimuthDegrees, -180.0f, 180.0f);
                ImGui::SliderFloat("SDF elevation", &settings.sdfDebugElevationDegrees, -90.0f, 90.0f);

                ImGui::SliderFloat("SSAO strength", &settings.ssaoStrength, 0.0f, 1.0f);
                ImGui::SliderFloat("SDF occlusion", &settings.sdfOcclusionStrength, 0.0f, 1.0f);
                ImGui::SliderFloat("SDF shadow", &settings.sdfShadowStrength, 0.0f, 1.0f);
                ImGui::Checkbox("Static casters in shadow map", &settings.shadowMapStaticCasters);
                // IBL 化で基準が「空の平均輝度」に変わり 1.0 では足りなくなった
                ImGui::SliderFloat("Ambient", &settings.ambientStrength, 0.0f, 5.0f);
                ImGui::SliderFloat("Direct light", &settings.directLightStrength, 0.0f, 1.0f);
                ImGui::SliderFloat("Bloom", &settings.bloomStrength, 0.0f, 2.0f);
                ImGui::SliderFloat("Exposure", &settings.exposure, 0.05f, 5.0f);
                ImGui::Separator();

                // metallic は物理的には 0 か 1 の二択 中間は錆びた鉄のような混在時のみ
                ImGui::SliderFloat("Metallic: cube", &settings.cubeMaterial.metallic, 0.0f, 1.0f);
                ImGui::SliderFloat("Metallic: floor", &settings.floorMaterial.metallic, 0.0f, 1.0f);
                ImGui::SliderFloat("Metallic: wall", &settings.wallMaterial.metallic, 0.0f, 1.0f);
                ImGui::SliderFloat("Metallic: window", &settings.windowMaterial.metallic, 0.0f, 1.0f);
                ImGui::Separator();

                // 下限を 0 にしない GGX の分布が発散して真っ白な点が出る
                ImGui::SliderFloat("Roughness: cube", &settings.cubeMaterial.roughness, 0.05f, 1.0f);
                ImGui::SliderFloat("Roughness: floor", &settings.floorMaterial.roughness, 0.05f, 1.0f);
                ImGui::SliderFloat("Roughness: wall", &settings.wallMaterial.roughness, 0.05f, 1.0f);
                ImGui::SliderFloat("Roughness: window", &settings.windowMaterial.roughness, 0.05f, 1.0f);
                ImGui::SliderFloat("Roughness: glass", &settings.glassMaterial.roughness, 0.05f, 1.0f);
            }
            ImGui::End();
        }

        // ポーズ中も描画を続ける 飛ばすと SwapBuffers() の待ちが消えてループが全力で回る
        scene->Render(frametime.delta, heightScale);

        // Scene::Render() に入れるとパスの途中で UI を描くことになる
        gui->Render();

        window->SwapBuffers();
        window->PollEvents();
    }

    scene->Profiler().PrintSummary();
}
