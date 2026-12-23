// Scenarios for the motion of rigid things (game/things.c), part of game_standin.c. They use the actors of
// character_scenarios.h, without bones.
#pragma once

static void things_end(scene* s)
{
    act_close();
    cam.truth = NULL;
    rt.camera = draw_camera;
    cam_close(s);
}

static int dlaa_things(void)
{
    static actor a[ACTORS], keep;
    scene s;
    int i, k, f = 0, bad = 0;
    double worst = 0, largest = 0;
    long own = 0;
    check("the helper gets ready", act_ready(&s, "debug_copy=1"));
    check("the code it relies on is the known one", log_has("things: on"));

    // A sign that floats up and down, one that also turns, a group in one draw, someone who walks, and one that stands still.
    for (i = 0; i < 5; i++) { a[i].on = 1; a[i].own = 1; a[i].kind = i == 3 ? KNOWN : THING; a[i].mesh = i & 1; a[i].instances = i == 2 ? 3 : 1; }
    a[4].own = 0;
    stand(&a[0], 0, -170, -30, 380); stand(&a[1], 0, 60, -60, 420); stand(&a[2], 0, 30, 20, 700); stand(&a[3], 0, -60, -50, 330); stand(&a[4], 0, 170, -60, 400);
    act_frame(&s, f++, a);
    for (i = 0; i < 24; i++) {
        a[0].at[1] += 0.9 * cos(i * 0.4) + 1;
        a[1].at[1] -= 1.3; a[1].yaw += 0.03;
        a[2].at[0] += 2; a[2].at[1] += 1.5 * sin(i * 0.5) + 2; a[2].yaw -= 0.01;
        a[3].at[0] += 5; a[3].bend = 0.4 * sin(i * 0.7);
        act_frame(&s, f++, a);
        bad += !act_good(1, 1);
        worst = max(worst, cam.worst); largest = max(largest, cam.largest); own += act.own_pixels;
    }
    printf("        24 frames, %ld pixels, largest motion %.1f pixels, error %.5f\n", own, largest, worst);
    check("floating, turning and in a group, in front of a moving camera: every vector is right", !bad && largest > 3);
    check("the weapon in front of one of them has no motion", !cam.weapon_wrong);
    check("the context's state is untouched, the picture came back", rt.same_state && !rt.wrong);

    keep = a[0];
    a[0].at[0] += 300; a[0].own = 0; a[1].own = a[2].own = 0; a[3].on = 0;
    act_frame(&s, f++, a);
    check("one that jumps far, and those that stopped: the camera's", act_good(0, 1));
    a[0] = keep; a[0].own = 0;
    act_frame(&s, f++, a);
    check("and when it comes back", act_good(0, 1));
    a[1].own = 1; a[1].at[1] += 0.4;
    act_frame(&s, f++, a);
    check("a movement of less than a pixel counts", act_good(1, 1));

    // Two of a kind, moving by half of the distance between them.
    memset(a, 0, sizeof a);
    a[0].on = a[1].on = 1; a[0].kind = a[1].kind = THING;
    stand(&a[0], f, -60, -40, 330);
    a[1] = a[0]; a[1].at[0] += 30;
    act_frame(&s, f++, a);
    a[0].at[0] += 15; a[1].at[0] += 15;
    act_frame(&s, f++, a);
    check("two of a kind too close to tell apart: the camera's, not the other one's", act_good(0, 1));
    a[0].own = a[1].own = 1;
    a[0].at[0] += 2; a[1].at[0] += 2;
    act_frame(&s, f++, a);
    check("but not when they move little", act_good(1, 0));

    // A large thing that turns by 6 degrees: its matrix changes by more than that of a small one.
    memset(a, 0, sizeof a);
    a[0].on = 1; a[0].kind = THING; a[0].scale = 6;
    stand(&a[0], f, 0, -200, 1500);
    act_frame(&s, f++, a);
    a[0].own = 1; a[0].yaw += 0.105;
    act_frame(&s, f++, a);
    check("a thing of 6 times the size that turns has its own motion", act_good(1, 0));

    // More than one stencil has numbers for.
    memset(a, 0, sizeof a);
    for (i = 0; i < ACTORS; i++) { a[i].on = 1; a[i].kind = THING; stand(&a[i], f, (i % 20 - 10) * 130, (i / 20 - 7) * 110, 1500); }
    act_frame(&s, f++, a);
    for (bad = 0, own = 0, k = 0; k < 3; k++) {
        for (i = 0; i < ACTORS; i++) { a[i].own = 1; a[i].at[0] += i % 7 - 3.5; a[i].at[1] += i % 11 - 5.25; }
        act_frame(&s, f++, a);
        bad += !act_good(1, 0);
        own += act.own_pixels;
    }
    printf("        %d things at once, %ld pixels in 3 frames\n", ACTORS, own);
    check("three hundred that all move in another way: every vector is right", !bad && own > 3000);

    memset(a, 0, sizeof a);
    a[0].on = a[0].own = 1; a[0].kind = THING;
    stand(&a[0], f, -60, -40, 330);
    act_frame(&s, f++, a);
    a[0].at[1] += 3;
    act_frame(&s, f++, a);
    check("one alone again", act_good(1, 0));
    cam.cut = 1;
    a[0].at[1] += 3;
    act_frame(&s, f++, a);
    cam.cut = 0;
    check("after a camera cut there is no motion at all", cam.sent && cam.message.flags & DSF_DLSS5_FRAME_RESET && cam.worst < 0.001);
    rt_switch(0);
    for (i = 0; i < 3; i++) { a[0].at[1] += 3; act_frame(&s, f++, a); }
    rt_switch(1);
    rt_wait(&s, RT_READY, 15000);
    CloseHandle(open_helper());
    for (i = 0; i < 3; i++) { a[0].at[1] += 3; act_frame(&s, f++, a); }
    check("the same after off and on", act_good(1, 0) && !rt.wrong && rt.same_state);
    things_end(&s);
    check("the summary counts them", log_has("things: ") && log_has("rigid ones a frame") && !log_has("exception"));
    return g_failed;
}

static int dlaa_things_off(void)
{
    static actor a[ACTORS];
    scene s;
    int i, bad = 0;
    check("the helper gets ready", act_ready(&s, "debug_copy=1\nthings=0"));
    a[0].on = 1; a[0].kind = THING;
    stand(&a[0], 0, -60, -40, 330);
    for (i = 0; i < 6; i++) { a[0].at[1] += 3; act_frame(&s, i, a); bad += i && !act_good(0, 1); }
    check("switched off: the camera's motion", !bad && !log_has("things:"));
    things_end(&s);
    return g_failed;
}
