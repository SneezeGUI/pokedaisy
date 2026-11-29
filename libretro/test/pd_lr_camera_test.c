#include "../pd_lr_camera.h"

#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

static struct pd_lr_camera_input input(void) {
    return (struct pd_lr_camera_input){
        .frameW = 240, .frameH = 160, .viewW = 284, .viewH = 160,
        .scene = PK_WIDE_SCENE_FIELD, .speedScale = 1,
    };
}

static void open_camera(struct pd_lr_camera* camera, struct pd_lr_camera_input* in) {
    pd_lr_camera_reset(camera);
    pd_lr_camera_step(camera, in, 0);
    pd_lr_camera_step(camera, in, 0.6f);
}

static void near_at(float actual, float expected, float tolerance, int line) {
    if (!(fabsf(actual - expected) <= tolerance))
        fprintf(stderr, "line %d: actual %.9g, expected %.9g, tolerance %.9g\n", line, actual, expected, tolerance);
    assert(fabsf(actual - expected) <= tolerance);
}
#define near(actual, expected, tolerance) near_at((actual), (expected), (tolerance), __LINE__)

static void test_deadzone(void) {
    near(pd_lr_camera_deadzone(0), 0, 0);
    near(pd_lr_camera_deadzone(6553), 0, 0);
    near(pd_lr_camera_deadzone(-6553), 0, 0);
    assert(pd_lr_camera_deadzone(6554) > 0);
    assert(pd_lr_camera_deadzone(-6554) < 0);
    near(pd_lr_camera_deadzone(19660), 0.5f, 0.0001f);
    near(pd_lr_camera_deadzone(-19660), -0.5f, 0.0001f);
    near(pd_lr_camera_deadzone(INT16_MAX), 1, 0);
    near(pd_lr_camera_deadzone(INT16_MIN), -1, 0);
}

static void test_pan_persists_and_caps_dt(void) {
    struct pd_lr_camera camera;
    struct pd_lr_camera_input in = input();
    open_camera(&camera, &in);
    struct PkWideView centered = pd_lr_camera_step(&camera, &in, 0);
    assert(centered.x == -22 && centered.y == 0 && centered.w == 284 && centered.h == 160);

    in.stickX = INT16_MAX;
    pd_lr_camera_step(&camera, &in, 1);
    near(camera.lookX, 15, 0.0001f);
    for (int i = 1; i < 10; i++)
        pd_lr_camera_step(&camera, &in, 0.1f);
    near(camera.lookX, 150, 0.001f);
    struct PkWideView moved = pd_lr_camera_step(&camera, &in, 0);
    assert(moved.x == 128 && moved.y == 0);

    in.stickX = 0;
    struct PkWideView held = pd_lr_camera_step(&camera, &in, 0.25f);
    near(camera.lookX, 150, 0.001f);
    assert(!memcmp(&held, &moved, sizeof held));
}

static void test_per_axis_deadzone_and_bounds(void) {
    struct pd_lr_camera camera;
    struct pd_lr_camera_input in = input();
    open_camera(&camera, &in);
    in.stickX = in.stickY = 6553;
    pd_lr_camera_step(&camera, &in, 0.1f);
    near(camera.lookX, 0, 0);
    near(camera.lookY, 0, 0);
    in.stickX = in.stickY = 19660;
    pd_lr_camera_step(&camera, &in, 0.1f);
    near(camera.lookX, 7.5f, 0.001f);
    near(camera.lookY, 7.5f, 0.001f);

    in.stickX = INT16_MAX;
    in.stickY = 0;
    for (int i = 0; i < 100; i++)
        pd_lr_camera_step(&camera, &in, 0.1f);
    near(camera.lookX, 261, 0.001f);
    struct PkWideView view = pd_lr_camera_step(&camera, &in, 0);
    assert(view.x == 239 && view.w == 284);
    assert(view.x > -view.w && view.x < in.frameW);
    in.stickX = INT16_MIN;
    for (int i = 0; i < 100; i++)
        pd_lr_camera_step(&camera, &in, 0.1f);
    near(camera.lookX, -261, 0.001f);
    view = pd_lr_camera_step(&camera, &in, 0);
    assert(view.x == -283 && view.w == 284);
    assert(view.x > -view.w && view.x < in.frameW);
}

static void test_walking_springs(void) {
    struct pd_lr_camera camera;
    struct pd_lr_camera_input in = input();
    open_camera(&camera, &in);
    in.stickX = INT16_MAX;
    for (int i = 0; i < 10; i++)
        pd_lr_camera_step(&camera, &in, 0.1f);
    in.stickX = 0;
    in.walking = true;
    pd_lr_camera_step(&camera, &in, 0.18f);
    near(camera.lookX, 150 * expf(-0.1f / 0.18f), 0.01f);
    for (int i = 0; i < 20; i++)
        pd_lr_camera_step(&camera, &in, 0.18f);
    near(camera.lookX, 0, 0);

    open_camera(&camera, &in);
    in.stickX = INT16_MAX;
    pd_lr_camera_step(&camera, &in, 0.12f);
    near(camera.lookX, 114 * (1 - expf(-0.1f / 0.12f)), 0.01f);
    for (int i = 0; i < 30; i++)
        pd_lr_camera_step(&camera, &in, 0.12f);
    near(camera.lookX, 114, 0);
    struct PkWideView view = pd_lr_camera_step(&camera, &in, 0);
    assert(120 - view.x >= 28);
    in.stickX = INT16_MIN;
    for (int i = 0; i < 30; i++)
        pd_lr_camera_step(&camera, &in, 0.12f);
    view = pd_lr_camera_step(&camera, &in, 0);
    assert(view.x + view.w - 120 >= 28);
}

static void test_close_scenes_and_return_delay(void) {
    const int scenes[] = {
        PK_WIDE_SCENE_TEXT, PK_WIDE_SCENE_MENU, PK_WIDE_SCENE_OFF, PK_WIDE_SCENE_BATTLE_START,
    };
    for (unsigned i = 0; i < sizeof scenes / sizeof *scenes; i++) {
        struct pd_lr_camera camera;
        struct pd_lr_camera_input in = input();
        open_camera(&camera, &in);
        in.stickX = INT16_MAX;
        for (int j = 0; j < 10; j++)
            pd_lr_camera_step(&camera, &in, 0.1f);
        in.scene = scenes[i];
        pd_lr_camera_step(&camera, &in, 0.12f);
        near(camera.lookX, 150 * expf(-0.1f / 0.12f), 0.01f);
        near(camera.returnLeft, 0.5, 0);
    }

    struct pd_lr_camera camera;
    struct pd_lr_camera_input in = input();
    open_camera(&camera, &in);
    in.stickX = INT16_MAX;
    for (int i = 0; i < 10; i++)
        pd_lr_camera_step(&camera, &in, 0.1f);
    in.scene = PK_WIDE_SCENE_TEXT;
    pd_lr_camera_step(&camera, &in, 0.12f);
    in.scene = PK_WIDE_SCENE_FIELD;
    float before = camera.lookX;
    pd_lr_camera_step(&camera, &in, 0.4f);
    near(camera.returnLeft, 0.5, 0);
    assert(camera.lookX < before);
    before = camera.lookX;
    pd_lr_camera_step(&camera, &in, 0.2f);
    near(camera.returnLeft, 0.3, 0.00001f);
    assert(camera.lookX < before);
    before = camera.lookX;
    pd_lr_camera_step(&camera, &in, 0.3f);
    near(camera.returnLeft, 0, 0);
    near(camera.lookX, before + 15, 0.001f);

    in.scene = PK_WIDE_SCENE_MENU;
    pd_lr_camera_step(&camera, &in, 0);
    in.scene = PK_WIDE_SCENE_FADE;
    pd_lr_camera_step(&camera, &in, 2);
    assert(camera.closeHeld);
    near(camera.returnLeft, 0.5, 0);
    in.scene = PK_WIDE_SCENE_FIELD;
    pd_lr_camera_step(&camera, &in, 0);
    assert(!camera.closeHeld);
    in.scene = PK_WIDE_SCENE_OVERLAY;
    before = camera.lookX;
    pd_lr_camera_step(&camera, &in, 2);
    near(camera.returnLeft, 0, 0);
    near(camera.lookX, before + 15, 0.001f);
}

static void test_gb_zoom_and_reset(void) {
    struct pd_lr_camera camera;
    struct pd_lr_camera_input in = input();
    in.frameW = 160;
    in.frameH = 144;
    in.viewW = 256;
    in.viewH = 144;
    open_camera(&camera, &in);
    struct PkWideView view = pd_lr_camera_step(&camera, &in, 0);
    assert(view.x == -48 && view.y == 0 && view.w == 256 && view.h == 144);
    in.stickX = in.stickY = INT16_MIN;
    for (int i = 0; i < 30; i++)
        pd_lr_camera_step(&camera, &in, 0.1f);
    view = pd_lr_camera_step(&camera, &in, 0);
    near(camera.lookX, -207, 0.001f);
    near(camera.lookY, -143, 0.001f);
    assert(view.x == -255 && view.y == -143 && view.w == 256 && view.h == 144);
    assert(view.x > -view.w && view.x < in.frameW);
    assert(view.y > -view.h && view.y < in.frameH);

    pd_lr_camera_reset(&camera);
    in = input();
    view = pd_lr_camera_step(&camera, &in, 0);
    near(camera.lookX, 0, 0);
    near(camera.lookY, 0, 0);
    near(camera.returnLeft, 0.5, 0);
    assert(view.x == -22 && view.y == 0);

    open_camera(&camera, &in);
    in.viewW = 640;
    in.viewH = 360;
    in.speedScale = 2.25f;
    in.stickX = INT16_MAX;
    pd_lr_camera_step(&camera, &in, 0.1f);
    near(camera.lookX, 33.75f, 0.001f);

    open_camera(&camera, &in);
    in.viewW = 1000;
    in.viewH = 900;
    in.stickX = 0;
    view = pd_lr_camera_step(&camera, &in, 0);
    assert(view.w == PK_WIDE_MAX_VIEW_W && view.h == PK_WIDE_MAX_VIEW_H);
}

static void test_deterministic_replay(void) {
    struct pd_lr_camera a, b;
    pd_lr_camera_reset(&a);
    pd_lr_camera_reset(&b);
    for (int frame = 0; frame < 180; frame++) {
        struct pd_lr_camera_input in = input();
        in.scene = frame >= 120 && frame < 140 ? PK_WIDE_SCENE_TEXT : PK_WIDE_SCENE_FIELD;
        in.walking = frame >= 60 && frame < 120;
        in.stickX = frame >= 30 && frame < 100 ? INT16_MAX : 0;
        in.stickY = frame >= 80 && frame < 110 ? -19660 : 0;
        struct PkWideView av = pd_lr_camera_step(&a, &in, 1.0f / 60.0f);
        struct PkWideView bv = pd_lr_camera_step(&b, &in, 1.0f / 60.0f);
        assert(!memcmp(&av, &bv, sizeof av));
        near(a.lookX, b.lookX, 0);
        near(a.lookY, b.lookY, 0);
        assert(a.returnLeft == b.returnLeft);
        assert(a.closeHeld == b.closeHeld);
    }
}

int main(void) {
    test_deadzone();
    test_pan_persists_and_caps_dt();
    test_per_axis_deadzone_and_bounds();
    test_walking_springs();
    test_close_scenes_and_return_delay();
    test_gb_zoom_and_reset();
    test_deterministic_replay();
    puts("libretro camera tests passed");
    return 0;
}
