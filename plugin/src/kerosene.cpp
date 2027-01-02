// The Kerosene side of scripts/lib/festival_kerosene.luau. All host calls are
// on the UI fiber except the actual spawns, which have to run in a job.
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <kerosene_addon.h>

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <cstdio>
#include <deque>
#include <map>
#include <string>

KEROSENE_ADDON_MANIFEST("openmic.festival", "Open Mic", "1.1.1", 4);

namespace {
const KeroseneApiV1* api;
void* ctx;
bool chinese;
bool openAfterMenu;
bool notesBlocked;
double elapsed;
double lastStatus;
double retryMarkers;
std::string mode;
std::string session;
bool markers;
std::map<int, KeroMarker> pins;

using Handle = std::array<uint64_t, 2>;
struct Request {
    int id;
    bool ped;
    uint64_t model;
    float x, y, z, heading;
};
std::deque<Request> pending;
struct Spawn {
    Handle handle{};
    double expires;
};
std::map<int, Spawn> outstanding;
bool scheduled;
int working;

const char* tr(const char* en, const char* zh) { return chinese ? zh : en; }

std::string field(const char* json, const char* key)
{
    char text[80]{};
    api->json_get(ctx, json, key, text, sizeof text);
    return text;
}

template<class T>
bool number(const char* json, const char* key, T& value)
{
    const auto s = field(json, key);
    const char* end = s.data() + s.size();
    auto result = std::from_chars(s.data(), end, value);
    return result.ec == std::errc{} && result.ptr == end && std::isfinite(value);
}

// Luau handles are the 16 original bytes, not a pair of JSON numbers.
std::string hex(const uint64_t* handle)
{
    const auto bytes = reinterpret_cast<const unsigned char*>(handle);
    std::string out;
    for (int i = 0; i < 16; ++i) {
        constexpr char digits[] = "0123456789abcdef";
        out += digits[bytes[i] >> 4];
        out += digits[bytes[i] & 15];
    }
    return out;
}

void send(const char* name, const std::string& json)
{
    if (api->emit_event(ctx, name, json.c_str()) != KEROSENE_OK)
        api->log(ctx, KEROSENE_LOG_WARNING, name);
}

void control(const char* command)
{
    send("openmic.control", std::string("{\"cmd\":\"") + command + "\"}");
}

void clearPins()
{
    for (auto [id, pin] : pins)
        api->marker_remove(ctx, pin);
    pins.clear();
}

void resetStage()
{
    pending.clear();
    working = 0;
    for (auto& [id, spawn] : outstanding)
        api->delete_spawned(ctx, spawn.handle.data());
    outstanding.clear();
    clearPins();
}

void reply(int id, const std::string& handle)
{
    send("openmic.result", "{\"session\":\"" + session + "\",\"id\":" + std::to_string(id) +
                           ",\"handle\":\"" + handle + "\"}");
}

void spawnNext(void*)
{
    if (pending.empty()) {
        scheduled = false;
        return;
    }
    const Request r = pending.front();
    pending.pop_front();
    working = r.id;
    Handle h{};
    const auto create = r.ped ? api->spawn_ped : api->spawn_object;
    const int status = create(ctx, r.model, r.x, r.y, r.z, r.heading, h.data());
    // The script may have cancelled while the worker was waiting for the model.
    if (!working) {
        if (status == KEROSENE_OK) api->delete_spawned(ctx, h.data());
    } else if (status == KEROSENE_OK) {
        outstanding.emplace(r.id, Spawn{h, elapsed + 5});
        reply(r.id, hex(h.data()));
    } else {
        reply(r.id, "");
    }
    working = 0;
    scheduled = false;
}

void snapshot()
{
    uint64_t peds[200][2]{};
    uint32_t count = 0;
    if (api->world_list(ctx, KEROSENE_ENTITY_PED, nullptr, peds, 200, &count) != KEROSENE_OK) return;
    std::string list = "[";
    for (uint32_t i = 0; i < std::min(count, 200u); ++i) {
        if (i) list += ',';
        list += "\"" + hex(peds[i]) + "\"";
    }
    send("openmic.peds", list + "]");
}

void onRequest(void*, const KeroEventV1* event)
{
    if (!event || !event->data) return;
    const char* json = static_cast<const KeroNamedEventV1*>(event->data)->json;
    if (!json) return;
    const auto cmd = field(json, "cmd");
    const auto source = field(json, "session");
    if (source.empty() || source.find_first_not_of("0123456789") != std::string::npos) return;
    if (cmd == "status") {
        if (source != session) {
            resetStage();
            session = source;
            retryMarkers = 0;
        }
        unsigned stages = 0;
        if (markers && elapsed >= retryMarkers && number(json, "stages", stages) && pins.size() < stages) {
            control("markers");
            retryMarkers = elapsed + 5;
        }
        mode = field(json, "mode");
        lastStatus = elapsed;
        if (notesBlocked) control("notesOff");
        send("openmic.control", chinese ? R"({"cmd":"alive","lang":"zh"})" : R"({"cmd":"alive","lang":"en"})");
        return;
    }
    if (source != session) return;
    if (cmd == "snapshot") return snapshot();

    Request r{};
    if (!number(json, "id", r.id) || r.id <= 0) return;
    if (cmd == "release") {
        if (working == r.id) working = 0;
        std::erase_if(pending, [&](const Request& q) { return q.id == r.id; });
        auto it = outstanding.find(r.id);
        if (it != outstanding.end()) {
            // Acknowledged handles now belong to the script's usual cleanup.
            if (field(json, "accepted") != "true") api->delete_spawned(ctx, it->second.handle.data());
            outstanding.erase(it);
        }
        return;
    }
    if (!number(json, "x", r.x) || !number(json, "y", r.y) || !number(json, "z", r.z)) return;
    if (cmd == "marker") {
        KeroMarker pin{};
        if (markers && !pins.contains(r.id) && api->marker_add(ctx, r.x, r.y, r.z, KEROSENE_MARKER_KIND_ICON, &pin) == KEROSENE_OK) {
            pins.emplace(r.id, pin);
            api->marker_look(ctx, pin, KEROSENE_MARKER_ICON_ATTENTION, KEROSENE_MARKER_COLOR_PURPLE, 1);
        }
        return;
    }
    if (cmd != "object" && cmd != "ped") return;
    if (r.id == working || outstanding.contains(r.id) || std::ranges::find(pending, r.id, &Request::id) != pending.end()) return;
    const auto key = field(json, "model");
    const char* end = key.data() + key.size();
    if (!key.starts_with("0x") || key.size() > 18 || !number(json, "heading", r.heading) || pending.size() >= 128)
        return reply(r.id, "");
    const auto parsed = std::from_chars(key.data() + 2, end, r.model, 16);
    if (parsed.ec != std::errc{} || parsed.ptr != end || !r.model) return reply(r.id, "");
    r.ped = cmd == "ped";
    pending.push_back(r);
}

void tick(void*, double dt)
{
    elapsed += dt;
    if (elapsed - lastStatus > 4 && !session.empty()) {
        resetStage();
        session.clear();
        mode.clear();
        openAfterMenu = false;
    }
    const auto state = api->get_state(ctx);
    const bool blocked = (state & (KEROSENE_STATE_MENU_OPEN | KEROSENE_STATE_CLEAN_MODE | KEROSENE_STATE_HIDDEN_FROM_CAPTURE)) != 0;
    if (blocked != notesBlocked) {
        notesBlocked = blocked;
        control(blocked ? "notesOff" : "notesOn");
    }
    if (openAfterMenu && !(state & KEROSENE_STATE_MENU_OPEN)) {
        openAfterMenu = false;
        control("open");
    }
    if (!scheduled && !pending.empty())
        scheduled = api->post_job(ctx, "Open Mic", spawnNext, nullptr) == KEROSENE_OK;
    std::erase_if(outstanding, [](const auto& pair) {
        if (pair.second.expires > elapsed) return false;
        api->delete_spawned(ctx, pair.second.handle.data());
        return true;
    });
}

void status(void*, char* out, uint32_t size)
{
    const char* text = mode.c_str();
    if (mode.empty()) text = tr("Waiting for ViceLuau", "等待脚本启动");
    else if (mode == "off") text = tr("Ready", "就绪");
    else if (mode == "songs") text = tr("Song selection", "选曲中");
    else if (mode == "song") text = tr("Playing", "演出中");
    else if (mode == "loading") text = tr("Loading", "加载中");
    else if (mode == "controls") text = tr("Settings", "设置");
    else if (mode == "paused" || mode == "break") text = tr("Paused", "已暂停");
    else if (mode == "bow") text = tr("Encore", "谢幕");
    else if (mode == "results") text = tr("Results", "成绩");
    if (openAfterMenu) text = tr("Close Kerosene", "请关闭扩展菜单");
    std::snprintf(out, size, "%s", text);
}

void open(void*)
{
    if (mode.empty()) return api->notify(ctx, tr("Waiting for festival.luau", "正在等待 festival.luau"));
    if (mode != "off" && mode != "results") return;
    openAfterMenu = true;
    api->notify(ctx, tr("Close Kerosene to choose a song.", "关闭 Kerosene 菜单后开始选曲。"));
}

void stop(void*)
{
    openAfterMenu = false;
    control("stop");
}

void showMarkers(void*, int32_t on)
{
    markers = on != 0;
    if (!markers) clearPins();
    control(markers ? "markers" : "hide");
}
} // namespace

extern "C" KEROSENE_EXPORT int32_t kerosene_addon_info(KeroseneAddonInfoV1* out)
{
    if (!out || out->size < sizeof(*out)) return KEROSENE_BAD_ARG;
    const auto& m = kerosene_addon_manifest;
    out->abi_major = m.abi_major;
    out->abi_minor = m.abi_minor;
    out->flags = 0;
    std::snprintf(out->id, sizeof out->id, "%s", m.id);
    std::snprintf(out->name, sizeof out->name, "%s", m.name);
    std::snprintf(out->version, sizeof out->version, "%s", m.version);
    return KEROSENE_OK;
}

extern "C" KEROSENE_EXPORT int32_t kerosene_addon_init(const KeroseneApiV1* host)
{
    if (!host || host->abi_major != 1 || host->abi_minor < 4 || !KEROSENE_API_HAS(host, world_list) ||
        !host->world_list || !host->spawn_ped || !host->spawn_object || !host->delete_spawned || !host->post_job ||
        !host->emit_event || !host->subscribe_named || !host->subscribe || !host->json_get || !host->register_tick ||
        !host->marker_add || !host->marker_look || !host->marker_remove || !host->get_state || !host->log ||
        !host->notify || !host->menu_create || !host->add_info || !host->add_action || !host->add_toggle)
        return KEROSENE_UNSUPPORTED_ABI;
    api = host;
    ctx = api->context;
    chinese = PRIMARYLANGID(GetUserDefaultUILanguage()) == LANG_CHINESE;
    markers = true;
    elapsed = lastStatus = 0;
    notesBlocked = openAfterMenu = scheduled = false;
    auto page = api->menu_create(ctx, "Open Mic");
    if (!page || !api->add_info(ctx, page, tr("Status", "状态"), "ViceLuau / festival.luau", status, nullptr) ||
        !api->add_action(ctx, page, tr("Choose a song", "打开选曲"), tr("On foot in free roam, near a stage or on level ground.",
            "自由探索时步行到舞台附近或平地，关闭菜单后选曲。"), open, nullptr) ||
        !api->add_action(ctx, page, tr("Leave", "结束演出"), tr("Close the song page or end the show.", "关闭选曲页或结束当前演出。"), stop, nullptr) ||
        !api->add_toggle(ctx, page, tr("Show stages", "显示舞台"), tr("Purple markers on the map.", "在地图上显示紫色舞台标记。"), 1, showMarkers, nullptr) ||
        !api->subscribe_named(ctx, "openmic.request", onRequest, nullptr) ||
        !api->subscribe(ctx, KEROSENE_EVENT_EFFECTS_OFF, [](void*, const KeroEventV1*) { stop(nullptr); }, nullptr) ||
        api->register_tick(ctx, tick, nullptr) != KEROSENE_OK) return KEROSENE_ERROR;
    return KEROSENE_OK;
}

extern "C" KEROSENE_EXPORT void kerosene_addon_shutdown()
{
    if (!api) return;
    stop(nullptr);
    resetStage();
    session.clear();
    mode.clear();
    api = nullptr;
    ctx = nullptr;
}
