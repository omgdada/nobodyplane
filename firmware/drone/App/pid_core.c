#include "pid_core.h"

static int32_t clamp_i32(int32_t v, int32_t lo, int32_t hi)
{
    if (v < lo) return lo;
    if (v > hi) return hi;
    return v;
}

void pid_core_reset(pid_core_t *s)
{
    s->i = 0.0f;
    s->prev_err = 0;
}

int32_t pid_core_step(pid_core_t *s,
                      float kp, float ki, float kd,
                      float kp_scale, float ki_scale,
                      int32_t sp, int32_t meas,
                      float dt, int32_t max_out)
{
    int32_t err = sp - meas;

    float p = (kp * kp_scale) * (float)err;

    s->i += ki * ki_scale * (float)err * dt;
    if (s->i >  200.0f) s->i =  200.0f;
    if (s->i < -200.0f) s->i = -200.0f;

    float d = kd * ((float)(err - s->prev_err) / dt);
    s->prev_err = err;

    int32_t v = (int32_t)(p + s->i + d);
    return clamp_i32(v, -max_out, max_out);
}
