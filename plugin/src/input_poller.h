// Festival input: stamps lane presses with the time they happened.
//
// The game runs at 20-30 real frames a second here, so a script that reads buttons once a
// frame can be 35-50 ms late. This reads the keyboard and XInput pads every millisecond and
// a DualSense / DualShock 4 as its reports arrive. It only listens, and only while the
// game's own window is in front and a song or a test has asked for it.
#pragma once

#include "audio_engine.h" // qpc_seconds

#include <hidsdi.h>
#include <setupapi.h>
#include <xinput.h>

#include <array>
#include <functional>

namespace festival {

enum PadBit : uint32_t {
    PAD_UP = 1u << 0,
    PAD_DOWN = 1u << 1,
    PAD_LEFT = 1u << 2,
    PAD_RIGHT = 1u << 3,
    PAD_CROSS = 1u << 4,    // A
    PAD_CIRCLE = 1u << 5,   // B
    PAD_SQUARE = 1u << 6,   // X
    PAD_TRIANGLE = 1u << 7, // Y
    PAD_MENU = 1u << 20,    // what opens the game's own menus; never a lane
    PAD_TILT = 1u << 21,    // a guitar held up
    PAD_L1 = 1u << 8,
    PAD_R1 = 1u << 9,
    PAD_L2 = 1u << 10,
    PAD_R2 = 1u << 11,
};

inline uint32_t pad_bit(std::string_view n)
{
    struct Name {
        const char* a;
        const char* b;
        uint32_t bit;
    };
    static constexpr Name names[] = {
        {"DPAD_UP", "UP", PAD_UP},       {"DPAD_DOWN", "DOWN", PAD_DOWN},
        {"DPAD_LEFT", "LEFT", PAD_LEFT}, {"DPAD_RIGHT", "RIGHT", PAD_RIGHT},
        {"CROSS", "A", PAD_CROSS},       {"CIRCLE", "B", PAD_CIRCLE},
        {"SQUARE", "X", PAD_SQUARE},     {"TRIANGLE", "Y", PAD_TRIANGLE},
        {"L1", "LB", PAD_L1},            {"R1", "RB", PAD_R1},
        {"L2", "LT", PAD_L2},            {"R2", "RT", PAD_R2},
        {"TILT", "TILT", PAD_TILT},
    };
    for (const auto& e : names)
        if (n == e.a || n == e.b)
            return e.bit;
    return 0;
}

// The buttons of one HID input report, or false when it is not a layout we know.
inline bool parse_sony_report(uint16_t pid, const uint8_t* d, size_t len, uint32_t& out)
{
    const bool ds4 = pid == 0x05C4 || pid == 0x09CC;
    const uint8_t* faces = nullptr;
    const uint8_t* shoulders = nullptr;
    if (ds4) {
        if (d[0] == 0x01 && len >= 10)
            faces = d + 5;
        else if (d[0] == 0x11 && len >= 12)
            faces = d + 7;
    } else if (d[0] == 0x31 && len >= 12) { // DualSense, Bluetooth, full report
        faces = d + 9;
    } else if (d[0] == 0x01 && len >= 64) { // DualSense, USB
        faces = d + 8;
    } else if (d[0] == 0x01 && len >= 10) { // DualSense, Bluetooth, short report
        faces = d + 5;
    }
    if (!faces)
        return false;
    shoulders = faces + 1;
    uint32_t b = 0;
    static constexpr uint32_t hat[8] = {PAD_UP,   PAD_UP | PAD_RIGHT,  PAD_RIGHT, PAD_RIGHT | PAD_DOWN,
                                        PAD_DOWN, PAD_DOWN | PAD_LEFT, PAD_LEFT,  PAD_LEFT | PAD_UP};
    if ((faces[0] & 0x0F) < 8)
        b |= hat[faces[0] & 0x0F];
    if (faces[0] & 0x10) b |= PAD_SQUARE;
    if (faces[0] & 0x20) b |= PAD_CROSS;
    if (faces[0] & 0x40) b |= PAD_CIRCLE;
    if (faces[0] & 0x80) b |= PAD_TRIANGLE;
    if ((shoulders[0] & 0x30) || (shoulders[1] & 0x02)) b |= PAD_MENU; // Options, Create, the touchpad
    if (shoulders[0] & 0x01) b |= PAD_L1;
    if (shoulders[0] & 0x02) b |= PAD_R1;
    if (shoulders[0] & 0x04) b |= PAD_L2;
    if (shoulders[0] & 0x08) b |= PAD_R2;
    out = b;
    return true;
}

// A guitar held up. Xbox guitars are said to report it on the right stick's Y, but not all from the same place: so the first
// moment is how it is held, and a big change from there, either way, counts once until it is back.
struct Tilt {
    static constexpr double kSettle = 0.25, kSure = 0.040; // s; a hard strum shakes it for less than that
    static constexpr int kOn = 14000, kOff = 8000;
    double began = -1, over = -1, sum = 0;
    int n = 0, rest = 0, lowest = 32767, highest = -32768;
    bool up = false;

    bool feed(int y, double t)
    {
        if (began < 0)
            began = t;
        lowest = std::min(lowest, y);
        highest = std::max(highest, y);
        if (t - began < kSettle || n == 0) {
            sum += y;
            rest = static_cast<int>(sum / ++n);
            return false;
        }
        const int off = std::abs(y - rest);
        if (off < (up ? kOff : kOn)) {
            over = -1;
            up = false;
        } else if (!up) {
            if (over < 0)
                over = t;
            up = t - over >= kSure;
        }
        return up;
    }
};

struct LaneEvent {
    double t; // QPC seconds
    int lane; // 1..kLanes
    bool down;
    int frets;   // which of lanes 1-4 a controller holds since, a bit each
    char source; // 'k' keyboard, 'x' XInput, 'h' DualSense / DualShock 4, 's' script
};

class InputPoller {
public:
    static constexpr int kLanes = 8; // four notes, the overdrive, and for a guitar the strum bar up and down, and the tilt

    ~InputPoller() { shutdown(); }

    void start()
    {
        if (poll_.joinable())
            return;
        quit_ = false;
        poll_ = guarded("the buttons", [this] { poll_loop(); });
        hid_ = guarded("the controller", [this] { hid_loop(); });
    }
    void shutdown()
    {
        quit_ = true;
        if (poll_.joinable())
            poll_.join();
        if (hid_.joinable())
            hid_.join();
    }

    void bind(int lane, int vk, uint32_t pad)
    {
        if (lane < 1 || lane > kLanes)
            return;
        std::lock_guard lock(m_);
        vk_[lane - 1] = vk;
        pad_[lane - 1] = pad;
    }
    void listen(bool on)
    {
        std::lock_guard lock(m_);
        if (on && !listening_) {
            events_.clear();
            down_.fill(0);
            ++round_;
        }
        listening_ = on;
    }
    std::vector<LaneEvent> take()
    {
        std::lock_guard lock(m_);
        std::vector<LaneEvent> out;
        out.swap(events_);
        return out;
    }
    // For the tests: the buttons of a controller that is not there
    void inject_pad(uint32_t buttons)
    {
        report_pad('p', buttons, test_pad_, qpc_seconds());
    }
    void inject(int lane, bool down) { report('s', lane, down, qpc_seconds()); }

    const char* pad_kind() const { return pad_kind_.load(); }
    // When a button that opens the game's own menu was last down
    double menu_at() const { return menu_at_.load(); }
    double poll_gap_ms() const { return worst_gap_ms_.load(); }

    // The harness has no window in front.
    bool any_window = false;
    // Called about every millisecond while listening. Set it before start().
    std::function<void(double)> each_ms;
    // Lines for the log that help to find out how a guitar behaves
    std::function<void(const std::string&)> say;

private:
    std::atomic<double> menu_at_{-1e9};
    static int source_bit(char s) { return s == 'k' ? 1 : s == 'x' ? 2 : s == 'h' ? 4 : s == 'p' ? 16 : 8; }

    struct Pad {
        uint32_t before = 0;
        unsigned round = 0;
    };
    // The frets that are down, not counting the keyboard
    int frets() const
    {
        int f = 0;
        for (int i = 0; i < 4; ++i)
            f |= (down_[i] & ~source_bit('k')) ? 1 << i : 0;
        return f;
    }

    void report(char source, int lane, bool down, double t)
    {
        std::lock_guard lock(m_);
        if (!listening_ || lane < 1 || lane > kLanes)
            return;
        // One lane can be held from two places at once: it is up when all let go.
        int& held = down_[lane - 1];
        const int was = held;
        held = down ? (held | source_bit(source)) : (held & ~source_bit(source));
        if ((was != 0) == (held != 0))
            return;
        if (events_.size() < 512)
            events_.push_back({t, lane, held != 0, frets(), source});
    }
    void report_pad(char source, uint32_t now, Pad& pad, double t)
    {
        if (const unsigned r = round_; pad.round != r) { // listening began anew: what is down counts as pressed now
            pad.round = r;
            pad.before = 0;
        }
        const uint32_t before = pad.before;
        if (now == before)
            return;
        std::array<uint32_t, kLanes> pads;
        {
            std::lock_guard lock(m_);
            pads = pad_;
        }
        if (now & PAD_MENU)
            menu_at_ = t;
        for (int i = 0; i < kLanes; ++i) { // the frets come before the strum bar, so a strum knows its frets
            const bool a = (before & pads[i]) != 0, b = (now & pads[i]) != 0;
            if (a != b)
                report(source, i + 1, b, t);
        }
        pad.before = now;
    }

    bool in_front()
    {
        if (any_window)
            return true;
        DWORD pid = 0;
        GetWindowThreadProcessId(GetForegroundWindow(), &pid);
        return pid == GetCurrentProcessId();
    }

    void poll_loop()
    {
        SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_HIGHEST);
        HANDLE timer = CreateWaitableTimerExW(nullptr, nullptr, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION, TIMER_ALL_ACCESS);
        using GetState = DWORD(WINAPI*)(DWORD, XINPUT_STATE*);
        // By full path: the xinput1_4.dll beside the game is VISE's loader.
        wchar_t sys[MAX_PATH]{};
        GetSystemDirectoryW(sys, MAX_PATH);
        HMODULE xi = LoadLibraryW((std::wstring(sys) + L"\\xinput1_4.dll").c_str());
        const auto get_state = xi ? reinterpret_cast<GetState>(GetProcAddress(xi, "XInputGetState")) : nullptr;
        using GetCaps = DWORD(WINAPI*)(DWORD, DWORD, XINPUT_CAPABILITIES*);
        const auto get_caps = xi ? reinterpret_cast<GetCaps>(GetProcAddress(xi, "XInputGetCapabilities")) : nullptr;
        std::array<Tilt, 4> tilt;
        unsigned round = 0;
        int told = 0;
        // After a song: how far the stick went that should be the tilt
        const auto tell_range = [&] {
            for (int i = 0; i < 4; ++i)
                if (say && tilt[i].n > 0 && told < 40) {
                    ++told;
                    char b[160];
                    std::snprintf(b, sizeof(b), "guitar: controller %d, right stick up and down: at rest %d, went from %d to %d", i + 1, tilt[i].rest, tilt[i].lowest, tilt[i].highest);
                    say(b);
                }
            tilt = {};
        };
        uint32_t slots = 0; // the XInput controllers that are there, a bit each: a guitar is often not the first
        bool look = true;
        double next_scan = 0.0, last = qpc_seconds(), gap_since = last, worst = 0.0;
        Pad pad_before;
        std::array<bool, kLanes> key_before{};
        while (!quit_) {
            bool on;
            bool guitar;
            std::array<int, kLanes> keys;
            {
                std::lock_guard lock(m_);
                on = listening_;
                keys = vk_;
                guitar = pad_[7] != 0;
            }
            if (!on) {
                key_before.fill(false);
                pad_before = {};
                look = true;
                tell_range();
                Sleep(20);
                last = gap_since = qpc_seconds();
                worst = 0.0;
                continue;
            }
            LARGE_INTEGER due;
            due.QuadPart = -10000; // 1 ms
            if (timer && SetWaitableTimer(timer, &due, 0, nullptr, nullptr, FALSE))
                WaitForSingleObject(timer, 20);
            else
                Sleep(1);
            const double t = qpc_seconds();
            worst = std::max(worst, (t - last) * 1000.0);
            last = t;
            if (t - gap_since > 1.0) {
                worst_gap_ms_ = worst;
                worst = 0.0;
                gap_since = t;
            }
            if (each_ms)
                each_ms(t);
            const bool front = in_front();
            front_ = front;
            if (front && ((GetAsyncKeyState(VK_ESCAPE) | GetAsyncKeyState('P')) & 0x8000))
                menu_at_ = t;
            for (int i = 0; i < kLanes; ++i) {
                const bool d = front && keys[i] > 0 && (GetAsyncKeyState(keys[i]) & 0x8000) != 0;
                if (d != key_before[i])
                    report('k', i + 1, d, t);
                key_before[i] = d;
            }
            if (!get_state)
                continue;
            if (const unsigned r = round_; r != round) {
                round = r;
                tell_range();
            }
            if ((slots == 0 || look) && t >= next_scan) { // asking for absent pads is slow: every 2 s
                next_scan = t + 2.0;
                look = false;
                XINPUT_STATE s{};
                for (DWORD i = 0; i < 4; ++i)
                    if (get_state(i, &s) == ERROR_SUCCESS) {
                        slots |= 1u << i;
                        if (XINPUT_CAPABILITIES c{}; guitar && say && get_caps && told < 40 && get_caps(i, 0, &c) == ERROR_SUCCESS) {
                            ++told;
                            char line[160];
                            std::snprintf(line, sizeof(line), "guitar: controller %lu is of kind %d (6, 7 and 11 are guitars, 1 a normal one); right stick %d, %d", i + 1, c.SubType,
                                          s.Gamepad.sThumbRX, s.Gamepad.sThumbRY);
                            say(line);
                        }
                        pad_kind_ = "xinput";
                    }
            }
            if (slots != 0) {
                uint32_t b = 0;
                for (DWORD i = 0; i < 4; ++i) {
                    if (!(slots & (1u << i)))
                        continue;
                    XINPUT_STATE s{};
                    if (get_state(i, &s) != ERROR_SUCCESS) {
                        slots &= ~(1u << i);
                        continue;
                    }
                    const WORD w = s.Gamepad.wButtons;
                    if (w & XINPUT_GAMEPAD_DPAD_UP) b |= PAD_UP;
                    if (w & XINPUT_GAMEPAD_DPAD_DOWN) b |= PAD_DOWN;
                    if (w & XINPUT_GAMEPAD_DPAD_LEFT) b |= PAD_LEFT;
                    if (w & XINPUT_GAMEPAD_DPAD_RIGHT) b |= PAD_RIGHT;
                    if (w & XINPUT_GAMEPAD_A) b |= PAD_CROSS;
                    if (w & XINPUT_GAMEPAD_B) b |= PAD_CIRCLE;
                    if (w & XINPUT_GAMEPAD_X) b |= PAD_SQUARE;
                    if (w & XINPUT_GAMEPAD_Y) b |= PAD_TRIANGLE;
                    if (w & (XINPUT_GAMEPAD_START | XINPUT_GAMEPAD_BACK)) b |= PAD_MENU;
                    if (w & XINPUT_GAMEPAD_LEFT_SHOULDER) b |= PAD_L1;
                    if (w & XINPUT_GAMEPAD_RIGHT_SHOULDER) b |= PAD_R1;
                    if (s.Gamepad.bLeftTrigger > 60) b |= PAD_L2;
                    if (s.Gamepad.bRightTrigger > 60) b |= PAD_R2;
                    if (guitar) {
                        const bool was = tilt[i].up;
                        if (tilt[i].feed(s.Gamepad.sThumbRY, t))
                            b |= PAD_TILT;
                        if (tilt[i].up && !was && say && told < 40) {
                            ++told;
                            char line[120];
                            std::snprintf(line, sizeof(line), "guitar: controller %lu was tilted, from %d to %d", i + 1, tilt[i].rest, s.Gamepad.sThumbRY);
                            say(line);
                        }
                    }
                }
                if (slots == 0)
                    pad_kind_ = "none";
                report_pad('x', front ? b : 0u, pad_before, t);
            }
        }
        if (timer)
            CloseHandle(timer);
    }

    static HANDLE open_sony_pad(uint16_t& pid, size_t& report_len)
    {
        GUID guid;
        HidD_GetHidGuid(&guid);
        HDEVINFO set = SetupDiGetClassDevsW(&guid, nullptr, nullptr, DIGCF_PRESENT | DIGCF_DEVICEINTERFACE);
        if (set == INVALID_HANDLE_VALUE)
            return INVALID_HANDLE_VALUE;
        HANDLE found = INVALID_HANDLE_VALUE;
        SP_DEVICE_INTERFACE_DATA ifc{};
        ifc.cbSize = sizeof(ifc);
        for (DWORD i = 0; found == INVALID_HANDLE_VALUE &&
                          SetupDiEnumDeviceInterfaces(set, nullptr, &guid, i, &ifc); ++i) {
            DWORD need = 0;
            SetupDiGetDeviceInterfaceDetailW(set, &ifc, nullptr, 0, &need, nullptr);
            if (need == 0)
                continue;
            std::vector<uint8_t> mem(need);
            auto* detail = reinterpret_cast<SP_DEVICE_INTERFACE_DETAIL_DATA_W*>(mem.data());
            detail->cbSize = sizeof(SP_DEVICE_INTERFACE_DETAIL_DATA_W);
            if (!SetupDiGetDeviceInterfaceDetailW(set, &ifc, detail, need, nullptr, nullptr))
                continue;
            // Shared and read-only: the game and other mods keep using the pad.
            HANDLE h = CreateFileW(detail->DevicePath, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
                                   OPEN_EXISTING, FILE_FLAG_OVERLAPPED, nullptr);
            if (h == INVALID_HANDLE_VALUE)
                continue;
            HIDD_ATTRIBUTES a{};
            a.Size = sizeof(a);
            PHIDP_PREPARSED_DATA pre = nullptr;
            HIDP_CAPS caps{};
            const bool sony = HidD_GetAttributes(h, &a) && a.VendorID == 0x054C &&
                              (a.ProductID == 0x0CE6 || a.ProductID == 0x0DF2 || a.ProductID == 0x05C4 ||
                               a.ProductID == 0x09CC);
            if (sony && HidD_GetPreparsedData(h, &pre)) {
                HidP_GetCaps(pre, &caps);
                HidD_FreePreparsedData(pre);
            }
            // Usage 1/5 is the game pad itself, not its audio or touch parts.
            if (sony && caps.UsagePage == 1 && caps.Usage == 5 && caps.InputReportByteLength >= 10) {
                pid = a.ProductID;
                report_len = caps.InputReportByteLength;
                found = h;
            } else {
                CloseHandle(h);
            }
        }
        SetupDiDestroyDeviceInfoList(set);
        return found;
    }

    void hid_loop()
    {
        SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_HIGHEST);
        HANDLE got = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        while (!quit_) {
            bool on;
            {
                std::lock_guard lock(m_);
                on = listening_;
            }
            if (!on) {
                Sleep(50);
                continue;
            }
            uint16_t pid = 0;
            size_t len = 0;
            HANDLE h = open_sony_pad(pid, len);
            if (h == INVALID_HANDLE_VALUE) {
                for (int i = 0; i < 40 && !quit_; ++i)
                    Sleep(50);
                continue;
            }
            pad_kind_ = (pid == 0x05C4 || pid == 0x09CC) ? "dualshock4" : "dualsense";
            HidD_SetNumInputBuffers(h, 64);
            std::vector<uint8_t> buf(len);
            Pad before;
            bool lost = false;
            while (!quit_ && !lost) {
                {
                    std::lock_guard lock(m_);
                    if (!listening_)
                        break;
                }
                OVERLAPPED ov{};
                ov.hEvent = got;
                ResetEvent(got);
                DWORD n = 0;
                BOOL ok = ReadFile(h, buf.data(), static_cast<DWORD>(buf.size()), nullptr, &ov);
                if (!ok && GetLastError() != ERROR_IO_PENDING) {
                    lost = true;
                    break;
                }
                if (WaitForSingleObject(got, 200) != WAIT_OBJECT_0) {
                    CancelIoEx(h, &ov);
                    GetOverlappedResult(h, &ov, &n, TRUE); // the buffer is ours again only now
                    continue;
                }
                const double t = qpc_seconds();
                if (!GetOverlappedResult(h, &ov, &n, FALSE)) {
                    lost = true;
                    break;
                }
                uint32_t b = 0;
                if (n >= 10 && parse_sony_report(pid, buf.data(), n, b))
                    report_pad('h', in_front() ? b : 0u, before, t);
            }
            report_pad('h', 0, before, qpc_seconds());
            if (lost)
                pad_kind_ = "none";
            CloseHandle(h);
        }
        CloseHandle(got);
    }

    std::mutex m_;
    std::thread poll_, hid_;
    std::atomic<bool> quit_{false};
    std::atomic<bool> front_{false};
    std::atomic<double> worst_gap_ms_{0.0};
    std::atomic<const char*> pad_kind_{"none"};
    std::array<int, kLanes> vk_{};
    std::array<uint32_t, kLanes> pad_{};
    std::array<int, kLanes> down_{};
    std::vector<LaneEvent> events_;
    bool listening_ = false;
    std::atomic<unsigned> round_{0}; // how often listening began
    Pad test_pad_;
};

} // namespace festival
