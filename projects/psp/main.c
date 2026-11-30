#include <math.h>
#include <stdint.h>
#include <pspctrl.h>
#include <pspdisplay.h>
#include <pspkernel.h>
#include <psprtc.h>

PSP_MODULE_INFO("WiiCompiled PSP", PSP_MODULE_USER, 0, 1);
PSP_MAIN_THREAD_ATTR(PSP_THREAD_ATTR_USER | PSP_THREAD_ATTR_VFPU);

enum { WIDTH = 480, HEIGHT = 272, STRIDE = 512, HORIZON = 104 };

static void render(uint32_t *frame, float position, float distance)
{
    for (int y = 0; y < HEIGHT; ++y) {
        uint32_t *row = frame + y * STRIDE;
        if (y <= HORIZON) {
            for (int x = 0; x < WIDTH; ++x)
                row[x] = y > 91 ? 0xff906641 : 0xffdfb367;
            continue;
        }

        float depth = 1120.0f / (y - HORIZON);
        float width = 900.0f / depth;
        float curve = sinf((distance + depth) * 0.025f) - sinf(distance * 0.025f);
        float center = WIDTH / 2.0f + curve * 95.0f - position * width;
        int stripe = ((int)((distance + depth) * 0.34f)) & 1;
        for (int x = 0; x < WIDTH; ++x) {
            float offset = fabsf(x - center);
            uint32_t color = stripe ? 0xff44824e : 0xff4d9559;
            if (offset < width)
                color = stripe ? 0xff545958 : 0xff4d5251;
            if (offset >= width && offset < width * 1.07f)
                color = stripe ? 0xffeeeee0 : 0xff3838db;
            if (stripe && offset < width * 0.018f)
                color = 0xffe1e6cb;
            row[x] = color;
        }
    }

    for (int y = 225; y < 249; ++y) {
        for (int x = 218; x < 262; ++x) {
            int wheel = x < 226 || x >= 254;
            frame[y * STRIDE + x] = wheel ? 0xff202322 :
                (y < 233 ? 0xfff6db79 : 0xffb65c2b);
        }
    }
}

int main(void)
{
    uintptr_t base = 0x44000000;
    unsigned buffer = 0;
    float speed = 0.0f, position = 0.0f, distance = 0.0f;
    uint64_t previous;
    sceRtcGetCurrentTick(&previous);
    const float tick_rate = (float)sceRtcGetTickResolution();
    sceCtrlSetSamplingMode(PSP_CTRL_MODE_ANALOG);
    sceDisplaySetMode(0, WIDTH, HEIGHT);

    while (1) {
        SceCtrlData pad;
        sceCtrlPeekBufferPositive(&pad, 1);
        if (pad.Buttons & PSP_CTRL_START)
            break;
        uint64_t now;
        sceRtcGetCurrentTick(&now);
        float dt = fminf((float)(now - previous) / tick_rate, 0.05f);
        previous = now;
        float steer = ((int)pad.Lx - 128) / 128.0f;
        if (fabsf(steer) < 0.16f) steer = 0.0f;
        if (pad.Buttons & PSP_CTRL_LEFT) steer = -1.0f;
        if (pad.Buttons & PSP_CTRL_RIGHT) steer = 1.0f;
        float acceleration = (pad.Buttons & PSP_CTRL_CIRCLE) ? -38.0f :
            ((pad.Buttons & PSP_CTRL_CROSS) ? 22.0f : -9.0f);
        float limit = fabsf(position) > 1.0f ? 13.0f : 46.0f;
        speed = fmaxf(0.0f, fminf(limit, speed + acceleration * dt));
        position = fmaxf(-1.65f, fminf(1.65f, position + steer * speed * dt * 0.035f));
        distance = fmodf(distance + speed * dt, 25132.742f);
        uint32_t *frame = (uint32_t *)(base + buffer * STRIDE * HEIGHT * sizeof(uint32_t));
        render(frame, position, distance);
        sceDisplaySetFrameBuf(frame, STRIDE, PSP_DISPLAY_PIXEL_FORMAT_8888, PSP_DISPLAY_SETBUF_NEXTFRAME);
        sceDisplayWaitVblankStart();
        buffer ^= 1;
    }
    sceKernelExitGame();
    return 0;
}
