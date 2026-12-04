#ifndef PD_LR_CAMERA_H
#define PD_LR_CAMERA_H

#include <stdbool.h>
#include <stdint.h>

#include "pk_wide.h"

#define PD_LR_CAMERA_LOOK_SPEED 150.0f
#define PD_LR_CAMERA_PLAYER_KEEP 28.0f
#define PD_LR_CAMERA_DEAD_ZONE 0.2f
#define PD_LR_CAMERA_LOOK_TAU 0.12f
#define PD_LR_CAMERA_RETURN_TAU 0.18f
#define PD_LR_CAMERA_RETURN_DELAY 0.5

struct pd_lr_camera {
    float lookX, lookY;
    double returnLeft;
    bool closeHeld;
};

struct pd_lr_camera_input {
    int frameW, frameH;
    int viewW, viewH;
    int scene;
    bool walking;
    int16_t stickX, stickY;
    float speedScale;
};

void pd_lr_camera_reset(struct pd_lr_camera* camera);
float pd_lr_camera_deadzone(int16_t value);
struct PkWideView pd_lr_camera_step(struct pd_lr_camera* camera, const struct pd_lr_camera_input* input, float dt);

#endif
