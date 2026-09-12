#include "plugin.h"

#include "components.h"

#include <cmath>

#include "ecs/resources.h"
#include "input/input.h"
#include "input/keybinds.h"
#include "physics/physics.h"
#include "plugins/camera_plugin.h"
#include "renderer/renderer.h"
#include "resources/primitive_mesh.h"
#include "scene/scene_manager.h"

#include <entt/entt.hpp>
#include <imgui.h>
#include <random>

namespace {
uint32_t gEnemyMesh{UINT32_MAX};
uint32_t gEnemyMat{UINT32_MAX};
uint32_t gHitMat{UINT32_MAX};

void ensureMeshes(SceneManager& scene, Renderer& renderer) {
    if (gEnemyMesh != UINT32_MAX) {
        return;
    }
    auto& buf = renderer.getBufferManager();
    auto& texMgr = renderer.getTextureManager();
    auto& matMgr = renderer.getMaterialManager();
    VkCommandBuffer cmd = renderer.beginSingleTimeCommands();
    constexpr uint32_t W = 256, H = 256;
    std::vector<uint8_t> px(static_cast<size_t>(W) * static_cast<size_t>(H) * 4);
    for (uint32_t y = 0; y < H; y++) {
        for (uint32_t x = 0; x < W; x++) {
            bool cx = ((x / 32) % 2) == 0, cy = ((y / 32) % 2) == 0;
            bool ch = cx ^ cy;
            uint8_t r = ch ? 210 : 30, g = ch ? 40 : 10, b = ch ? 40 : 10;
            if (x % 32 == 0 || y % 32 == 0) {
                r = g = b = 60;
            }
            size_t i = static_cast<size_t>(y) * static_cast<size_t>(W) * 4 + static_cast<size_t>(x) * 4;
            px[i] = r;
            px[i + 1] = g;
            px[i + 2] = b;
            px[i + 3] = 255;
        }
    }
    uint32_t tex = texMgr.loadFromPixels(px.data(), W, H, 4, cmd, true);
    PbrMaterial mat{};
    mat.albedoTexture = tex;
    mat.albedoFactor = glm::vec4(1);
    mat.metallicFactor = 0.0f;
    mat.roughnessFactor = 0.6f;
    gEnemyMat = matMgr.addMaterial(mat);
    PbrMaterial hm{};
    hm.albedoFactor = glm::vec4(1.0f, 0.9f, 0.2f, 1.0f);
    hm.metallicFactor = 0.0f;
    hm.roughnessFactor = 0.4f;
    gHitMat = matMgr.addMaterial(hm);
    auto [verts, idx] = buildCube(glm::vec3(0.5f));
    MeshData md;
    MeshPrimitive prim{};
    prim.vertexBuffer = buf.createVertexBuffer(verts);
    prim.indexBuffer = buf.createIndexBuffer(idx);
    prim.indexCount = static_cast<uint32_t>(idx.size());
    prim.materialIndex = gEnemyMat;
    prim.aabbMin = glm::vec3(-0.5f);
    prim.aabbMax = glm::vec3(0.5f);
    prim.hasBounds = true;
    md.primitives.push_back(prim);
    gEnemyMesh = scene.addMesh(std::move(md));
    renderer.endSingleTimeCommands(cmd);
    texMgr.freePendingStaging();
}

void spawnOne(entt::registry& reg, SceneManager& scene, Renderer& renderer, PhysicsWorld& physics, std::mt19937& rng) {
    ensureMeshes(scene, renderer);
    const auto& prim = scene.getMeshes()[gEnemyMesh].primitives[0];
    std::uniform_real_distribution<float> ang(0, 6.2831853f);
    std::uniform_real_distribution<float> rad(14.0f, 20.0f);
    float a = ang(rng), r = rad(rng);
    glm::vec3 pos(std::cosf(a) * r, 0.6f, std::sinf(a) * r);
    std::uniform_real_distribution<float> spd(3.0f, 5.0f);
    entt::entity e = reg.create();
    auto& tr = reg.emplace<TransformComponent>(e);
    tr.position = pos;
    tr.rotation = glm::quat(1, 0, 0, 0);
    tr.scale = glm::vec3(1);
    tr.world = tr.localMatrix();
    reg.emplace<NameComponent>(e, "enemy");
    reg.emplace<HierarchyComponent>(e);
    reg.emplace<EnemyTag>(e, EnemyTag{.speed = spd(rng), .hitFlash = 0});
    MeshRendererComponent mrc;
    mrc.meshIndex = static_cast<int>(gEnemyMesh);
    mrc.materialIndex = prim.materialIndex;
    mrc.aabbMin = prim.aabbMin;
    mrc.aabbMax = prim.aabbMax;
    mrc.hasBounds = true;
    reg.emplace<MeshRendererComponent>(e, mrc);
    RigidbodyComponent rb;
    rb.shape = RigidbodyComponent::Shape::BOX;
    rb.halfExtents = glm::vec3(0.5f);
    rb.isStatic = false;
    rb.restitution = 0.32f;
    rb.friction = 0.22f;
    reg.emplace<RigidbodyComponent>(e, rb);
    auto& pb = reg.emplace<PhysicsBodyComponent>(e);
    auto bid = physics.createBox(rb.halfExtents, pos, tr.rotation, false, rb.restitution, rb.friction);
    pb.bodyId = bid.GetIndexAndSequenceNumber();
    pb.isValid = true;
    physics.setBodyEntity(bid, e);
}

void destroyEnemy(entt::registry& reg, PhysicsWorld& physics, entt::entity e) {
    if (!reg.valid(e)) {
        return;
    }
    if (reg.all_of<PhysicsBodyComponent>(e)) {
        auto& pb = reg.get<PhysicsBodyComponent>(e);
        if (pb.isValid) {
            physics.removeBody(JPH::BodyID(pb.bodyId));
        }
    }
    reg.destroy(e);
}

void triggerShake(entt::registry& reg, float intensity, float duration) {
    for (auto e : reg.view<TransformComponent, CameraController, ActiveCameraTag>()) {
        if (reg.all_of<CameraShake>(e)) {
            reg.remove<CameraShake>(e);
        }
        reg.emplace<CameraShake>(
            e, CameraShake{.intensity = intensity, .duration = duration, .elapsed = 0, .frequency = 25});
    }
}
}  // namespace

void CubeChasePlugin::build(World& world, Schedule& schedule) {
    auto* scene = world.registry.ctx().get<SceneManager*>();
    auto* renderer = world.registry.ctx().get<Renderer*>();
    auto* physics = world.registry.ctx().get<PhysicsWorld*>();
    world.registry.ctx().emplace<GameState>(GameState{});
    schedule.addSystem(Stage::Startup, [](entt::registry& reg) -> void {
        for (auto e : reg.view<ActiveCameraTag>()) {
            if (!reg.all_of<ChasePlayerTag>(e)) {
                reg.emplace<ChasePlayerTag>(e);
            }
        }
    });

    if (scene && renderer && physics) {
        std::mt19937 rng{std::random_device{}()};
        for (int i = 0; i < 12; i++) {
            spawnOne(world.registry, *scene, *renderer, *physics, rng);
        }
        auto& gs = world.registry.ctx().get<GameState&>();
        gs.enemiesAlive = 12;
    }

    if (renderer) {
        Renderer* r = renderer;
        r->setGameHudCallback([&reg = world.registry]() -> void {
            auto* gs = reg.ctx().find<GameState>();
            if (!gs) {
                return;
            }
            GameState& s = *gs;
            float cd = 0, cdMax = 0.18f;
            auto hp = static_cast<float>(s.health);
            bool onGround = true;
            float spd = 0;
            for (auto e : reg.view<ActiveCameraTag, PlayerState>()) {
                auto& ps = reg.get<PlayerState>(e);
                cd = ps.shootCd;
                onGround = ps.onGround;
                spd = glm::length(ps.horizVel);
                break;
            }
            ImGuiStyle& st = ImGui::GetStyle();
            float pad = 10.0f;
            float rw = ImGui::GetIO().DisplaySize.x * 0.5f - pad * 1.5f;
            ImGui::SetNextWindowPos(ImVec2(ImGui::GetIO().DisplaySize.x * 0.5f + pad * 0.5f, pad), ImGuiCond_Always);
            ImGui::SetNextWindowSize(ImVec2(rw, 0), ImGuiCond_Always);
            ImGui::SetNextWindowBgAlpha(0.72f);
            ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 10.0f);
            ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(14, 10));
            ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(14, 6));
            ImGui::Begin("TopHUD", nullptr,
                         ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_AlwaysAutoResize |
                             ImGuiWindowFlags_NoMove);
            ImVec4 hpCol = hp > 60   ? ImVec4(0.3f, 0.95f, 0.4f, 1)
                           : hp > 30 ? ImVec4(1, 0.85f, 0.2f, 1)
                                     : ImVec4(1, 0.25f, 0.25f, 1);
            ImGui::TextColored(ImVec4(0.9f, 0.9f, 0.95f, 1), "SCORE");
            ImGui::SameLine();
            ImGui::TextColored(ImVec4(1, 0.95f, 0.4f, 1), "%04d", s.score);
            ImGui::SameLine();
            ImGui::Dummy(ImVec2(10, 0));
            ImGui::SameLine();
            ImGui::TextDisabled("|");
            ImGui::SameLine();
            ImGui::TextColored(ImVec4(0.7f, 0.8f, 1, 1), "WAVE %d", s.wave);
            ImGui::SameLine();
            char buf[32];
            snprintf(buf, sizeof(buf), " %d LEFT", s.enemiesAlive);
            ImGui::TextDisabled("%s", buf);
            float avail = ImGui::GetContentRegionAvail().x;
            ImGui::SameLine(ImGui::GetWindowWidth() - 230);
            ImGui::TextColored(hpCol, "HP %d", static_cast<int>(hp));
            ImGui::SameLine();
            ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, 4.0f);
            ImVec2 barSz(110, 10);
            float hpFrac = glm::clamp(hp / 100.0f, 0.0f, 1.0f);
            ImVec2 p0 = ImGui::GetCursorScreenPos();
            ImDrawList* dl = ImGui::GetWindowDrawList();
            dl->AddRectFilled(p0, ImVec2(p0.x + barSz.x, p0.y + barSz.y), IM_COL32(30, 30, 35, 255), 4.0f);
            dl->AddRectFilled(p0, ImVec2(p0.x + barSz.x * hpFrac, p0.y + barSz.y),
                              ImGui::ColorConvertFloat4ToU32(hpCol), 4.0f);
            ImGui::Dummy(barSz);
            ImGui::PopStyleVar();
            if (s.gameOver) {
                ImGui::Separator();
                ImGui::TextColored(ImVec4(1, 0.3f, 0.3f, 1), "  ELIMINATED  ");
                ImGui::SameLine();
                ImGui::TextDisabled("Press R to restart");
                ImGui::SameLine();
                ImGui::TextColored(ImVec4(0.8f, 0.8f, 0.85f, 1), "%.0f spd  %s", spd, onGround ? "GND" : "AIR");
            } else {
                ImGui::SameLine();
                ImGui::TextDisabled("|");
                ImGui::SameLine();
                ImGui::TextColored(onGround ? ImVec4(0.6f, 1, 0.6f, 1) : ImVec4(0.8f, 0.9f, 1, 1), "%s",
                                   onGround ? "GROUNDED" : "AIRBORNE");
                ImGui::SameLine();
                ImGui::TextDisabled("[Space jump  Shift sprint  LCtrl crouch]");
            }
            ImGui::End();
            ImGui::PopStyleVar(3);
            ImGui::SetNextWindowPos(ImVec2(ImGui::GetIO().DisplaySize.x * 0.5f, ImGui::GetIO().DisplaySize.y - 34),
                                    ImGuiCond_Always, ImVec2(0.5f, 0.5f));
            ImGui::SetNextWindowBgAlpha(0.68f);
            ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 8.0f);
            ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(12, 7));
            ImGui::Begin("WepHUD", nullptr,
                         ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_AlwaysAutoResize |
                             ImGuiWindowFlags_NoMove);
            float prog = cdMax > 0 ? glm::clamp(1.0f - cd / cdMax, 0.0f, 1.0f) : 1.0f;
            ImVec4 fc = prog >= 1.0f ? ImVec4(0.4f, 1, 0.5f, 1) : ImVec4(1, 0.75f, 0.2f, 1);
            ImGui::TextColored(ImVec4(0.85f, 0.85f, 0.9f, 1), "RIFLE");
            ImGui::SameLine();
            ImVec2 b0 = ImGui::GetCursorScreenPos();
            ImVec2 bsz(140, 8);
            ImDrawList* dl2 = ImGui::GetWindowDrawList();
            ImGui::Dummy(bsz);
            dl2->AddRectFilled(b0, ImVec2(b0.x + bsz.x, b0.y + bsz.y), IM_COL32(28, 28, 32, 255), 4.0f);
            dl2->AddRectFilled(b0, ImVec2(b0.x + bsz.x * prog, b0.y + bsz.y), ImGui::ColorConvertFloat4ToU32(fc), 4.0f);
            if (prog < 1.0f) {
                dl2->AddRect(b0, ImVec2(b0.x + bsz.x, b0.y + bsz.y), IM_COL32(255, 255, 255, 22), 4.0f);
            }
            ImGui::SameLine();
            if (prog >= 1.0f) {
                ImGui::TextColored(fc, "READY");
            } else {
                char tb[16];
                snprintf(tb, sizeof(tb), "%.2fs", cd);
                ImGui::TextColored(fc, "%s", tb);
            }

            ImGui::End();
            ImGui::PopStyleVar(2);
            float kick = 0;
            for (auto e : reg.view<ActiveCameraTag, PlayerState>()) {
                kick = reg.get<PlayerState>(e).shootCd / cdMax;
                break;
            }
            float spread = 4.0f + kick * 5.0f + spd * 0.35f;
            ImVec2 c = ImVec2(ImGui::GetIO().DisplaySize.x * 0.5f, ImGui::GetIO().DisplaySize.y * 0.5f);
            ImDrawList* fg = ImGui::GetForegroundDrawList();
            float a = kick > 0.5f ? 255 : 210;
            auto col = IM_COL32(255, 255, 255, static_cast<int>(a));
            auto colDim = IM_COL32(255, 255, 255, 90);
            fg->AddLine(ImVec2(c.x - spread - 10, c.y), ImVec2(c.x - spread, c.y), col, 2.2f);
            fg->AddLine(ImVec2(c.x + spread, c.y), ImVec2(c.x + spread + 10, c.y), col, 2.2f);
            fg->AddLine(ImVec2(c.x, c.y - spread - 10), ImVec2(c.x, c.y - spread), col, 2.2f);
            fg->AddLine(ImVec2(c.x, c.y + spread), ImVec2(c.x, c.y + spread + 10), col, 2.2f);
            fg->AddCircleFilled(ImVec2(c.x, c.y), 1.6f, col);
            fg->AddCircle(ImVec2(c.x, c.y), 7.0f + spread * 0.15f, colDim, 18, 1.0f);
        });
    }

    schedule.addSystem(Stage::PreUpdate, [](entt::registry& reg) -> void {
        auto* time = reg.ctx().find<Time>();
        auto* input = reg.ctx().find<InputSystem*>();
        auto* keys = reg.ctx().find<KeybindManager*>();
        auto* mouse = reg.ctx().find<MouseCaptured>();
        if (!time || !input || !keys || !mouse) {
            return;
        }
        float dt = glm::clamp((*time).dt, 0.0f, 0.05f);
        bool cap = (*mouse).captured;
        for (auto e : reg.view<TransformComponent, CameraController, CameraComponent, ActiveCameraTag>()) {
            auto& tr = reg.get<TransformComponent>(e);
            auto& ctrl = reg.get<CameraController>(e);
            auto& cam = reg.get<CameraComponent>(e);
            if (!reg.all_of<PlayerState>(e)) {
                reg.emplace<PlayerState>(e);
            }
            auto& ps = reg.get<PlayerState>(e);
            if (ps.shootCd > 0) {
                ps.shootCd -= dt;
            }
            if (ps.jumpCd > 0) {
                ps.jumpCd -= dt;
            }
            if (ps.coyote > 0) {
                ps.coyote -= dt;
            }
            if (ps.jumpBuf > 0) {
                ps.jumpBuf -= dt;
            }
            if (ps.landingShake > 0) {
                ps.landingShake -= dt;
            }
            if (cap) {
                double mx, my;
                (*input)->getMouseDelta(mx, my);
                if (mx != 0 || my != 0) {
                    float yawAdd = static_cast<float>(mx) * 0.14f;
                    float pitAdd = static_cast<float>(-my) * 0.14f;
                    if (ps.recoilPitch != 0 || ps.recoilYaw != 0) {
                        pitAdd *= 0.85f;
                        yawAdd *= 0.85f;
                    }
                    ctrl.yaw += yawAdd;
                    ctrl.pitch += pitAdd;
                    ctrl.pitch = glm::clamp(ctrl.pitch, -88.0f, 88.0f);
                }
            }
            if (ps.recoilPitch != 0) {
                float rec = ps.recoilPitch;
                ctrl.pitch += rec * dt * 22.0f;
                ps.recoilPitch -= rec * dt * 16.0f;
                if (fabsf(ps.recoilPitch) < 0.01f) {
                    ps.recoilPitch = 0;
                }
            }
            if (ps.recoilYaw != 0) {
                float rec = ps.recoilYaw;
                ctrl.yaw += rec * dt * 22.0f;
                ps.recoilYaw -= rec * dt * 16.0f;
                if (fabsf(ps.recoilYaw) < 0.005f) {
                    ps.recoilYaw = 0;
                }
            }
            glm::vec3 fwd{std::cosf(glm::radians(ctrl.yaw)) * std::cosf(glm::radians(ctrl.pitch)), 0,
                          std::sinf(glm::radians(ctrl.yaw)) * std::cosf(glm::radians(ctrl.pitch))};
            fwd = glm::normalize(fwd);
            glm::vec3 right = glm::normalize(glm::cross(fwd, glm::vec3(0, 1, 0)));
            float f = 0, r = 0;
            if ((*input)->isKeyDown((*keys)->moveForward())) {
                f += 1;
            }
            if ((*input)->isKeyDown((*keys)->moveBack())) {
                f -= 1;
            }
            if ((*input)->isKeyDown((*keys)->moveRight())) {
                r += 1;
            }
            if ((*input)->isKeyDown((*keys)->moveLeft())) {
                r -= 1;
            }
            bool sprint = ((*input)->isKeyDown(340) || (*input)->isKeyDown(344)) && f > 0;
            bool crouch = (*input)->isKeyDown(341);
            if (crouch) {
                sprint = false;
            }
            float targetSpeed = crouch ? 5.0f : sprint ? 13.5f : 8.2f;
            glm::vec2 wish{0};
            if (f != 0 || r != 0) {
                glm::vec3 wd = fwd * f + right * r;
                if (glm::length(wd) > 0) {
                    wd = glm::normalize(wd);
                }
                wish = glm::vec2(wd.x, wd.z) * targetSpeed;
            }
            float accel = ps.onGround ? (glm::length(wish) > 0 ? 42.0f : 34.0f) : 26.0f;
            float t = 1.0f - std::exp(-accel * dt);
            ps.horizVel = glm::mix(ps.horizVel, wish, t);
            if (glm::length(ps.horizVel) > targetSpeed + 1e-3) {
                ps.horizVel = glm::normalize(ps.horizVel) * targetSpeed;
            }
            if (ps.onGround && glm::length(wish) == 0 && glm::length(ps.horizVel) < 0.18f) {
                ps.horizVel = glm::vec2(0);
            }
            glm::vec3 delta{ps.horizVel.x * dt, 0, ps.horizVel.y * dt};
            if (ps.recoilKick != 0) {
                glm::vec3 front =
                    glm::normalize(glm::vec3(std::cosf(glm::radians(ctrl.yaw)) * std::cosf(glm::radians(ctrl.pitch)),
                                             std::sinf(glm::radians(ctrl.pitch)),
                                             std::sinf(glm::radians(ctrl.yaw)) * std::cosf(glm::radians(ctrl.pitch))));
                delta += front * ps.recoilKick * dt * -6.0f;
                ps.recoilKick -= ps.recoilKick * dt * 18.0f;
                if (fabsf(ps.recoilKick) < 0.001f) {
                    ps.recoilKick = 0;
                }
            }
            tr.position += delta;
            tr.position.x = glm::clamp(tr.position.x, -24.0f, 24.0f);
            tr.position.z = glm::clamp(tr.position.z, -24.0f, 24.0f);
            bool wantJumpPress = (*input)->isJustPressed((*keys)->moveUp());
            if (wantJumpPress) {
                ps.jumpBuf = 0.14f;
            }
            constexpr float G = -24.0f;
            constexpr float GROUND_Y = 1.7f;
            ps.vy += G * dt;
            tr.position.y += ps.vy * dt;
            bool wasGround = ps.onGround;
            if (tr.position.y <= GROUND_Y) {
                if (!wasGround && ps.vy < -4.0f) {
                    ps.landingShake = glm::clamp((-ps.vy - 4.0f) / 8.0f, 0.0f, 1.0f) * 0.22f;
                }
                tr.position.y = GROUND_Y;
                if (ps.vy < 0) {
                    ps.vy = 0;
                }
                ps.onGround = true;
                ps.coyote = 0.12f;
            } else {
                ps.onGround = false;
            }
            bool canJump = (ps.onGround || ps.coyote > 0) && ps.jumpBuf > 0 && ps.jumpCd <= 0;
            if (canJump) {
                ps.vy = 8.4f;
                if (crouch) {
                    ps.vy *= 0.85f;
                }
                ps.onGround = false;
                ps.coyote = 0;
                ps.jumpBuf = 0;
                ps.jumpCd = 0.12f;
                ps.bobPhase = 0;
            }
            float horizSpeed = glm::length(ps.horizVel);
            float bobAmp = 0, bobFreq = 0;
            if (ps.onGround && horizSpeed > 0.3f) {
                bobFreq = crouch ? 7.0f : sprint ? 10.2f : 8.4f;
                bobAmp = crouch ? 0.022f : sprint ? 0.048f : 0.032f;
                bobAmp *= glm::clamp(horizSpeed / targetSpeed, 0.0f, 1.0f);
                ps.bobPhase += dt * bobFreq;
            } else {
                ps.bobPhase = glm::mix(ps.bobPhase, 0.0f, dt * 6.0f);
            }
            float bobY = sinf(ps.bobPhase) * bobAmp;
            float bobX = cosf(ps.bobPhase * 0.5f) * bobAmp * 0.6f;
            float landOff = sinf(ps.landingShake * 45.0f) * ps.landingShake * 0.5f;
            if (ps.onGround) {
                bobY += landOff;
            }
            float targetFov = ps.fovBase + (sprint ? 7.0f : 0.0f) - (crouch ? 2.0f : 0.0f);
            ps.sprintT = glm::mix(ps.sprintT, sprint ? 1.0f : 0.0f, dt * 10.0f);
            targetFov += ps.sprintT * 1.5f;
            ps.fovCur = glm::mix(ps.fovCur, targetFov, dt * 14.0f);
            cam.fov = ps.fovCur;
            glm::vec3 basePos = tr.position;
            tr.position.y += bobY;
            tr.position.x += bobX * right.x * 0.12f;
            tr.position.z += bobX * right.z * 0.12f;
            tr.world = tr.localMatrix();
            tr.position = basePos;
            tr.rotation = glm::quat(glm::vec3(glm::radians(ctrl.pitch), glm::radians(ctrl.yaw), 0.0f));
        }
    });

    schedule.addSystem(Stage::Update, [](entt::registry& reg) -> void {
        auto* physics = reg.ctx().find<PhysicsWorld*>();
        auto* input = reg.ctx().find<InputSystem*>();
        auto* keys = reg.ctx().find<KeybindManager*>();
        auto* mouse = reg.ctx().find<MouseCaptured>();
        auto* time = reg.ctx().find<Time>();
        auto* gs = reg.ctx().find<GameState>();
        auto* scene = reg.ctx().find<SceneManager*>();
        auto* renderer = reg.ctx().find<Renderer*>();
        if (!physics || !input || !keys || !mouse || !time || !gs || !scene || !renderer) {
            return;
        }
        float dt = (*time).dt;
        GameState& s = *gs;
        PhysicsWorld& phy = **physics;
        SceneManager& sc = **scene;
        Renderer& rd = **renderer;

        if (s.gameOver) {
            if ((*input)->isJustPressed((*keys)->resetKey())) {
                std::vector<entt::entity> toKill;
                for (auto e : reg.view<EnemyTag>()) {
                    toKill.push_back(e);
                }
                for (auto e : toKill) {
                    destroyEnemy(reg, phy, e);
                }
                s.score = 0;
                s.health = 100;
                s.wave = 1;
                s.gameOver = false;
                std::mt19937 rng{std::random_device{}()};
                for (int i = 0; i < 12; i++) {
                    spawnOne(reg, sc, rd, phy, rng);
                }
                s.enemiesAlive = 12;
            }
            return;
        }

        entt::entity cam = entt::null;
        for (auto e : reg.view<ActiveCameraTag>()) {
            cam = e;
            break;
        }
        if (cam == entt::null || !reg.valid(cam) || !reg.all_of<TransformComponent>(cam)) {
            return;
        }
        glm::vec3 playerPos = reg.get<TransformComponent>(cam).position;

        for (auto e : reg.view<EnemyTag, TransformComponent, PhysicsBodyComponent>()) {
            auto& tag = reg.get<EnemyTag>(e);
            auto& pb = reg.get<PhysicsBodyComponent>(e);
            if (!pb.isValid) {
                continue;
            }
            JPH::BodyID bid(pb.bodyId);
            glm::vec3 cur = phy.getBodyPosition(bid);
            glm::vec3 dir = playerPos - cur;
            dir.y = 0;
            float len = glm::length(dir);
            if (len < 0.01f) {
                continue;
            }
            dir /= len;
            if (tag.hitFlash > 0) {
                tag.hitFlash -= dt;
            }
            float dist = glm::distance(cur, playerPos);
            if (dist < 1.6f) {
                s.health -= 8;
                triggerShake(reg, 0.14f, 0.18f);
                destroyEnemy(reg, phy, e);
                s.enemiesAlive--;
                std::mt19937 rng{std::random_device{}()};
                std::uniform_real_distribution<float> a(0, 6.2831853f), rr(14, 20);
                float ang = a(rng), rad = rr(rng);
                glm::vec3 np(std::cosf(ang) * rad, 0.6f, std::sinf(ang) * rad);
                std::uniform_real_distribution<float> spd(3.0f, 5.0f);
                entt::entity ne = reg.create();
                auto& tr = reg.emplace<TransformComponent>(ne);
                tr.position = np;
                tr.rotation = glm::quat(1, 0, 0, 0);
                tr.scale = glm::vec3(1);
                tr.world = tr.localMatrix();
                reg.emplace<NameComponent>(ne, "enemy");
                reg.emplace<HierarchyComponent>(ne);
                reg.emplace<EnemyTag>(ne, EnemyTag{.speed = spd(rng), .hitFlash = 0});
                const auto& prim = sc.getMeshes()[gEnemyMesh].primitives[0];
                MeshRendererComponent mrc;
                mrc.meshIndex = static_cast<int>(gEnemyMesh);
                mrc.materialIndex = prim.materialIndex;
                mrc.aabbMin = prim.aabbMin;
                mrc.aabbMax = prim.aabbMax;
                mrc.hasBounds = true;
                reg.emplace<MeshRendererComponent>(ne, mrc);
                RigidbodyComponent rb;
                rb.shape = RigidbodyComponent::Shape::BOX;
                rb.halfExtents = glm::vec3(0.5f);
                reg.emplace<RigidbodyComponent>(ne, rb);
                auto& npb = reg.emplace<PhysicsBodyComponent>(ne);
                auto nb = phy.createBox(rb.halfExtents, np, tr.rotation, false, 0.32f, 0.22f);
                npb.bodyId = nb.GetIndexAndSequenceNumber();
                npb.isValid = true;
                phy.setBodyEntity(nb, ne);
                s.enemiesAlive++;
                if (s.health <= 0) {
                    s.health = 0;
                    s.gameOver = true;
                }
                continue;
            }
            glm::vec3 pVel{0};
            for (auto pe : reg.view<ActiveCameraTag, PlayerState>()) {
                auto& pps = reg.get<PlayerState>(pe);
                pVel = glm::vec3(pps.horizVel.x, pps.vy * 0.12f, pps.horizVel.y);
                break;
            }
            glm::vec3 predPos = playerPos + pVel * 0.42f;
            glm::vec3 pdir = predPos - cur;
            pdir.y = 0;
            if (glm::length(pdir) > 0.01f) {
                dir = glm::normalize(pdir);
            }
            glm::vec3 curVel = phy.getLinearVelocity(bid);
            glm::vec3 target = dir * tag.speed;
            float steer = 12.0f;
            float st = 1.0f - std::exp(-steer * dt);
            curVel.x = glm::mix(curVel.x, target.x, st);
            curVel.z = glm::mix(curVel.z, target.z, st);
            if (cur.y < 0.5f) {
                curVel.y = 3.2f;
            } else {
                curVel.y *= 0.92f;
            }
            phy.setLinearVelocity(bid, curVel);
            if (reg.all_of<MeshRendererComponent>(e)) {
                auto& mrc = reg.get<MeshRendererComponent>(e);
                mrc.materialIndex = tag.hitFlash > 0 ? gHitMat : gEnemyMat;
            }
        }

        if ((*mouse).captured && reg.all_of<CameraController>(cam)) {
            auto& tr = reg.get<TransformComponent>(cam);
            auto& ctrl = reg.get<CameraController>(cam);
            if (!reg.all_of<PlayerState>(cam)) {
                reg.emplace<PlayerState>(cam);
            }
            auto& ps = reg.get<PlayerState>(cam);
            glm::vec3 front{std::cosf(glm::radians(ctrl.yaw)) * std::cosf(glm::radians(ctrl.pitch)),
                            std::sinf(glm::radians(ctrl.pitch)),
                            std::sinf(glm::radians(ctrl.yaw)) * std::cosf(glm::radians(ctrl.pitch))};
            front = glm::normalize(front);
            constexpr float K_PRIMARY_CD = 0.18f;
            constexpr float K_SECONDARY_CD = 0.6f;
            bool tryShoot =
                (*input)->isJustPressed((*keys)->primaryKey()) || (*input)->isKeyDown((*keys)->primaryKey());
            if (tryShoot && ps.shootCd <= 0) {
                ps.shootCd = K_PRIMARY_CD;
                float yawJitter = (static_cast<float>(rand()) / static_cast<float>(RAND_MAX) - 0.5f) * 0.48f;
                ctrl.pitch += 1.05f;
                ctrl.yaw += yawJitter;
                ctrl.pitch = glm::clamp(ctrl.pitch, -88.0f, 88.0f);
                ps.recoilPitch += -1.05f;
                ps.recoilYaw += -yawJitter * 1.0f;
                ps.recoilKick = 0.18f;
                ps.fovCur += 1.2f;
                auto hit = phy.rayCast(tr.position + front * 0.5f, front, 120.0f);
                if (!hit.IsInvalid()) {
                    entt::entity hitEnt = entt::null;
                    for (auto e : reg.view<PhysicsBodyComponent, EnemyTag>()) {
                        auto& pb = reg.get<PhysicsBodyComponent>(e);
                        if (pb.isValid && JPH::BodyID(pb.bodyId) == hit) {
                            hitEnt = e;
                            break;
                        }
                    }
                    if (hitEnt != entt::null) {
                        s.score += 10;
                        phy.applyImpulse(hit, front * 18.0f + glm::vec3(0, 5, 0));
                        auto& tag = reg.get<EnemyTag>(hitEnt);
                        tag.hitFlash = 0.12f;
                        static std::mt19937 rng{std::random_device{}()};
                        std::uniform_real_distribution<float> d(0, 1);
                        if (d(rng) < 0.55f) {
                            destroyEnemy(reg, phy, hitEnt);
                            s.enemiesAlive--;
                            s.score += 5;
                        }
                        if (d(rng) < 0.3f) {
                            triggerShake(reg, 0.06f, 0.07f);
                        }
                    } else {
                        phy.applyImpulse(hit, front * 10.0f);
                    }
                }
            }
            bool tryPush = (*input)->isJustPressed((*keys)->secondaryKey());
            if (tryPush && ps.shootCd <= 0.1f) {
                ps.shootCd = K_SECONDARY_CD;
                ctrl.pitch += 0.55f;
                ps.recoilPitch += -0.55f;
                ps.recoilKick = 0.12f;
                ps.fovCur += 0.6f;
                auto hit = phy.rayCast(tr.position + front * 0.5f, front, 120.0f);
                if (!hit.IsInvalid()) {
                    phy.applyImpulse(hit, -front * 14.0f);
                }
            }
        }

        if ((*input)->isJustPressed((*keys)->resetKey())) {
            std::vector<entt::entity> toKill;
            for (auto e : reg.view<EnemyTag>()) {
                toKill.push_back(e);
            }
            for (auto e : toKill) {
                destroyEnemy(reg, phy, e);
            }
            std::mt19937 rng{std::random_device{}()};
            int cnt = 8 + s.wave * 2;
            for (int i = 0; i < cnt; i++) {
                spawnOne(reg, sc, rd, phy, rng);
            }
            s.enemiesAlive = cnt;
        }

        if (s.enemiesAlive <= 0) {
            s.wave++;
            std::mt19937 rng{std::random_device{}()};
            int cnt = 8 + s.wave * 3;
            if (cnt > 28) {
                cnt = 28;
            }
            for (int i = 0; i < cnt; i++) {
                spawnOne(reg, sc, rd, phy, rng);
            }
            s.enemiesAlive = cnt;
        }

        if (s.health <= 0) {
            s.health = 0;
            s.gameOver = true;
        }
    });
}
