// Checks the radio's songs without the game: finding the open file, telling songs apart, searching, decoding.
//
//   radio_test.exe <audio.rpf> <radio_places.txt> <work folder> [folder with the .m4a copies | search]
//
// The work folder gets a small stand-in for another version of the game; delete it afterwards, it has game music in it.
#include "../plugin/src/radio_songs.h"

#include <cstdio>

using namespace festival;
namespace fs = std::filesystem;
static int failures = 0;
static void check(bool ok, const char* what)
{
    std::printf("%s  %s\n", ok ? "PASS" : "FAIL", what);
    failures += ok ? 0 : 1;
}
struct Row {
    std::string id, mark;
    uint64_t at, size;
    uint32_t length;
};
static RadioSongs::Report wait(RadioSongs& r)
{
    for (;;) {
        const auto a = r.report();
        if (a.state == RadioSongs::State::ready || a.state == RadioSongs::State::missing)
            return a;
        Sleep(5);
    }
}

int wmain(int argc, wchar_t** argv)
{
    if (argc < 4)
        return 2;
    CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    const std::wstring rpf = argv[1];
    const fs::path list = argv[2], work = argv[3];
    fs::create_directories(work);
    std::vector<Row> rows;
    {
        std::ifstream in(list);
        Row r;
        while (in >> r.id >> r.at >> r.size >> r.mark >> r.length)
            rows.push_back(r);
    }
    const auto tell = [](bool w, const std::string& s) { std::printf("      %s%s\n", w ? "(warning) " : "", s.c_str()); };

    if (argc > 4 && std::wcscmp(argv[4], L"search") == 0) { // a list that is wrong about some songs: how long does the whole file take?
        const HANDLE game = CreateFileW(rpf.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
        RadioSongs r;
        r.say = tell;
        r.start(list, work / "memory_search.txt", false);
        const auto a = wait(r);
        CloseHandle(game);
        check(a.found == static_cast<int>(rows.size()), "every song was found again");
        return failures;
    }
    { // no file open
        RadioSongs r;
        r.say = tell;
        r.patience = 0.1;
        r.start(list, work / "none.txt", false);
        const auto a = wait(r);
        check(a.state == RadioSongs::State::missing && a.why == "file", "without the game's file it says so");
        std::string e;
        check(!r.decode(rows[0].id, e) && !e.empty(), "and plays nothing");
    }
    HANDLE in = nullptr, out = nullptr; // a pipe somebody waits on, as games have them
    CreatePipe(&in, &out, nullptr, 0);
    std::thread stuck([&] {
        char c;
        DWORD n;
        ReadFile(in, &c, 1, &n, nullptr);
    });
    Sleep(100);
    {
        const HANDLE game = CreateFileW(rpf.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_FLAG_OVERLAPPED, nullptr); // open as strictly as a game might
        RadioSongs r;
        r.say = tell;
        double t = qpc_seconds();
        r.start(list, work / "none.txt", false);
        const auto a = wait(r);
        std::printf("      found and checked in %.2f s\n", qpc_seconds() - t);
        check(a.state == RadioSongs::State::ready && a.found == static_cast<int>(rows.size()) && a.gone.empty(), "every song is where the list says, past a stuck pipe");
        int good = 0, same = 0, tried = 0;
        double most = 0.0, longest = 0.0;
        for (size_t i = 0; i < rows.size(); i += 29) {
            std::string e;
            t = qpc_seconds();
            const auto s = r.decode(rows[i].id, e);
            most = std::max(most, qpc_seconds() - t);
            ++tried;
            if (!s) {
                std::printf("      %s: %s\n", rows[i].id.c_str(), e.c_str());
                continue;
            }
            longest = std::max(longest, std::abs(static_cast<double>(s->frames()) - rows[i].length / 2.0) / kRate);
            ++good;
            if (argc < 5)
                continue;
            const auto m = decode_song((fs::path(argv[4]) / rows[i].id / "song.m4a").wstring(), e); // the copy the charts were made for
            if (!m)
                continue;
            const int64_t from = m->frames() / 2, len = kRate;
            double best = -1.0;
            int at = 0;
            for (int d = -480; d <= 480; ++d) {
                double xy = 0, xx = 0, yy = 0;
                for (int64_t k = 0; k < len; k += 3) {
                    const double x = s->pcm[(from + k + d) * 2], y = m->pcm[(from + k) * 2];
                    xy += x * y, xx += x * x, yy += y * y;
                }
                if (const double c = xy / std::sqrt(xx * yy + 1e-12); c > best)
                    best = c, at = d;
            }
            const bool ok = best > 0.98 && std::abs(at) <= 2 && std::abs(s->level - m->level) < 0.02;
            same += ok;
            if (!ok)
                std::printf("      %s: alike %.4f, shift %d samples, level %.3f and %.3f\n", rows[i].id.c_str(), best, at, s->level, m->level);
        }
        std::printf("      %d songs, the slowest in %.2f s, length off by at most %.3f s\n", good, most, longest);
        check(good == tried, "songs decode");
        if (argc > 4)
            check(same == tried, "each sounds like its copy, as loud, and not shifted");
        std::string e;
        const auto& b = rows[1];
        check(!decode_radio(rpf, rows[0].at, std::stoul(b.mark, nullptr, 16), b.length, e), "another song in its place is refused");
        check(!decode_radio(rpf, 12345, 1, 1, e) && !decode_radio(rpf, ~0ull >> 2, 1, 1, e), "so is a place with no song");
        CloseHandle(game);
    }
    { // another version: a small file with five songs in other places, one of them across the edge of a part, one cut off
        const fs::path dir = work / "other";
        fs::create_directories(dir);
        const fs::path other = dir / "audio.rpf";
        {
            const FileHandle f(rpf, 0);
            std::ofstream o(other, std::ios::binary | std::ios::trunc);
            const uint64_t to[] = {1 << 20, (8 << 20) - 64, 20 << 20, 31 << 20, 44 << 20};
            for (int i = 0; i < 5; ++i) {
                std::vector<char> a(rows[i * 7].size);
                f.read(rows[i * 7].at, a.data(), a.size());
                if (i == 4)
                    a.resize(a.size() / 2);
                o.seekp(static_cast<std::streamoff>(to[i]));
                o.write(a.data(), static_cast<std::streamsize>(a.size()));
            }
        }
        const HANDLE game = CreateFileW(other.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
        for (int go = 0; go < 2; ++go) {
            RadioSongs r;
            r.say = tell;
            r.start(list, work / "memory.txt", false);
            const auto a = wait(r);
            check(a.state == RadioSongs::State::ready && a.found == 4, go ? "and remembered the next time" : "moved songs are found by a search");
            std::string e;
            check(r.decode(rows[7].id, e) != nullptr, "a moved song plays");
            check(!r.decode(rows[28].id, e) && !r.decode(rows[1].id, e), "one that is cut off or not there does not");
        }
        CloseHandle(game);
    }
    DWORD n;
    WriteFile(out, "x", 1, &n, nullptr);
    stuck.join();
    std::printf("%s\n", failures ? "FAILED" : "all passed");
    return failures;
}
