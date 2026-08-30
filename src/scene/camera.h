#pragma once

#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>

struct Camera {
    glm::vec3 position = {0.0f, 0.0f, 3.0f};
    float yaw = -90.0f;
    float pitch = 0.0f;
    float speed = 3.0f;
    float sensitivity = 0.1f;
    float fov = 60.0f;
    float nearPlane = 0.3f;
    float farPlane = 100.0f;

    [[nodiscard]] auto getViewMatrix() const -> glm::mat4 {
        glm::vec3 front;
        front.x = cos(glm::radians(yaw)) * cos(glm::radians(pitch));
        front.y = sin(glm::radians(pitch));
        front.z = sin(glm::radians(yaw)) * cos(glm::radians(pitch));
        return glm::lookAt(position, position + glm::normalize(front), glm::vec3(0.0f, 1.0f, 0.0f));
    }

    [[nodiscard]] auto getProjectionMatrix(float aspect) const -> glm::mat4 {
        auto proj = glm::perspective(glm::radians(fov), aspect, nearPlane, farPlane);
        proj[1][1] *= -1.0f;
        return proj;
    }

    [[nodiscard]] auto getFront() const -> glm::vec3 {
        glm::vec3 front;
        front.x = cos(glm::radians(yaw)) * cos(glm::radians(pitch));
        front.y = sin(glm::radians(pitch));
        front.z = sin(glm::radians(yaw)) * cos(glm::radians(pitch));
        return glm::normalize(front);
    }

    [[nodiscard]] auto getRight() const -> glm::vec3 {
        return glm::normalize(glm::cross(getFront(), glm::vec3(0.0f, 1.0f, 0.0f)));
    }

    auto processKeyboard(int forward, int right, int up, float deltaTime) -> void {
        glm::vec3 front = getFront();
        glm::vec3 rightVec = getRight();
        glm::vec3 upVec(0.0f, 1.0f, 0.0f);

        float velocity = speed * deltaTime;
        position += front * static_cast<float>(forward) * velocity;
        position += rightVec * static_cast<float>(right) * velocity;
        position += upVec * static_cast<float>(up) * velocity;
    }

    auto processMouse(float xOffset, float yOffset) -> void {
        yaw += xOffset * sensitivity;
        pitch += yOffset * sensitivity;
        if (pitch > 89.0f) {
            pitch = 89.0f;
        }
        if (pitch < -89.0f) {
            pitch = -89.0f;
        }
    }
};
