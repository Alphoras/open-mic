// Measures the song clock on this PC's real sound device, silently, without the game.
//
//   engine_test.exe <song file> [seconds]
//
// The clock is asked at uneven moments, as the game would. Between two asks it must move by
// exactly the real time passed; what is left over is the timing error a player would feel.
#include "../plugin/src/audio_engine.h"
#include "../plugin/src/input_poller.h"

#include <cstdio>
#include <cstdlib>
#include <random>

using namespace festival;

static int failures = 0;
static void check(bool ok, const char* what)
{
    std::printf("%s  %s\n", ok ? "PASS" : "FAIL", what);
    failures += ok ? 0 : 1;
}

int wmain(int argc, wchar_t** argv)
{
    if (argc < 2) {
        std::printf("engine_test.exe <song file> [seconds]\n");
        return 2;
    }
    if (std::wcscmp(argv[1], L"bars") == 0) { // the preview bars: a pure note lights the right one; then real songs, for the balance
        AudioEngine e;
        e.set_volume(0.0f);
        std::array<float, 32> b{};
        check(!e.bars(1.0, b), "no bars while nothing plays");
        for (const double hz : {110.0, 1000.0, 8000.0}) {
            auto s = std::make_shared<Song>();
            for (int i = 0; i < kRate * 2; ++i)
                for (int c = 0; c < 2; ++c)
                    s->pcm.push_back(static_cast<float>(0.2 * std::sin(6.283185307 * hz * i / kRate)));
            e.set_song(s);
            e.play(0.0);
            check(e.bars(1.0, b), "bars while it plays");
            const int top = static_cast<int>(std::max_element(b.begin(), b.end()) - b.begin());
            const int want = static_cast<int>(32 * std::log(hz / 45.0) / std::log(280.0));
            std::printf("%.0f Hz: bar %d, meant %d\n", hz, top, want);
            check(std::abs(top - want) <= 1, "a note lights its own bar");
        }
        for (int a = 2; a < argc; ++a) {
            std::string error;
            auto s = decode_song(argv[a], error);
            if (!s)
                continue;
            e.set_song(s);
            e.play(0.0);
            std::array<float, 32> sum{}, most{};
            const double t0 = qpc_seconds();
            constexpr int n = 300;
            for (int i = 0; i < n; ++i) {
                e.bars(40.0 + i * 0.1, b);
                for (int k = 0; k < 32; ++k)
                    sum[k] += b[k] / n, most[k] = std::max(most[k], b[k]);
            }
            std::printf("%.2f ms each; average / most:", (qpc_seconds() - t0) * 1000.0 / n);
            for (int k = 0; k < 32; k += 2)
                std::printf(" %.2f/%.2f", sum[k], most[k]);
            std::printf("\n");
        }
        return failures ? 1 : 0;
    }
    if (std::wcscmp(argv[1], L"duck") == 0) { // the game's part is played by a silent stream in the default session
        CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        const std::filesystem::path note = std::filesystem::temp_directory_path() / "festival_duck_test.txt";
        std::filesystem::remove(note);
        AudioEngine ours;
        ours.set_volume(0.0f);
        ours.start();
        for (int i = 0; i < 100 && !ours.info().device_ok; ++i)
            Sleep(20);
        ComPtr<IMMDeviceEnumerator> all;
        ComPtr<IMMDevice> dev;
        ComPtr<IAudioClient> game, other;
        ComPtr<ISimpleAudioVolume> game_v, our_v;
        WAVEFORMATEX* fmt = nullptr;
        if (FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, IID_PPV_ARGS(&all))) ||
            FAILED(all->GetDefaultAudioEndpoint(eRender, eConsole, &dev)) ||
            FAILED(dev->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr, reinterpret_cast<void**>(game.GetAddressOf()))) ||
            FAILED(dev->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr, reinterpret_cast<void**>(other.GetAddressOf()))) ||
            FAILED(game->GetMixFormat(&fmt)) ||
            FAILED(game->Initialize(AUDCLNT_SHAREMODE_SHARED, 0, 1000000, 0, fmt, nullptr)) ||
            FAILED(other->Initialize(AUDCLNT_SHAREMODE_SHARED, 0, 1000000, 0, fmt, &festival::kOurSession)) ||
            FAILED(game->GetService(IID_PPV_ARGS(&game_v))) || FAILED(other->GetService(IID_PPV_ARGS(&our_v))) ||
            FAILED(game->Start())) {
            std::printf("FAIL  no sound device to test with\n");
            return 1;
        }
        const auto vol = [](auto& v) { float x = -1; v->GetMasterVolume(&x); return x; };
        const auto near_to = [](float a, float b) { return std::abs(a - b) < 0.01f; };
        game_v->SetMasterVolume(0.8f, nullptr);
        {
            festival::Duck d(note);
            d.set(0.2f);
            Sleep(900);
            check(near_to(vol(game_v), 0.16f), "the game's sound goes down");
            check(near_to(vol(our_v), 1.0f), "our own song does not");
            check(std::filesystem::exists(note), "the old volume is written down");
            game_v->SetMasterVolume(0.7f, nullptr);
            our_v->SetMasterVolume(0.05f, nullptr);
            Sleep(900);
            check(near_to(vol(game_v), 0.16f), "it stays down when the game sets its own level again");
            check(near_to(vol(our_v), 1.0f) && ours.repairs() > 0, "our song comes back when somebody turns it down");
            d.set(0.0f);
            Sleep(900);
            check(near_to(vol(game_v), 0.0f) && near_to(vol(our_v), 1.0f), "the game can be silent while our song is not");
            d.set(1.0f);
            Sleep(900);
            check(near_to(vol(game_v), 0.8f) && !std::filesystem::exists(note), "and comes back as it was");
            d.set(0.2f);
            Sleep(900);
        }
        check(near_to(vol(game_v), 0.8f), "also when the plugin goes in the middle of a song");
        { std::ofstream(note) << "0.8 0.16\n"; }
        game_v->SetMasterVolume(0.16f, nullptr);
        {
            festival::Duck d(note);
            Sleep(900);
            check(near_to(vol(game_v), 0.8f) && !std::filesystem::exists(note), "after a crash it is put back at the next start");
        }
        game_v->SetMasterVolume(1.0f, nullptr);
        return failures;
    }
    const double seconds = argc > 2 ? std::wcstod(argv[2], nullptr) : 20.0;
    CoInitializeEx(nullptr, COINIT_MULTITHREADED);

    std::string error;
    const double d0 = qpc_seconds();
    auto song = decode_song(argv[1], error);
    if (!song) {
        std::printf("could not decode: %s\n", error.c_str());
        return 1;
    }
    std::printf("decoded %.2f s of audio in %.0f ms\n", static_cast<double>(song->frames()) / kRate,
                (qpc_seconds() - d0) * 1000);

    AudioEngine a;
    a.set_volume(0.0f); // silent
    a.start();
    a.set_song(song);
    for (int i = 0; i < 100 && !a.info().device_ok; ++i)
        Sleep(20);
    check(a.info().device_ok, "the sound device opened");
    Sleep(500); // let the clock settle, as it does during a song's lead-in
    a.play(-0.5);
    Sleep(400);

    std::mt19937 rng(1);
    std::uniform_real_distribution<double> gap(28.0, 55.0); // the frame times in the LMB log
    double pos0 = 0.0, t0 = qpc_seconds();
    check(a.song_time_at(t0, pos0), "the clock runs in the lead-in");
    double worst_step = 0.0, sum2 = 0.0, last_pos = pos0, last_t = t0, lo = 1e9, hi = -1e9, noise = 0.0;
    int n = 0, backwards = 0;
    while (qpc_seconds() - t0 < seconds) {
        Sleep(static_cast<DWORD>(gap(rng)));
        const double t = qpc_seconds();
        double pos = 0.0;
        if (!a.song_time_at(t, pos)) {
            check(false, "the clock kept running");
            break;
        }
        const double step = ((pos - last_pos) - (t - last_t)) * 1000.0;
        const double drift = ((pos - pos0) - (t - t0)) * 1000.0;
        worst_step = std::max(worst_step, std::abs(step));
        sum2 += step * step;
        lo = std::min(lo, drift);
        hi = std::max(hi, drift);
        noise = std::max(noise, std::abs(a.info().clock_noise_ms));
        backwards += pos < last_pos;
        last_pos = pos;
        last_t = t;
        ++n;
    }
    const auto i = a.info();
    std::printf("%d readings over %.0f s: step error rms %.3f ms, worst %.3f ms; total wander %.3f ms\n", n, seconds,
                std::sqrt(sum2 / std::max(1, n)), worst_step, hi - lo);
    std::printf("raw device readings were up to %.2f ms off; %.1f ms buffered; %u underruns\n", noise, i.buffer_ms,
                i.underruns);
    check(worst_step < 1.0, "no step is off by 1 ms or more");
    check(hi - lo < 3.0, "the clock wanders less than 3 ms in total");
    check(backwards == 0, "the clock never goes backwards");

    // Pausing holds the position; resuming carries on from there.
    a.pause(true);
    Sleep(300);
    const double held = a.info().position;
    Sleep(300);
    check(!a.info().playing && a.info().position == held, "pause holds the position");
    a.pause(false);
    Sleep(300);
    double after = 0.0;
    check(a.song_time_at(qpc_seconds(), after) && after > held && after < held + 0.35, "resume carries on from there");

    // The input thread: presses it is handed come back once, in order, and only while listening.
    InputPoller in;
    in.any_window = true;
    in.start();
    in.inject(1, true);
    check(in.take().empty(), "presses are ignored while not listening");
    in.listen(true);
    Sleep(1500);
    in.inject(2, true);
    in.inject(2, true);
    in.inject(2, false);
    const auto ev = in.take();
    int lane2 = 0;
    for (const auto& e : ev)
        lane2 += e.lane == 2;
    check(lane2 == 2, "a repeated press counts once");
    std::printf("input thread: longest gap in the last second %.2f ms; controller: %s\n", in.poll_gap_ms(), in.pad_kind());
    check(in.poll_gap_ms() > 0.0 && in.poll_gap_ms() < 8.0, "buttons are read at least every 8 ms");

    uint32_t b = 0;
    uint8_t usb[64] = {0x01};
    usb[8] = 0x20 | 0x06; // cross + d-pad left
    usb[9] = 0x02;        // R1
    check(parse_sony_report(0x0CE6, usb, 64, b) && b == (PAD_CROSS | PAD_LEFT | PAD_R1), "DualSense USB report");
    uint8_t bt[78] = {0x31};
    bt[9] = 0x80 | 0x08; // triangle, d-pad centred
    check(parse_sony_report(0x0CE6, bt, 78, b) && b == PAD_TRIANGLE, "DualSense Bluetooth report");

    in.shutdown();
    a.shutdown();
    CoUninitialize();
    std::printf(failures ? "%d FAILED\n" : "all passed\n", failures);
    return failures ? 1 : 0;
}
