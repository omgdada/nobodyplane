/* 主机端单测：pid_core.c / mix_core.c（gcc 编译，不接硬件）。 */
#include <stdio.h>
#include <math.h>

#include "pid_core.h"
#include "mix_core.h"

static int fails;

#define CHECK(cond, msg) do { \
    if (!(cond)) { printf("FAIL: %s\n", msg); fails++; } \
} while (0)

static void test_pid_p(void)
{
    pid_core_t s;
    pid_core_reset(&s);
    int32_t v = pid_core_step(&s, 2.0f, 0.0f, 0.0f, 1.0f, 1.0f,
                              10, 0, 0.001f, 400);
    CHECK(v == 20, "P: 2*10 = 20");
}

static void test_pid_maxout(void)
{
    pid_core_t s;
    pid_core_reset(&s);
    int32_t v = pid_core_step(&s, 100.0f, 0.0f, 0.0f, 1.0f, 1.0f,
                              10, 0, 0.001f, 400);
    CHECK(v == 400, "maxout clamp 400");
}

static void test_pid_i(void)
{
    pid_core_t s;
    pid_core_reset(&s);
    for (int i = 0; i < 1000; i++) {
        pid_core_step(&s, 0.0f, 1.0f, 0.0f, 1.0f, 1.0f,
                      10, 0, 0.001f, 400);
    }
    int32_t v = pid_core_step(&s, 0.0f, 1.0f, 0.0f, 1.0f, 1.0f,
                              10, 0, 0.001f, 400);
    CHECK(v >= 9 && v <= 10, "I: ~10 after 1 s");
}

static void test_pid_i_clamp(void)
{
    pid_core_t s;
    pid_core_reset(&s);
    for (int i = 0; i < 30000; i++) {
        pid_core_step(&s, 0.0f, 1.0f, 0.0f, 1.0f, 1.0f,
                      10, 0, 0.001f, 400);
    }
    int32_t v = pid_core_step(&s, 0.0f, 1.0f, 0.0f, 1.0f, 1.0f,
                              10, 0, 0.001f, 400);
    CHECK(v == 200, "I clamp 200");
}

static void test_pid_d(void)
{
    pid_core_t s;
    pid_core_reset(&s);
    int32_t v1 = pid_core_step(&s, 0.0f, 0.0f, 0.02f, 1.0f, 1.0f,
                               10, 0, 0.001f, 400);
    int32_t v2 = pid_core_step(&s, 0.0f, 0.0f, 0.02f, 1.0f, 1.0f,
                               20, 0, 0.001f, 400);
    CHECK(v1 >= 199 && v1 <= 200, "D: 0.02*10/0.001 ~= 200");
    CHECK(v2 >= 199 && v2 <= 200, "D: 0.02*10/0.001 ~= 200");
}

static void test_pid_scales(void)
{
    pid_core_t s;
    pid_core_reset(&s);
    CHECK(pid_core_step(&s, 2.0f, 0.0f, 0.0f, 0.0f, 1.0f,
                        10, 0, 0.001f, 400) == 0, "kp_scale=0");
    pid_core_reset(&s);
    for (int i = 0; i < 1000; i++) {
        pid_core_step(&s, 0.0f, 1.0f, 0.0f, 1.0f, 0.0f,
                      10, 0, 0.001f, 400);
    }
    CHECK(pid_core_step(&s, 0.0f, 1.0f, 0.0f, 1.0f, 0.0f,
                        10, 0, 0.001f, 400) == 0, "ki_scale=0");
}

static void check_mix(const char *name, int32_t base,
                      const int32_t pid[3], const int32_t trim[4],
                      const int32_t want[4])
{
    int32_t out[4];
    mix_core(base, pid, trim, out);
    for (int i = 0; i < 4; i++) {
        if (out[i] != want[i]) {
            printf("FAIL: %s M%d got %d want %d\n", name, i + 1, out[i], want[i]);
            fails++;
        }
    }
}

static void test_mixer(void)
{
    int32_t zero3[3] = { 0, 0, 0 };
    int32_t zero4[4] = { 0, 0, 0, 0 };

    {
        int32_t pid[3] = { 50, 0, 0 };
        int32_t want[4] = { 150, 250, 250, 150 };
        check_mix("roll +50", 200, pid, zero4, want);
    }
    {
        int32_t pid[3] = { 0, 50, 0 };
        int32_t want[4] = { 250, 250, 150, 150 };
        check_mix("pitch +50", 200, pid, zero4, want);
    }
    {
        int32_t pid[3] = { 0, 0, 100 };
        int32_t want[4] = { 100, 300, 100, 300 };
        check_mix("yaw +100", 200, pid, zero4, want);
    }
    {
        int32_t pid[3] = { 50, 0, 0 };
        int32_t trim[4] = { -20, 0, 0, 0 };
        int32_t want[4] = { 130, 250, 250, 150 };
        check_mix("trim M1", 200, pid, trim, want);
    }
    {
        int32_t pid[3] = { 200, 0, 0 };
        int32_t want[4] = { 700, 1000, 1000, 700 };
        check_mix("clamp high", 900, pid, zero4, want);
    }
    {
        int32_t pid[3] = { -100, 0, 0 };
        int32_t want[4] = { 100, 0, 0, 100 };
        check_mix("clamp low", 0, pid, zero4, want);
    }
    (void)zero3;
}

int main(void)
{
    test_pid_p();
    test_pid_maxout();
    test_pid_i();
    test_pid_i_clamp();
    test_pid_d();
    test_pid_scales();
    test_mixer();

    if (fails) {
        printf("FAIL %d\n", fails);
        return 1;
    }
    printf("PASS\n");
    return 0;
}
