#include "audio_sdl.cpp"
#include "audio.cpp"
#include <cassert>
#ifdef SHEEPSHAVER
decltype(VMBaseDiff) VMBaseDiff{};
uint8 gKernelData[0x2000]{};
#else
decltype(MEMBaseDiff) MEMBaseDiff{};
#endif
static std::atomic<bool> requested(false);
void SetInterruptFlag(uint32) { requested = true; }
void ClearInterruptFlag(uint32) { requested = false; }
void TriggerInterrupt() {}
static void await_request()
{
    for (int i = 0; i < 1000 && !audio_callback_waiting; ++i)
        SDL_Delay(1);
    assert(requested && audio_callback_waiting);
}
int main()
{
    assert(SDL_Init(SDL_INIT_AUDIO) == 0);
    for (int i = 0; i < 50; ++i) {
        audio_irq_done_sem = SDL_CreateSemaphore(0);
        SDL_AudioSpec spec = {};
        spec.freq = 44100;
        spec.channels = 2;
        spec.format = AUDIO_S16MSB;
        spec.samples = 256;
        spec.callback = stream_func;
        assert(SDL_OpenAudio(&spec, NULL) == 0);
        audio_open = true;
        audio_stopping = false;
        audio_data = 123;
        AudioStatus.num_sources = 1;
        AudioStatus.mixer = 456;
        open_count = 2;
        AudioAvailable = true;
        SDL_PauseAudio(0);
        await_request();
        AudioReset();
        assert(!AudioAvailable && !audio_data && !AudioStatus.mixer && !AudioStatus.num_sources && !open_count);
        assert(!audio_callback_waiting && !requested && !SDL_SemValue(audio_irq_done_sem));
        SDL_LockAudio();
        audio_data = 123;
        AudioStatus.num_sources = 1;
        AudioStatus.mixer = 456;
        SDL_UnlockAudio();
        await_request();
        AudioExit();
        assert(!audio_open && !audio_irq_done_sem && !audio_callback_waiting);
        AudioReset();
    }
    SDL_Quit();
    puts("PASS: 50 blocked resets, 50 blocked shutdowns, 50 device reopen cycles without watchdog");
}
