#pragma once
#include <glm/glm.hpp>
struct EnemyTag {
    float speed{4.0f};
    float hitFlash{0.0f};
};
struct GameState {
    int score{0};
    int health{100};
    int wave{1};
    int enemiesAlive{0};
    float waveTimer{0.0f};
    bool gameOver{false};
};
struct PlayerState {
    float vy{0.0f};
    float shootCd{0.0f};
    float jumpCd{0.0f};
    bool onGround{true};
    float coyote{0.0f};
    float jumpBuf{0.0f};
    glm::vec2 horizVel{0.0f};
    float bobPhase{0.0f};
    float fovBase{75.0f};
    float fovCur{75.0f};
    float recoilPitch{0.0f};
    float recoilYaw{0.0f};
    float recoilKick{0.0f};
    float landingShake{0.0f};
    float sprintT{0.0f};
};
struct CrosshairTag {};
