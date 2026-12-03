#pragma once

#include <cmath>

namespace absenscraft
{
    // One camera frame for the world preview.
    // Yaw 0, pitch 0 looks toward -Z and right is +X, matching the voxel orbit camera:
    //   outward = (sin(yaw) * cos(pitch), sin(pitch), cos(yaw) * cos(pitch))
    //   look    = -outward
    // Horizontal movement uses flatForward and right from this same function.
    // Canonical check at yaw 0, pitch 0: flatForward = (0, -1), right = (1, 0),
    // and right = flatForward × world up (0, 1, 0).
    struct PreviewCameraBasis
    {
        float forwardX = 0.0f;
        float forwardY = 0.0f;
        float forwardZ = -1.0f;
        float flatForwardX = 0.0f;
        float flatForwardZ = -1.0f;
        float rightX = 1.0f;
        float rightZ = 0.0f;
        float upX = 0.0f;
        float upY = 1.0f;
        float upZ = 0.0f;
    };

    struct PreviewLook
    {
        float eyeX = 0.0f;
        float eyeY = 0.0f;
        float eyeZ = 0.0f;
        float targetX = 0.0f;
        float targetY = 0.0f;
        float targetZ = -1.0f;
        float upX = 0.0f;
        float upY = 1.0f;
        float upZ = 0.0f;
    };

    inline PreviewCameraBasis PreviewCameraBasisFromYawPitch(float yaw, float pitch)
    {
        const float cosinePitch = std::cos(pitch);
        const float sinePitch = std::sin(pitch);
        const float sineYaw = std::sin(yaw);
        const float cosineYaw = std::cos(yaw);
        PreviewCameraBasis basis;
        basis.forwardX = -sineYaw * cosinePitch;
        basis.forwardY = -sinePitch;
        basis.forwardZ = -cosineYaw * cosinePitch;
        basis.flatForwardX = -sineYaw;
        basis.flatForwardZ = -cosineYaw;
        basis.rightX = cosineYaw;
        basis.rightZ = -sineYaw;
        basis.upX = -sineYaw * sinePitch;
        basis.upY = cosinePitch;
        basis.upZ = -cosineYaw * sinePitch;
        return basis;
    }

    inline PreviewLook PreviewLookFromEye(float eyeX, float eyeY, float eyeZ, float yaw, float pitch)
    {
        const PreviewCameraBasis basis = PreviewCameraBasisFromYawPitch(yaw, pitch);
        PreviewLook look;
        look.eyeX = eyeX;
        look.eyeY = eyeY;
        look.eyeZ = eyeZ;
        look.targetX = eyeX + basis.forwardX;
        look.targetY = eyeY + basis.forwardY;
        look.targetZ = eyeZ + basis.forwardZ;
        look.upX = basis.upX;
        look.upY = basis.upY;
        look.upZ = basis.upZ;
        return look;
    }
}
