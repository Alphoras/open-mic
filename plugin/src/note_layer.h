// Only the moving parts of the Kerosene highway. A script tick publishes the
// visible chart plus a short lead. The compositor samples the audio clock itself.
#pragma once

#include "audio_engine.h"
#include <d2d1.h>
#include <dwmapi.h>
#include <condition_variable>
#include <optional>
#include <sstream>

#pragma comment(lib, "d2d1.lib")
#pragma comment(lib, "dwmapi.lib")
#pragma comment(lib, "gdi32.lib")

namespace festival {

struct Highway {
    struct Lane {
        D2D1_COLOR_F colour{};
        double burst = -9;
        bool holding = false;
    };
    struct Note {
        double start, length;
        int lane, index, flags;
        enum { hit = 1, miss = 2, dropped = 4, held = 8, glow = 16 };
    };

    double stamp = 0, first = 0, beat = 0, ahead = 0, offset = 0, wait = 0;
    bool active = false;
    std::array<Lane, 4> lanes;
    std::vector<Note> notes;

    // Flat payload from festival_kerosene.luau. An incomplete snapshot must
    // never replace the script's drawing.
    bool decode(const std::string& data)
    {
        std::istringstream input(data);
        input.imbue(std::locale::classic());
        if (!(input >> first >> beat >> ahead >> offset >> wait) || std::abs(first) > 86400 ||
            beat < 0.04 || beat > 60 || ahead < 0.1 || ahead > 12 || std::abs(offset) > 5 || wait < 0 || wait > 1)
            return false;
        for (auto& lane : lanes) {
            auto& c = lane.colour;
            c.a = 1;
            if (!(input >> c.r >> c.g >> c.b >> lane.burst >> lane.holding))
                return false;
        }
        size_t count = 0;
        if (!(input >> count) || count > 512)
            return false;
        notes.resize(count);
        for (auto& n : notes) {
            if (!(input >> n.start >> n.length >> n.lane >> n.index >> n.flags) ||
                n.lane < 1 || n.lane > 4 || std::abs(n.start) > 86400 || n.length < 0 || n.length > 86400)
                return false;
            --n.lane;
        }
        return true;
    }

    // Same projection and strike dwell as draw_highway. Use subpixel edges
    // through the entire path, including the tapered tails.
    bool draw(ID2D1Factory* factory, ID2D1RenderTarget* target, ID2D1SolidColorBrush* brush,
              float cx, float h, double position, double t) const
    {
        const double now = position + offset;
        const float laneWidth = h * 0.145f;
        const auto scale = [](double d) { return static_cast<float>(1 / (1 + d * 3.2)); };
        const auto y = [h](float s) { return h * (0.88f - 0.38f * (1 - s) * (4.2f / 3.2f)); };
        const auto x = [cx, laneWidth](int lane, float s) { return cx + (lane - 1.5f) * laneWidth * s; };
        const auto tint = [brush](D2D1_COLOR_F c, float alpha) {
            c.a = alpha;
            brush->SetColor(c);
        };
        const auto pill = [&](float px, float py, float w, float height, float radius, D2D1_COLOR_F c, float alpha) {
            tint(c, alpha);
            target->FillRoundedRectangle(D2D1::RoundedRect(
                D2D1::RectF(px - w / 2, py, px + w / 2, py + height), radius, radius), brush);
        };
        const auto white = D2D1::ColorF(1.f, 1.f, 1.f);
        const int start = static_cast<int>(std::ceil((now - first) / beat));
        for (int i = start; i <= start + std::ceil(ahead / beat); ++i) {
            const double d = (first + i * beat - now) / ahead;
            if (d < 0 || d > 1) continue;
            const float s = scale(d), half = laneWidth * 2 * s;
            const bool bar = i % 4 == 0;
            tint(white, (bar ? 0.42f : 0.16f) * (1 - static_cast<float>(d) * 0.7f));
            target->DrawLine({cx - half, y(s)}, {cx + half, y(s)}, brush, bar ? 3.f : 1.5f);
        }
        for (auto it = notes.rbegin(); it != notes.rend(); ++it) {
            const Note& n = *it;
            double d = (n.start - now) / ahead;
            if (d > 1) continue;
            auto c = lanes[n.lane].colour;
            if (n.length > 0 && n.start + n.length > now) {
                const float a = scale(std::max(0.0, d)), b = scale(std::min(1.0, d + n.length / ahead));
                const bool on = (n.flags & Note::held) != 0;
                const float width = laneWidth * (on ? 0.21f : 0.15f);
                const float nearX = x(n.lane, a), farX = x(n.lane, b);
                ComPtr<ID2D1PathGeometry> path;
                ComPtr<ID2D1GeometrySink> sink;
                if (FAILED(factory->CreatePathGeometry(&path)) || FAILED(path->Open(&sink))) return false;
                sink->BeginFigure({nearX - width * a, y(a)}, D2D1_FIGURE_BEGIN_FILLED);
                sink->AddLine({farX - width * b, y(b)});
                sink->AddLine({farX + width * b, y(b)});
                sink->AddLine({nearX + width * a, y(a)});
                sink->EndFigure(D2D1_FIGURE_END_CLOSED);
                if (FAILED(sink->Close())) return false;
                tint(c, n.flags & (Note::miss | Note::dropped) ? 0.18f : on ? 0.95f : 0.6f);
                target->FillGeometry(path.Get(), brush);
            }
            if (d < 0) d = std::min(0.0, d + wait / ahead);
            if ((n.flags & Note::hit) || d <= -0.08) continue;
            const float s = scale(d), px = x(n.lane, s), py = y(s);
            const float w = laneWidth * 0.80f * s, height = h * 0.034f * s;
            const float fade = static_cast<float>(std::min(1.0, (1 - d) * 6)) * (n.flags & Note::miss ? 0.3f : 1.f);
            if (n.flags & Note::glow) {
                const float glow = 0.5f + 0.3f * static_cast<float>(std::sin(t * 9 + n.index));
                pill(px, py - height * 0.72f, w * 1.12f, height * 1.44f, height * 0.72f, c, fade * glow);
                c = D2D1::ColorF(0.92f, 0.96f, 1.f);
            }
            const auto dark = D2D1::ColorF(c.r * 0.4f, c.g * 0.4f, c.b * 0.4f);
            pill(px, py - height * 0.28f, w, height, height / 2, dark, fade);
            pill(px, py - height / 2, w, height * 0.86f, height * 0.43f, c, fade);
            pill(px, py - height * 0.36f, w * 0.72f, height * 0.20f, height * 0.1f, white, fade * 0.65f);
        }
        for (int i = 0; i < 4; ++i) {
            const auto& lane = lanes[i];
            const float age = std::max(0.f, static_cast<float>((t - lane.burst) / 0.28));
            const float px = x(i, 1), py = y(1);
            if (age < 1) {
                const float r = laneWidth * (0.35f + 0.55f * age), r2 = laneWidth * 0.32f * (1 - age);
                pill(px, py - r * 0.55f, 2 * r, r * 1.1f, r * 0.55f, lane.colour, 0.45f * (1 - age));
                pill(px, py - r2 * 0.7f, 2 * r2, r2 * 1.4f, r2 * 0.7f, white, 0.8f * (1 - age));
            } else if (lane.holding) {
                const float r = laneWidth * (0.42f + 0.05f * static_cast<float>(std::sin(t * 24)));
                pill(px, py - r / 2, r * 2, r, r / 2, lane.colour, 0.35f);
            }
        }
        return true;
    }
};

// A small, unowned, click-through window. Never attach the render thread's
// input queue to the game's. Only this thread owns HWND, GDI and D2D objects.
class NoteSurface {
    HWND window_ = nullptr;
    HDC dc_ = nullptr;
    HBITMAP bitmap_ = nullptr;
    SIZE size_{};
    ComPtr<ID2D1Factory> factory_;
    ComPtr<ID2D1DCRenderTarget> target_;
    ComPtr<ID2D1SolidColorBrush> brush_;

    bool resize(SIZE size)
    {
        if (!window_) {
            constexpr DWORD style = WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW;
            window_ = CreateWindowExW(style, L"STATIC", L"", WS_POPUP, 0, 0, 0, 0, nullptr, nullptr, nullptr, nullptr);
            if (!window_) return false;
            dc_ = CreateCompatibleDC(nullptr);
            const auto properties = D2D1::RenderTargetProperties(D2D1_RENDER_TARGET_TYPE_SOFTWARE,
                D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED), 96, 96);
            if (!dc_ || FAILED(D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, factory_.GetAddressOf())) ||
                FAILED(factory_->CreateDCRenderTarget(&properties, &target_)) ||
                FAILED(target_->CreateSolidColorBrush(D2D1::ColorF(0.f, 0.f, 0.f), &brush_))) return false;
        }
        if (size.cx == size_.cx && size.cy == size_.cy) return true;
        BITMAPINFO info{};
        info.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
        info.bmiHeader.biWidth = size.cx;
        info.bmiHeader.biHeight = -size.cy;
        info.bmiHeader.biPlanes = 1;
        info.bmiHeader.biBitCount = 32;
        void* pixels = nullptr;
        auto next = CreateDIBSection(dc_, &info, DIB_RGB_COLORS, &pixels, nullptr, 0);
        if (!next) return false;
        if (!SelectObject(dc_, next)) {
            DeleteObject(next);
            return false;
        }
        if (bitmap_) DeleteObject(bitmap_);
        bitmap_ = next;
        size_ = size;
        const RECT bounds{0, 0, size.cx, size.cy};
        return SUCCEEDED(target_->BindDC(dc_, &bounds));
    }

public:
    ~NoteSurface()
    {
        if (window_) DestroyWindow(window_);
        brush_.Reset();
        target_.Reset();
        if (dc_) DeleteDC(dc_);
        if (bitmap_) DeleteObject(bitmap_);
    }

    static HWND foreground()
    {
        HWND game = GetForegroundWindow();
        DWORD pid = 0;
        wchar_t name[64]{};
        if (!game || !GetWindowThreadProcessId(game, &pid) || pid != GetCurrentProcessId() ||
            !GetClassNameW(game, name, 64) || wcscmp(name, L"sgaWindowClass") || IsIconic(game) || !IsWindowVisible(game))
            return nullptr;
        return game;
    }

    bool paint(HWND game, const Highway& frame, double position, double t)
    {
        RECT client{};
        POINT origin{};
        if (!GetClientRect(game, &client) || !ClientToScreen(game, &origin) ||
            client.right < 320 || client.bottom < 240 || client.bottom > 8192) return false;
        const LONG width = std::min(client.right, client.bottom * 4 / 5);
        const LONG top = client.bottom * 48 / 100;
        if (!resize({width, client.bottom - top})) return false;
        origin.x += (client.right - width) / 2;
        origin.y += top;
        target_->BeginDraw();
        target_->Clear(D2D1::ColorF(0.f, 0.f, 0.f, 0.f));
        target_->SetTransform(D2D1::Matrix3x2F::Translation(0.f, -static_cast<float>(top)));
        const bool ok = frame.draw(factory_.Get(), target_.Get(), brush_.Get(),
                                   width * 0.5f, static_cast<float>(client.bottom), position, t);
        if (FAILED(target_->EndDraw()) || !ok) return false;

        // First submit while hidden. Lua relinquishes its notes only after a
        // successful probe and acknowledges that handoff in the next snapshot.
        POINT source{};
        BLENDFUNCTION blend{AC_SRC_OVER, 0, 255, AC_SRC_ALPHA};
        if (!UpdateLayeredWindow(window_, nullptr, &origin, &size_, dc_, &source, 0, &blend, ULW_ALPHA))
            return false;
        if (frame.active && !IsWindowVisible(window_))
            return SetWindowPos(window_, HWND_TOPMOST, 0, 0, 0, 0,
                                SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_SHOWWINDOW) != FALSE;
        if (!frame.active && IsWindowVisible(window_)) ShowWindow(window_, SW_HIDE);
        return true;
    }
};

class NoteLayer {
    using Clock = bool (*)(double, double&);
    std::mutex mutex_;
    std::condition_variable wake_;
    std::shared_ptr<const Highway> latest_;
    std::thread worker_;
    bool done_ = false;
    double painted_ = 0;
    double longest_ = 0;
    int hz_ = 0;

    void run(Clock songTime)
    {
        SetThreadDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
        std::optional<NoteSurface> surface;
        double start = 0;
        int count = 0;
        for (;;) {
            MSG msg{};
            while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) DispatchMessageW(&msg);
            std::unique_lock lock(mutex_);
            if (!latest_) {
                lock.unlock();
                surface.reset();
                count = 0;
                lock.lock();
                wake_.wait(lock, [&] { return done_ || latest_; });
            }
            if (done_) return;
            auto frame = latest_;
            lock.unlock();

            const double t = qpc_seconds();
            double pos = 0;
            const HWND game = NoteSurface::foreground();
            bool ok = game && t - frame->stamp < 0.60 && songTime(t, pos);
            if (ok) {
                if (!surface) surface.emplace();
                ok = surface->paint(game, *frame, pos, t);
            }
            lock.lock();
            if (!ok) {
                if (latest_ == frame) latest_.reset();
                painted_ = 0;
                hz_ = count = 0;
                lock.unlock();
                surface.reset();
                continue;
            }
            const double sent = qpc_seconds();
            if (latest_ == frame) {
                if (painted_ > 0) longest_ = std::max(longest_, sent - painted_);
                painted_ = sent;
            }
            if (count == 0) start = sent;
            if (sent - start >= 1) {
                hz_ = static_cast<int>(std::lround(count / (sent - start)));
                start = sent;
                count = 0;
            }
            ++count;
            lock.unlock();
            // The desktop compositor, not the scripting thread, sets the pace.
            if (FAILED(DwmFlush()) || qpc_seconds() - t < 0.002) Sleep(4);
        }
    }

public:
    void publish(const std::string& data, bool active, Clock songTime)
    {
        auto frame = std::make_shared<Highway>();
        if (!frame->decode(data)) return clear();
        frame->stamp = qpc_seconds();
        frame->active = active;
        std::lock_guard lock(mutex_);
        if (!worker_.joinable()) {
            done_ = false;
            worker_ = std::thread(&NoteLayer::run, this, songTime);
        }
        latest_ = std::move(frame);
        wake_.notify_one();
    }

    std::string status(double t)
    {
        std::lock_guard lock(mutex_);
        const bool ready = painted_ > 0 && t - painted_ < 0.20;
        const auto gap = std::lround(longest_ * 1000);
        longest_ = 0;
        return std::string("\"smooth\":") + (ready ? "true" : "false") +
               ",\"noteHz\":" + std::to_string(ready ? hz_ : 0) +
               ",\"noteGap\":" + std::to_string(gap) + ",";
    }

    void clear()
    {
        std::lock_guard lock(mutex_);
        latest_.reset();
        painted_ = longest_ = 0;
        hz_ = 0;
    }

    void shutdown()
    {
        clear();
        {
            std::lock_guard lock(mutex_);
            done_ = true;
            wake_.notify_one();
        }
        if (worker_.joinable()) worker_.join();
    }
};
} // namespace festival
