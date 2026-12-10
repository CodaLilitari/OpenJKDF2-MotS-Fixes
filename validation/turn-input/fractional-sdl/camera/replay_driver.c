static double yaw(const rdMatrix34 *m) {
    return atan2((double)m->rvec.y, (double)m->rvec.x) * (180.0 / 3.141592653589793);
}

static void run_case(int fps, int fixed, int poll, float magnitude) {
    const float sensitivity = .125f;
    SithThing player = {0};
    SithCamera camera = {0};
    player.orient = rdroid_identMatrix34;
    player.type = SITH_THING_PLAYER;
    player.moveType = SITH_MT_PHYSICS;
    camera.pPrimaryFocusThing = &player;
    sithPlayer_g_pLocalPlayerThing = &player;
    stdControl_aAxes[AXIS_MOUSE_X].flags = 3;
    stdControlKeyInfo *map = &sithControl_aInputFuncToKeyinfo[INPUT_FUNC_TURN];
    map->numEntries = 1;
    map->aEntries[0].flags = 8;
    map->aEntries[0].dxKeyNum = AXIS_MOUSE_X;
    map->aEntries[0].binaryAxisVal = sensitivity;
    sithTime_g_fps = (flex_t)fps;
    sithTime_physicsRolloverFrames = 0;
    sithControl_turnAxisBank = 0;
    unsigned int sent = 0;
    double received = 0, previous = 0, integrated = 0;
    for (int frame = 1; frame <= 3*fps; ++frame) {
        double t = (double)frame / fps;
        unsigned int due = (unsigned int)((long long)frame*poll/fps);
        while (sent < due) {
            ++sent;
            /* A one-second sweep, sharp stop, reverse, then a final stop.
             * Quantify signs using exact integer report ordinals. */
            int sign = sent <= (unsigned)poll ? 1 :
                (sent > (unsigned)(poll*3/2) && sent <= (unsigned)(poll*5/2)) ? -1 : 0;
            if (!sign) continue;
            QueuedEvent e = {0};
            e.motion.type = 0x400;
            e.motion.timestamp = (uint64_t)sent * 1000000000 / poll;
            e.motion.xrel = magnitude*sign;
            assert(submit_event(&e));
        }
        QueuedEvent e;
        int count;
        while ((count=read_events(&e,1,2,0x400,0x400))>0) {
            received += e.motion.xrel;
            Window_HandleMouseMove(&e.motion);
        }
        assert(count==0);
        ++jkPlayer_currentTickIdx;
        stdControl_ReadMouse();
        int steps = fixed ? scheduled((flex_t)(1.0/fps)) : 1;
        sithControl_physStepsThisFrame = fixed ? steps : -1;
        player.physicsParams.angularVelocity.y = sithControl_GetTurnAxisVelocity();
        for (int i=0; i<steps; ++i) {
            integrated += player.physicsParams.angularVelocity.y * (fixed ? DELTA_PHYSTICK_FPS : (flex_t)(1.0/fps));
            apply_yaw(&player, fixed ? DELTA_PHYSTICK_FPS : (flex_t)(1.0/fps));
        }
        sample_camera(&camera);
        double cp = yaw(&camera.orient);
        printf("%d,%d,%d,%.2f,%.8f,%.3f,%d,%.8f,%.8f,%d,%.7f,%.7f\n",
               fps,fixed,poll,magnitude,t,received,steps,yaw(&player.orient),cp,
               fabs(cp-previous)>.00001,(double)stdControl_aAxisStates[AXIS_MOUSE_X],integrated);
        previous=cp;
    }
}
int main(int argc, char **argv) {
    assert(argc==2);
    initialize_queue(argv[1]);
    puts("fps,fixed,poll,delta,s,input,steps,player,camera,camera_changed,raw_x,applied_degrees");
    for (int f=0; f<2; ++f) for (int m=0; m<2; ++m)
        for (int p=0; p<2; ++p) for (int d=0; d<2; ++d)
            run_case(f ? 600 : 144, m, p ? 1000 : 125, d ? 1.0f : 0.5f);
    quit_sdl();
    return 0;
}
