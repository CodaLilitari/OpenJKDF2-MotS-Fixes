// cc -std=c11 -O2 -Wall -Werror packaging/wasm/test/coop-interp-test.c -lm -o /tmp/coop-interp-test
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include "../../../src/Engine/sithCoopInterp.h"

static void turns(double hz)
{
    CoopTurn t = {0};
    double ms = 1000.0 / hz, next = 0;
    float sent = 160, last = sent, maxStep = 0;
    int held = 0;
    coopTurn_Start(&t, sent, 0, 1);
    for (int i = 1; i <= (int)(hz * 4); ++i)
    {
        double now = i * ms;
        if (now >= next)
        {
            next += 208;
            sent = coopTurn_Wrap(sent + 48);
            coopTurn_Start(&t, sent, now, 0);
        }
        float yaw = coopTurn_At(&t, now);
        float step = coopTurn_Wrap(yaw - last);
        assert(step >= -0.001f);
        maxStep = fmaxf(maxStep, step);
        if (step < 0.001f) ++held;
        last = yaw;
    }
    assert(held < hz * 0.24);
    assert(maxStep < 300 / hz);
    assert(fabsf(coopTurn_Wrap(coopTurn_At(&t, 4500) - sent)) < 0.001f);
    printf("%.0f Hz: max %.3f degrees, %d holds\n", hz, maxStep, held);
}

int main(void)
{
    turns(30); turns(60); turns(120); turns(144); turns(240);
    CoopTurn t = {0};
    coopTurn_Start(&t, 179, 0, 1);
    coopTurn_Start(&t, -179, 200, 0);
    assert(fabsf(fabsf(coopTurn_At(&t, 304)) - 180) < .1f);
    // A reversal or two packets received together must start at the current pose.
    float at = coopTurn_At(&t, 310);
    coopTurn_Start(&t, 130, 310, 0);
    coopTurn_Start(&t, 120, 310, 0);
    assert(fabsf(coopTurn_Wrap(coopTurn_At(&t, 310) - at)) < .001f);
    coopTurn_Start(&t, 120, 463, 0);
    assert(coopTurn_At(&t, 530) == 120);
    assert(coopTurn_At(&t, 870) == 120);
    coopTurn_Start(&t, 40, 870, 0);
    assert(coopTurn_At(&t, 870) == 120);
    coopTurn_Start(&t, -70, 910, 1);
    assert(coopTurn_At(&t, 910) == -70);

    CoopPosition p = {0};
    float source[3] = {0};
    coopPosition_Draw(&p, source, 1000, 1);
    for (int i=1; i<=120; ++i)
    {
        source[0] = (float)i/120;
        coopPosition_Draw(&p, source, 1000 + 1000.0*i/120, 0);
        assert(p.draw[0] <= source[0] && p.draw[0] >= source[0] - .05f);
    }
    // A small correction is blended, including a duplicate draw in one frame.
    source[0] += .04f;
    coopPosition_Draw(&p, source, 2008, 0);
    float first = p.draw[0];
    assert(first < source[0]);
    coopPosition_Draw(&p, source, 2008, 0);
    assert(first == p.draw[0]);
    for (int i=1; i<=40; ++i) coopPosition_Draw(&p, source, 2008 + i*8, 0);
    assert(fabsf(p.draw[0] - source[0]) < .0001f);
    source[0] += 1;
    coopPosition_Draw(&p, source, 2336, 0);
    assert(p.draw[0] == source[0]); // warp
    source[0] += .04f;
    coopPosition_Draw(&p, source, 2750, 0);
    assert(p.draw[0] == source[0]); // paused
    source[0] += .02f;
    coopPosition_Draw(&p, source, 2758, 1);
    assert(p.draw[0] == source[0]); // identity/sector change
    puts("Co-op interpolation OK");
}
