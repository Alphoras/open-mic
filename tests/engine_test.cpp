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
        ComPtr<IAudioClient> game, heard;
        ComPtr<IAudioRenderClient> game_out;
        ComPtr<IAudioCaptureClient> heard_in;
        ComPtr<ISimpleAudioVolume> game_v, our_v;
        ComPtr<IChannelAudioVolume> game_c, our_c;
        WAVEFORMATEX fmt{WAVE_FORMAT_IEEE_FLOAT, 2, kRate, kRate * 8, 8, 32, 0};
        constexpr DWORD any = AUDCLNT_STREAMFLAGS_AUTOCONVERTPCM | AUDCLNT_STREAMFLAGS_SRC_DEFAULT_QUALITY;
        const auto open = [&](auto& c) {
            return SUCCEEDED(dev->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr, reinterpret_cast<void**>(c.GetAddressOf())));
        };
        if (FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, IID_PPV_ARGS(&all))) ||
            FAILED(all->GetDefaultAudioEndpoint(eRender, eConsole, &dev)) || !open(game) || !open(heard) ||
            FAILED(game->Initialize(AUDCLNT_SHAREMODE_SHARED, any, 4000000, 0, &fmt, nullptr)) ||
            FAILED(heard->Initialize(AUDCLNT_SHAREMODE_SHARED, any | AUDCLNT_STREAMFLAGS_LOOPBACK, 4000000, 0, &fmt, nullptr)) ||
            FAILED(game->GetService(IID_PPV_ARGS(&game_v))) || FAILED(game->GetService(IID_PPV_ARGS(&game_c))) ||
            FAILED(game->GetService(IID_PPV_ARGS(&game_out))) || FAILED(heard->GetService(IID_PPV_ARGS(&heard_in)))) {
            std::printf("FAIL  no sound device to test with\n");
            return 1;
        }
        { // our own stream's slider, as the mixer has it
            ComPtr<IAudioSessionManager2> manager;
            ComPtr<IAudioSessionEnumerator> list;
            int n = 0;
            if (SUCCEEDED(dev->Activate(__uuidof(IAudioSessionManager2), CLSCTX_ALL, nullptr, reinterpret_cast<void**>(manager.GetAddressOf()))) &&
                SUCCEEDED(manager->GetSessionEnumerator(&list)) && SUCCEEDED(list->GetCount(&n)))
                for (int k = 0; k < n; ++k) {
                    ComPtr<IAudioSessionControl> c;
                    ComPtr<IAudioSessionControl2> c2;
                    DWORD pid = 0;
                    if (SUCCEEDED(list->GetSession(k, &c)) && SUCCEEDED(c.As(&c2)) && SUCCEEDED(c2->GetProcessId(&pid)) &&
                        pid == GetCurrentProcessId() && festival::is_ours(c2.Get()))
                        c.As(&our_v), c.As(&our_c);
                }
        }
        check(our_v && our_c, "our own stream is found");
        if (!our_v || !our_c)
            return 1;
        // The game plays a note too high and too quiet to notice; the loopback tells how much of it reaches the speakers.
        constexpr double hz = 17000.0, loud = 0.002;
        std::atomic<bool> enough = false;
        std::atomic<float> level = 0.0f;
        game->Start();
        heard->Start();
        std::thread player([&] {
            CoInitializeEx(nullptr, COINIT_MULTITHREADED);
            UINT32 size = 0;
            int64_t at = 0;
            double c = 0, s = 0;
            int got = 0;
            game->GetBufferSize(&size);
            while (!enough) {
                UINT32 queued = 0;
                BYTE* raw = nullptr;
                game->GetCurrentPadding(&queued);
                if (const UINT32 n = size - queued; n > 0 && SUCCEEDED(game_out->GetBuffer(n, &raw))) {
                    for (UINT32 i = 0; i < n; ++i, ++at)
                        reinterpret_cast<float*>(raw)[i * 2] = reinterpret_cast<float*>(raw)[i * 2 + 1] =
                            static_cast<float>(loud * std::sin(6.283185307179586 * hz * static_cast<double>(at) / kRate));
                    game_out->ReleaseBuffer(n, 0);
                }
                UINT32 n = 0;
                DWORD flags = 0;
                while (SUCCEEDED(heard_in->GetNextPacketSize(&n)) && n > 0 && SUCCEEDED(heard_in->GetBuffer(&raw, &n, &flags, nullptr, nullptr))) {
                    for (UINT32 i = 0; i < n; ++i) {
                        const double x = (flags & AUDCLNT_BUFFERFLAGS_SILENT) ? 0.0 : reinterpret_cast<float*>(raw)[i * 2];
                        c += x * std::cos(6.283185307179586 * hz * got / kRate);
                        s += x * std::sin(6.283185307179586 * hz * got / kRate);
                        if (++got == kRate / 5) {
                            level = static_cast<float>(2.0 * std::sqrt(c * c + s * s) / got / loud);
                            c = s = 0, got = 0;
                        }
                    }
                    heard_in->ReleaseBuffer(n);
                }
                Sleep(10);
            }
            CoUninitialize();
        });
        const auto vol = [](auto& v) { float x = -1; v->GetMasterVolume(&x); return x; };
        const auto part = [](auto& v) { float a = -1, b = -1; v->GetChannelVolume(0, &a); v->GetChannelVolume(1, &b); return a == b ? a : -1.0f; };
        const auto muted = [](auto& v) { BOOL x = FALSE; v->GetMute(&x); return x != FALSE; };
        const auto near_to = [](float a, float b) { return std::abs(a - b) < 0.01f; };
        const auto both = [&](float v) { return near_to(vol(game_v), v) && near_to(vol(our_v), v); };
        const float ones[2] = {1.0f, 1.0f}, none[2] = {0.0f, 0.0f};
        game_c->SetAllVolumes(2, ones, nullptr);
        game_v->SetMute(FALSE, nullptr);
        game_v->SetMasterVolume(1.0f, nullptr);
        our_v->SetMasterVolume(1.0f, nullptr);
        Sleep(1500);
        const float full = level;
        game_v->SetMasterVolume(0.3f, nullptr);
        Sleep(900);
        const float before = level;
        std::printf("heard of the game: %.3f at 100 %%, %.3f at 30 %%\n", full, before);
        check(full > 0.05f && before > 0.04f * full && before < 0.5f * full, "the game's note is heard, and its slider works");
        {
            festival::Duck d(note);
            d.set(0.0f);
            Sleep(1200);
            std::printf("heard of the game in a song: %.4f\n", level.load());
            check(level < 0.03f * before, "in a song nothing of the game is heard");
            check(near_to(part(game_c), 0.0f) && near_to(part(our_c), 1.0f), "only the game's channels go down");
            check(near_to(vol(game_v), 0.3f), "the game's slider stays where the player has it");
            check(near_to(vol(our_v), 0.3f), "our song is no louder than that slider");
            check(std::filesystem::exists(note), "a note is left while the game is down");
            game_v->SetMasterVolume(0.1f, nullptr);
            our_v->SetMasterVolume(0.1f, nullptr);
            Sleep(1500);
            check(both(0.1f), "turned down in a song: it stays down");
            game_v->SetMasterVolume(0.5f, nullptr);
            Sleep(900);
            check(both(0.5f), "only the game's slider moved: our song follows");
            our_v->SetMasterVolume(0.05f, nullptr);
            Sleep(1500);
            check(near_to(vol(game_v), 0.5f) && near_to(vol(our_v), 0.05f), "only our song's slider moved: it is left alone");
            game_v->SetMute(TRUE, nullptr);
            Sleep(900);
            check(muted(game_v) && muted(our_v), "muted: our song too");
            game_v->SetMute(FALSE, nullptr);
            Sleep(900);
            check(!muted(game_v) && !muted(our_v), "and back");
            game_c->SetAllVolumes(2, ones, nullptr);
            Sleep(900);
            check(near_to(part(game_c), 0.0f), "the game stays down when its channels are set again");
            d.set(0.2f);
            Sleep(900);
            check(near_to(part(game_c), 0.2f), "it can be quiet instead of silent");
            d.set(1.0f);
            Sleep(900);
            check(near_to(part(game_c), 1.0f) && near_to(vol(game_v), 0.5f) && !std::filesystem::exists(note), "after the song the game is back");
            check(level > before, "and heard again");
            d.set(0.0f);
            Sleep(900);
        }
        check(near_to(part(game_c), 1.0f) && !std::filesystem::exists(note), "also when the plugin goes in the middle of a song");
        { std::ofstream(note) << "channels\n"; }
        game_c->SetAllVolumes(2, none, nullptr);
        {
            festival::Duck d(note);
            Sleep(900);
            check(near_to(part(game_c), 1.0f) && near_to(vol(game_v), 0.5f), "after a crash it is put back at the next start");
            ComPtr<IAudioClient> late;
            ComPtr<IChannelAudioVolume> late_c;
            constexpr GUID other = {0x1f0a7c52, 0x3d1e, 0x4c60, {0x8a, 0x11, 0x52, 0x9e, 0x07, 0x44, 0xb3, 0x6d}};
            check(open(late) && SUCCEEDED(late->Initialize(AUDCLNT_SHAREMODE_SHARED, any, 4000000, 0, &fmt, &other)) &&
                      SUCCEEDED(late->GetService(IID_PPV_ARGS(&late_c))) && SUCCEEDED(late_c->SetAllVolumes(2, none, nullptr)),
                  "another sound of the game opens later");
            Sleep(2600);
            check(late_c && near_to(part(late_c), 1.0f), "and is put back too");
        }
        check(!std::filesystem::exists(note), "then the note is gone");
        for (const bool at_once : {false, true}) {
            { std::ofstream(note) << "0.8 0\n"; }
            game_v->SetMasterVolume(0.0f, nullptr);
            festival::Duck d(note);
            if (at_once)
                d.set(0.0f);
            Sleep(900);
            check(near_to(vol(game_v), 0.8f), at_once ? "the same when a song starts at once" : "a slider left at 0 by version 1.0.0 is put back");
            if (at_once)
                check(near_to(vol(our_v), 0.8f), "and our song gets that level");
        }
        enough = true;
        player.join();
        game_v->SetMasterVolume(1.0f, nullptr);
        our_v->SetMasterVolume(1.0f, nullptr);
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

    // A guitar: the frets are A B Y X, the strum bar is the D-pad
    const uint32_t frets[] = {PAD_CROSS, PAD_CIRCLE, PAD_TRIANGLE, PAD_SQUARE, PAD_L1};
    for (int lane = 1; lane <= 5; ++lane)
        in.bind(lane, 0, frets[lane - 1]);
    const auto played = [&in](std::initializer_list<uint32_t> steps, int gap_ms = 2) {
        in.take();
        for (const uint32_t s : steps) {
            in.inject_pad(s);
            Sleep(gap_ms);
        }
        std::string out;
        for (const auto& e : in.take())
            out += (e.down ? "+" : "-") + std::to_string(e.lane);
        return out;
    };
    const uint32_t G = PAD_CROSS, R = PAD_CIRCLE, O = PAD_L1, U = PAD_UP, D = PAD_DOWN;
    check(played({G, G | D, G, 0}) == "+1-1", "guitar without strumming: a fret plays, the strum bar does nothing");
    in.bind(6, 0, PAD_UP);
    in.bind(7, 0, PAD_DOWN);
    in.bind(8, 0, PAD_TILT);
    check(played({G, G | D, G | U, G, 0}) == "+1+7+6-7-6-1", "the strum bar down and up, and the fret");
    check(played({O, O | PAD_TILT, O, 0}) == "+5+8-8-5", "the tilt counts beside the orange fret");
    in.take();
    in.inject_pad(G | R | D);
    const auto s = in.take();
    check(s.size() == 3 && s[2].lane == 7 && s[2].frets == 3, "a strum knows its frets, also those of the same moment");
    in.listen(false);
    in.listen(true);
    in.inject_pad(G | R);
    const auto again = in.take();
    check(again.size() == 2 && again[1].frets == 3, "frets still down after a pause are known");
    in.inject_pad(0);

    const auto tilts = [](std::initializer_list<std::pair<double, int>> parts) { // seconds at a height; how often it fires
        Tilt tilt;
        int fired = 0;
        double t = 10;
        bool was = false;
        for (const auto& [secs, y] : parts)
            for (const double end = t + secs; t < end; t += 0.001) {
                const bool up = tilt.feed(y, t);
                fired += up && !was;
                was = up;
            }
        return fired;
    };
    check(tilts({{2, 1500}, {1, 30000}, {1, 1500}, {1, 30000}}) == 2, "held up twice: two tilts");
    check(tilts({{2, -32768}, {1, 0}}) == 1, "another place to rest");
    check(tilts({{2, 20000}, {1, -5000}}) == 1, "the other way round");
    check(tilts({{2, 0}, {0.02, 32000}, {1, 0}, {1, 9000}}) == 0, "a shake or a small move is no tilt");
    check(tilts({{1, 0}, {1, 20000}, {1, 11000}, {1, 20000}}) == 1, "one tilt that wavers");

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
