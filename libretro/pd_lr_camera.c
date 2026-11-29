#include "pd_lr_camera.h"

#include <math.h>
#include <string.h>

void pd_lr_camera_reset(struct pd_lr_camera* camera) {
    memset(camera, 0, sizeof *camera);
    camera->returnLeft = PD_LR_CAMERA_RETURN_DELAY;
    camera->closeHeld = true;
}

float pd_lr_camera_deadzone(int16_t value) {
    const float v = value > 0 ? value / 32767.0f : value / 32768.0f;
    const float a = fabsf(v);
    if (a < PD_LR_CAMERA_DEAD_ZONE)
        return 0;
    return (a - PD_LR_CAMERA_DEAD_ZONE) / (1.0f - PD_LR_CAMERA_DEAD_ZONE) * (v < 0 ? -1.0f : 1.0f);
}

static float clampf(float value, float low, float high) {
    return value < low ? low : value > high ? high : value;
}

static void spring(struct pd_lr_camera* camera, float targetX, float targetY, float dt, float tau) {
    const float k = 1.0f - expf(-dt / tau);
    camera->lookX += (targetX - camera->lookX) * k;
    camera->lookY += (targetY - camera->lookY) * k;
    if (hypotf(camera->lookX - targetX, camera->lookY - targetY) < 0.05f) {
        camera->lookX = targetX;
        camera->lookY = targetY;
    }
}

struct PkWideView pd_lr_camera_step(struct pd_lr_camera* camera, const struct pd_lr_camera_input* input, float dt) {
    struct PkWideView view = {0, 0, 0, 0};
    if (!camera || !input || input->frameW <= 0 || input->frameH <= 0 || input->viewW <= 0 || input->viewH <= 0)
        return view;
    view.w = input->viewW > PK_WIDE_MAX_VIEW_W ? PK_WIDE_MAX_VIEW_W : input->viewW;
    view.h = input->viewH > PK_WIDE_MAX_VIEW_H ? PK_WIDE_MAX_VIEW_H : input->viewH;

    const float elapsed = dt > 0 ? dt : 0;
    const float step = elapsed > 0.1f ? 0.1f : elapsed;
    if (input->scene != PK_WIDE_SCENE_FADE && input->scene != PK_WIDE_SCENE_OVERLAY && input->scene != PK_WIDE_SCENE_FIELD) {
        camera->closeHeld = true;
        camera->returnLeft = PD_LR_CAMERA_RETURN_DELAY;
    } else if (input->scene == PK_WIDE_SCENE_FIELD && camera->closeHeld) {
        camera->closeHeld = false;
        camera->returnLeft = PD_LR_CAMERA_RETURN_DELAY;
    } else if (!camera->closeHeld) {
        camera->returnLeft -= elapsed;
        if (camera->returnLeft < 0)
            camera->returnLeft = 0;
    }
    const bool close = camera->closeHeld || camera->returnLeft > 0;
    const float sx = pd_lr_camera_deadzone(input->stickX);
    const float sy = pd_lr_camera_deadzone(input->stickY);
    const bool stick = sx != 0 || sy != 0;
    if (close) {
        spring(camera, 0, 0, step, PD_LR_CAMERA_LOOK_TAU);
    } else if (input->walking && stick) {
        const float maxX = fmaxf(0, view.w / 2.0f - PD_LR_CAMERA_PLAYER_KEEP);
        const float maxY = fmaxf(0, view.h / 2.0f - PD_LR_CAMERA_PLAYER_KEEP);
        spring(camera, sx * maxX, sy * maxY, step, PD_LR_CAMERA_LOOK_TAU);
    } else if (input->walking) {
        spring(camera, 0, 0, step, PD_LR_CAMERA_RETURN_TAU);
    } else if (stick) {
        const float speed = PD_LR_CAMERA_LOOK_SPEED * fmaxf(1, input->speedScale);
        camera->lookX += sx * speed * step;
        camera->lookY += sy * speed * step;
    }

    /* Keep a source-frame row and column in view: EXPAND's frame-copy paths require a nonempty intersection. */
    const float limitX = fmaxf(0, (input->frameW + view.w) / 2.0f - 1);
    const float limitY = fmaxf(0, (input->frameH + view.h) / 2.0f - 1);
    camera->lookX = clampf(camera->lookX, -limitX, limitX);
    camera->lookY = clampf(camera->lookY, -limitY, limitY);
    view.x = (int)floorf(input->frameW / 2.0f + camera->lookX - view.w / 2.0f);
    view.y = (int)floorf(input->frameH / 2.0f + camera->lookY - view.h / 2.0f);
    return view;
}
