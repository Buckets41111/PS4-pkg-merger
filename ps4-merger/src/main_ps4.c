// PS4 side: screen, controller, clock and rest-mode prevention around the portable app.
#include <stdint.h>
#include <string.h>
#include <orbis/libkernel.h>
#include <orbis/Pad.h>
#include <orbis/SystemService.h>
#include <orbis/UserService.h>
#include <orbis/VideoOut.h>
#include "app.h"

#define WIDTH 1920
#define HEIGHT 1080
#define FRAME_BYTES (WIDTH * HEIGHT * 4)
#define VIDEO_ALIGN 0x200000

static int video;
static OrbisKernelEqueue flip_queue;
static void *frames[2];
static int frame_index;
static int64_t flip_id;

static int video_init(void)
{
    video = sceVideoOutOpen(ORBIS_VIDEO_USER_MAIN, ORBIS_VIDEO_OUT_BUS_MAIN, 0, 0);
    if (video < 0) return -1;
    if (sceKernelCreateEqueue(&flip_queue, "pkg merger flip") < 0) return -1;
    sceVideoOutAddFlipEvent(flip_queue, video, 0);

    size_t size = (FRAME_BYTES * 2 + VIDEO_ALIGN - 1) / VIDEO_ALIGN * VIDEO_ALIGN;
    off_t physical = 0;
    void *memory = NULL;
    if (sceKernelAllocateDirectMemory(0, sceKernelGetDirectMemorySize(), size, VIDEO_ALIGN, 3, &physical) < 0) return -1;
    if (sceKernelMapDirectMemory(&memory, size, 0x33, 0, physical, VIDEO_ALIGN) < 0) return -1;
    frames[0] = memory;
    frames[1] = (char *)memory + FRAME_BYTES;

    OrbisVideoOutBufferAttribute attr;
    sceVideoOutSetBufferAttribute(&attr, 0x80000000, 1, 0, WIDTH, HEIGHT, WIDTH); // A8R8G8B8 sRGB, linear
    if (sceVideoOutRegisterBuffers(video, 0, frames, 2, &attr) != 0) return -1;
    sceVideoOutSetFlipRate(video, 0);
    return 0;
}

static void present(void)
{
    Canvas canvas = { (uint32_t *)frames[frame_index], WIDTH, HEIGHT, WIDTH };
    app_render(&canvas);
    flip_id++;
    sceVideoOutSubmitFlip(video, frame_index, ORBIS_VIDEO_OUT_FLIP_VSYNC, flip_id);
    for (;;) {
        OrbisVideoOutFlipStatus status;
        sceVideoOutGetFlipStatus(video, &status);
        if (status.flipArg == flip_id) break;
        OrbisKernelEvent event;
        int count;
        if (sceKernelWaitEqueue(flip_queue, &event, 1, &count, 0) != 0) break;
    }
    frame_index ^= 1;
}

static unsigned map_buttons(unsigned raw)
{
    unsigned b = 0;
    if (raw & ORBIS_PAD_BUTTON_UP) b |= BTN_UP;
    if (raw & ORBIS_PAD_BUTTON_DOWN) b |= BTN_DOWN;
    if (raw & ORBIS_PAD_BUTTON_CROSS) b |= BTN_CROSS;
    if (raw & ORBIS_PAD_BUTTON_CIRCLE) b |= BTN_CIRCLE;
    if (raw & ORBIS_PAD_BUTTON_TRIANGLE) b |= BTN_TRIANGLE;
    return b;
}

int main(void)
{
    OrbisUserServiceInitializeParams params;
    memset(&params, 0, sizeof(params));
    params.priority = ORBIS_KERNEL_PRIO_FIFO_LOWEST;
    sceUserServiceInitialize(&params);
    int user = 0;
    sceUserServiceGetInitialUser(&user);
    scePadInit();
    int pad = scePadOpen(user, 0, 0, NULL);

    if (video_init() != 0)
        for (;;) sceKernelUsleep(1000000);

    app_init();
    present();

    unsigned held = 0;
    uint64_t last_power_tick = 0;
    for (;;) {
        // Read every sample buffered since the last loop: while joining a loop can take a few
        // hundred milliseconds, and a quick press must not be missed.
        OrbisPadData samples[32];
        unsigned pressed = 0;
        int n = pad >= 0 ? scePadRead(pad, samples, 32) : 0;
        for (int i = 0; i < n; i++) {
            unsigned now = map_buttons(samples[i].buttons);
            pressed |= now & ~held;
            held = now;
        }

        uint64_t now_us = sceKernelGetProcessTime();
        int dirty = app_update(pressed, now_us);
        if (app_busy() && now_us - last_power_tick > 10000000) {
            sceSystemServicePowerTick(); // keeps the console out of rest mode while joining
            last_power_tick = now_us;
        }
        if (dirty) present();
        else if (!app_busy()) sceKernelUsleep(16000);
    }
}
