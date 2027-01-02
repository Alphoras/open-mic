// Makes the band's movements for a song without the game, the way festival.asi does: python tests/check_moves.py measures them.
//
//   moves_test.exe <folder with .moves> <folder for the clips> <chart.luau> <who,who> [from to] [song.m4a]
#include "../plugin/src/moves.h"

#include <chrono>
#include <cstdio>
#include <regex>

using namespace festival;
int wmain(int argc, wchar_t** argv)
{
    if (argc < 5)
        return 2;
    try {
        std::ifstream f(std::filesystem::path(argv[3]), std::ios::binary);
        const std::string chart(std::istreambuf_iterator<char>(f), {});
        const auto value = [&](const char* key) {
            std::smatch m;
            if (!std::regex_search(chart, m, std::regex(std::string(key) + " = ([0-9.]+)")))
                throw std::runtime_error("no chart");
            return std::atof(m[1].str().c_str());
        };
        moves::Request r;
        r.bpm = value("bpm"), r.first_beat = value("first_beat"), r.seed = std::filesystem::path(argv[3]).parent_path().filename().string();
        r.from = argc > 6 ? _wtof(argv[5]) : r.first_beat - 240 / r.bpm - .05;
        r.to = argc > 6 ? _wtof(argv[6]) : value("length") + 8;
        for (const wchar_t* c = argv[4]; *c;) {
            std::string w;
            for (; *c && *c != L','; ++c)
                w += static_cast<char>(*c);
            r.who.push_back(w);
            c += *c ? 1 : 0;
        }
        const size_t a = chart.find("hard = [["), b = chart.find("]]", a);
        for (size_t at = chart.find("{ ", a); at < b; at = chart.find("{ ", at + 1)) {
            double t = 0, held = 0;
            int lane = 0;
            if (sscanf_s(chart.c_str() + at, "{ %lf, %d, %lf", &t, &lane, &held) == 3)
                r.notes.push_back({static_cast<int>(std::lround((t - r.first_beat) * r.bpm / 15)), held * r.bpm / 60});
        }
        std::shared_ptr<Song> song;
        if (argc > 7) {
            CoInitializeEx(nullptr, COINIT_MULTITHREADED);
            std::string error;
            song = decode_song(argv[7], error);
            std::printf("song: %s\n", song ? "read" : error.c_str());
            std::printf("loud:");
            for (const double v : moves::loud_bars(song.get(), r))
                std::printf(" %.2f", v);
            std::printf("\n");
        }
        const auto began = std::chrono::steady_clock::now();
        const std::string hands = moves::Maker(argv[1], argv[2]).make(r, "test", song.get());
        std::printf("hands: %s\n", hands.c_str());
        std::printf("made in %.2f s, from %.4f, bpm %.4f, first beat %.4f, %zu notes\n", std::chrono::duration<double>(std::chrono::steady_clock::now() - began).count(), r.from, r.bpm, r.first_beat, r.notes.size());
    } catch (const std::exception& e) {
        std::printf("FAIL  %s\n", e.what());
        return 1;
    }
    return 0;
}
