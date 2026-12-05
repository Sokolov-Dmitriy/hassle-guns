#include <algorithm>
#include <atomic>
#include <cstring>
#include <deque>
#include <filesystem>
#include <fstream>
#include <functional>
#include <map>
#include <mutex>
#include <string>
#include <string_view>
#include <unordered_set>
#include <vector>

#include "guns_logic.h"
#include "rh_workshop_sdk.h"

namespace fs = std::filesystem;

namespace {

struct TaskCtx {
    std::function<void()> fn;
};

struct HttpCtx {
    std::function<void(uint32_t error, uint32_t status, std::string body)> fn;
};

struct SlotApplyReq {
    uint32_t sdkSlot = WS_CROSSHAIR_DEFAULT;
    std::string weaponId;
    std::string itemId;
    std::string relFile;
    std::string slotName;
};

struct SkinApplyReq {
    std::string weaponName;
    std::string skinId;
    std::string relFile;
};

enum class AtlasSendState {
    NotQueued = 0,
    Queued = 1,
    Sent = 2,
};

struct QueuedAtlasChunk {
    char kind = 0; // 'c', 's', 'k'
    bool isLast = false;
    std::string script;
};

struct PluginState {
    fs::path dataDir;
    bool settingsPageRegistered = false;
    bool settingsOpen = false;

    std::string mode = "xhair";
    std::string chType = "regular";
    bool enabled = true;
    bool skinsEnabled = true;
    int sizePx = wsguns::kDefaultSizePx;
    std::string bg = "dark";
    std::string filter = "all";
    std::string skinFilter = "all";
    int page = 0;
    std::string pickerKind;
    std::string pickerId;
    std::string statusText = "Готово";

    std::string slotSniper;
    std::map<std::string, std::string> slotWeapons;
    std::map<std::string, std::string> skinMap;
    std::vector<std::string> favorites;
    std::vector<std::string> favSniper;
    std::vector<std::string> favSkins;

    wsguns::GunsCatalog catalog;
    bool catalogLoaded = false;
    std::string chAtlasB64;
    std::string snAtlasB64;
    std::string skAtlasB64;
    bool fetchingCatalog = false;

    bool catSentToJs = false;
    AtlasSendState chSendState = AtlasSendState::NotQueued;
    AtlasSendState snSendState = AtlasSendState::NotQueued;
    AtlasSendState skSendState = AtlasSendState::NotQueued;
    bool atlasTimerRunning = false;
    std::deque<QueuedAtlasChunk> pendingAtlasScripts;
    std::unordered_set<std::string> inFlightItems;
};

std::atomic<const WsHostV1*> g_host{nullptr};
std::atomic<bool> g_shuttingDown{false};

std::mutex g_mu;
PluginState g_st;

WsHandle g_evUiReady = WS_INVALID_HANDLE;
WsHandle g_evWinOpen = WS_INVALID_HANDLE;
WsHandle g_evPageHidden = WS_INVALID_HANDLE;
WsHandle g_atlasTimer = WS_INVALID_HANDLE;

const WsHostV1* ActiveHost()
{
    if (g_shuttingDown.load(std::memory_order_acquire)) return nullptr;
    return g_host.load(std::memory_order_acquire);
}

void OnTaskRun(void* user_data)
{
    auto* ctx = static_cast<TaskCtx*>(user_data);
    if (!ctx) return;
    auto fn = std::move(ctx->fn);
    delete ctx;
    if (!g_shuttingDown.load(std::memory_order_acquire) && fn) {
        fn();
    }
}

void OnHttpDone(const WsHttpResponse* resp, void* user_data)
{
    auto* ctx = static_cast<HttpCtx*>(user_data);
    if (!ctx) return;
    auto fn = std::move(ctx->fn);
    delete ctx;
    if (g_shuttingDown.load(std::memory_order_acquire) || !fn || !resp) return;
    std::string body;
    if (resp->body && resp->body_len > 0u) {
        body.assign(static_cast<const char*>(resp->body), resp->body_len);
    }
    fn(resp->error, resp->status, std::move(body));
}

bool PostTask(const WsHostV1* host, std::function<void()> fn)
{
    if (!host || !WS_HOST_HAS(host, task_post)) return false;
    auto* ctx = new TaskCtx{std::move(fn)};
    if (host->task_post(host, OnTaskRun, ctx) != WS_OK) {
        delete ctx;
        return false;
    }
    return true;
}

bool StartHttpGet(const WsHostV1* host,
                  const std::string& url,
                  std::function<void(uint32_t error, uint32_t status, std::string body)> fn)
{
    if (!host || !WS_HOST_HAS(host, http_request) || url.empty()) return false;
    auto* ctx = new HttpCtx{std::move(fn)};
    WsHttpRequest req{};
    req.struct_size = sizeof(WsHttpRequest);
    req.timeout_ms = 15000u;
    req.method = "GET";
    req.url = url.c_str();
    if (host->http_request(host, &req, OnHttpDone, ctx) != WS_OK) {
        delete ctx;
        return false;
    }
    return true;
}

bool ReadFileBytes(const fs::path& path, std::string& out)
{
    std::error_code ec;
    if (!fs::is_regular_file(path, ec)) return false;
    std::ifstream f(path, std::ios::binary | std::ios::ate);
    if (!f) return false;
    const auto sz = f.tellg();
    if (sz <= 0) return false;
    out.resize(static_cast<size_t>(sz));
    f.seekg(0, std::ios::beg);
    return static_cast<bool>(f.read(out.data(), static_cast<std::streamsize>(out.size())));
}

bool WriteFileBytes(const fs::path& path, std::string_view data)
{
    std::error_code ec;
    if (path.has_parent_path()) {
        fs::create_directories(path.parent_path(), ec);
    }
    const fs::path tmp = path.string() + ".tmp";
    {
        std::ofstream f(tmp, std::ios::binary | std::ios::trunc);
        if (!f) return false;
        if (!data.empty()) {
            f.write(data.data(), static_cast<std::streamsize>(data.size()));
        }
        f.flush();
        if (!f) return false;
    }
    fs::rename(tmp, path, ec);
    if (ec) {
        fs::remove(path, ec);
        ec.clear();
        fs::rename(tmp, path, ec);
    }
    return !ec;
}

std::string ReadPrefStr(const WsHostV1* host, const char* key)
{
    if (!host || !WS_HOST_HAS(host, prefs_get_str) || !key) return {};
    char buf[256]{};
    size_t len = 0u;
    const uint32_t rc = host->prefs_get_str(host, key, buf, sizeof(buf), &len);
    if (rc == WS_OK && len > 0u) return std::string(buf, len);
    if (rc == WS_ERR_BUFFER && len > 0u && len <= 8192u) {
        std::string out(len, '\0');
        size_t got = 0u;
        if (host->prefs_get_str(host, key, out.data(), out.size() + 1u, &got) == WS_OK) {
            out.resize(got);
            return out;
        }
    }
    return {};
}

void SavePrefStr(const WsHostV1* host, const char* key, const std::string& val)
{
    if (!host || !WS_HOST_HAS(host, prefs_set_str) || !key) return;
    host->prefs_set_str(host, key, val.empty() ? nullptr : val.c_str());
}

void SavePrefNum(const WsHostV1* host, const char* key, double val)
{
    if (!host || !WS_HOST_HAS(host, prefs_set_num) || !key) return;
    host->prefs_set_num(host, key, val);
}

fs::path CachePathForRel(const fs::path& dataDir, std::string_view rel)
{
    if (dataDir.empty() || !wsguns::IsSafeAssetRelPath(rel)) return {};
    return dataDir / "cache" / fs::path(std::string(rel));
}

wsguns::UiStateSnapshot MakeSnapshotLocked()
{
    wsguns::UiStateSnapshot snap;
    snap.mode = g_st.mode;
    snap.chType = g_st.chType;
    snap.enabled = g_st.enabled;
    snap.skinsEnabled = g_st.skinsEnabled;
    snap.sizePx = g_st.sizePx;
    snap.bg = g_st.bg;
    snap.filter = g_st.filter;
    snap.skinFilter = g_st.skinFilter;
    snap.page = g_st.page;
    snap.pickerKind = g_st.pickerKind;
    snap.pickerId = g_st.pickerId;
    snap.statusText = g_st.statusText;
    snap.slotSniper = g_st.slotSniper;
    snap.slotWeapons = g_st.slotWeapons;
    snap.skinMap = g_st.skinMap;
    snap.favorites = g_st.favorites;
    snap.favSniper = g_st.favSniper;
    snap.favSkins = g_st.favSkins;
    snap.catalogLoaded = g_st.catalogLoaded;
    snap.atlasCrosshairsReady = !g_st.chAtlasB64.empty();
    snap.atlasSniperReady = !g_st.snAtlasB64.empty();
    snap.atlasSkinsReady = !g_st.skAtlasB64.empty();
    snap.busy = g_st.fetchingCatalog || !g_st.inFlightItems.empty();
    return snap;
}

void PushUiState(const WsHostV1* host)
{
    if (!host || !WS_HOST_HAS(host, ui_page_eval)) return;
    std::string script;
    std::string catScript;
    {
        std::lock_guard<std::mutex> lk(g_mu);
        if (!g_st.settingsPageRegistered || !g_st.settingsOpen) return;
        if (g_st.catalogLoaded && !g_st.catSentToJs) {
            catScript = wsguns::BuildCatalogScript(g_st.catalog);
            g_st.catSentToJs = true;
        }
        script = wsguns::BuildStateScript(MakeSnapshotLocked());
    }
    if (!catScript.empty()) {
        host->ui_page_eval(host, wsguns::kSettingsPageId, catScript.c_str());
    }
    host->ui_page_eval(host, wsguns::kSettingsPageId, script.c_str());
}

void StopAtlasTimer(const WsHostV1* host)
{
    WsHandle h = WS_INVALID_HANDLE;
    {
        std::lock_guard<std::mutex> lk(g_mu);
        h = g_atlasTimer;
        g_atlasTimer = WS_INVALID_HANDLE;
        g_st.atlasTimerRunning = false;
    }
    if (h != WS_INVALID_HANDLE && host && WS_HOST_HAS(host, unsubscribe)) {
        host->unsubscribe(host, h);
    }
}

void ResetQueuedAtlasStatesLocked()
{
    g_st.pendingAtlasScripts.clear();
    if (g_st.chSendState == AtlasSendState::Queued) {
        g_st.chSendState = AtlasSendState::NotQueued;
    }
    if (g_st.snSendState == AtlasSendState::Queued) {
        g_st.snSendState = AtlasSendState::NotQueued;
    }
    if (g_st.skSendState == AtlasSendState::Queued) {
        g_st.skSendState = AtlasSendState::NotQueued;
    }
}

void FlushAtlasQueue(const WsHostV1* host);

void OnAtlasTimerTick(void* /*user_data*/)
{
    const WsHostV1* host = ActiveHost();
    if (!host) return;
    FlushAtlasQueue(host);
}

void FlushAtlasQueue(const WsHostV1* host)
{
    if (!host || !WS_HOST_HAS(host, ui_page_eval)) return;

    std::deque<QueuedAtlasChunk> batch;
    {
        std::lock_guard<std::mutex> lk(g_mu);
        if (!g_st.settingsOpen || g_st.pendingAtlasScripts.empty()) {
            if (!g_st.settingsOpen) ResetQueuedAtlasStatesLocked();
        } else {
            batch.swap(g_st.pendingAtlasScripts);
        }
    }

    if (batch.empty()) {
        StopAtlasTimer(host);
        return;
    }

    bool sentChDone = false;
    bool sentSnDone = false;
    bool sentSkDone = false;
    bool needRetryTimer = false;

    while (!batch.empty()) {
        QueuedAtlasChunk chunk = std::move(batch.front());
        batch.pop_front();
        const uint32_t rc = host->ui_page_eval(host, wsguns::kSettingsPageId, chunk.script.c_str());
        if (rc != WS_OK) {
            bool closed = false;
            {
                std::lock_guard<std::mutex> lk(g_mu);
                if (!g_st.settingsOpen) {
                    ResetQueuedAtlasStatesLocked();
                    closed = true;
                } else {
                    batch.push_front(std::move(chunk));
                    while (!batch.empty()) {
                        g_st.pendingAtlasScripts.push_front(std::move(batch.back()));
                        batch.pop_back();
                    }
                    if (!g_st.atlasTimerRunning) {
                        g_st.atlasTimerRunning = true;
                        needRetryTimer = true;
                    }
                }
            }
            if (closed) {
                StopAtlasTimer(host);
            } else if (needRetryTimer && WS_HOST_HAS(host, task_timer)) {
                WsHandle h = WS_INVALID_HANDLE;
                if (host->task_timer(host, 1000u, OnAtlasTimerTick, nullptr, &h) == WS_OK) {
                    std::lock_guard<std::mutex> lk(g_mu);
                    g_atlasTimer = h;
                } else {
                    std::lock_guard<std::mutex> lk(g_mu);
                    g_st.atlasTimerRunning = false;
                }
            }
            return;
        }

        if (chunk.isLast) {
            std::lock_guard<std::mutex> lk(g_mu);
            if (chunk.kind == 'c') {
                g_st.chSendState = AtlasSendState::Sent;
                sentChDone = true;
            } else if (chunk.kind == 's') {
                g_st.snSendState = AtlasSendState::Sent;
                sentSnDone = true;
            } else if (chunk.kind == 'k') {
                g_st.skSendState = AtlasSendState::Sent;
                sentSkDone = true;
            }
        }
    }

    if (WS_HOST_HAS(host, log)) {
        if (sentChDone) host->log(host, WS_LOG_INFO, "sokolovds.guns: atlas_crosshairs sent to UI");
        if (sentSnDone) host->log(host, WS_LOG_INFO, "sokolovds.guns: atlas_sniper sent to UI");
        if (sentSkDone) host->log(host, WS_LOG_INFO, "sokolovds.guns: atlas_skins sent to UI");
    }

    bool emptyAfter = false;
    {
        std::lock_guard<std::mutex> lk(g_mu);
        emptyAfter = g_st.pendingAtlasScripts.empty();
    }

    if (emptyAfter) {
        StopAtlasTimer(host);
        PushUiState(host);
    }
}

void QueueAtlasesToJsIfNeeded(const WsHostV1* host)
{
    if (!host) return;
    bool hasWork = false;
    {
        std::lock_guard<std::mutex> lk(g_mu);
        if (!g_st.settingsOpen) return;

        auto enqueue = [&](AtlasSendState& state, std::string_view kindStr, char kindChar, const std::string& b64) {
            if (state != AtlasSendState::NotQueued || b64.empty()) return;
            auto chunks = wsguns::BuildAtlasChunkScripts(kindStr, b64);
            for (size_t i = 0; i < chunks.size(); ++i) {
                g_st.pendingAtlasScripts.push_back(
                    QueuedAtlasChunk{kindChar, (i + 1u == chunks.size()), std::move(chunks[i])});
            }
            if (!chunks.empty()) {
                state = AtlasSendState::Queued;
            }
        };

        enqueue(g_st.chSendState, "ch", 'c', g_st.chAtlasB64);
        enqueue(g_st.snSendState, "sn", 's', g_st.snAtlasB64);
        enqueue(g_st.skSendState, "sk", 'k', g_st.skAtlasB64);

        hasWork = !g_st.pendingAtlasScripts.empty();
    }

    if (hasWork) {
        FlushAtlasQueue(host);
    }
}

std::vector<SlotApplyReq> CollectConfiguredSlotsLocked()
{
    std::vector<SlotApplyReq> out;
    if (!g_st.enabled || !g_st.catalogLoaded) return out;

    auto addItem = [&](uint32_t sdkSlot, const std::string& wid, const std::string& itemId,
                       const std::string& slotName, bool isSniper) {
        if (itemId.empty()) return;
        std::string rel;
        if (isSniper) {
            const auto* sn = wsguns::FindSniper(g_st.catalog, itemId);
            if (sn) rel = sn->file;
        } else {
            const auto* ch = wsguns::FindCrosshair(g_st.catalog, itemId);
            if (ch) rel = ch->file;
        }
        if (!rel.empty()) {
            out.push_back(SlotApplyReq{sdkSlot, wid, itemId, std::move(rel), slotName});
        }
    };

    addItem(WS_CROSSHAIR_SNIPER, {}, g_st.slotSniper, "sniper", true);
    for (const auto& kv : g_st.slotWeapons) {
        addItem(WS_CROSSHAIR_WEAPON, kv.first, kv.second, kv.first, false);
    }
    return out;
}

std::vector<SkinApplyReq> CollectConfiguredSkinsLocked()
{
    std::vector<SkinApplyReq> out;
    if (!g_st.skinsEnabled || !g_st.catalogLoaded || !g_st.catalog.hasSkins) return out;
    for (const auto& kv : g_st.skinMap) {
        if (!wsguns::IsSkinWeaponName(kv.first) || kv.second.empty()) continue;
        const auto* sk = wsguns::FindSkin(g_st.catalog, kv.second);
        if (sk && !sk->file.empty()) {
            out.push_back(SkinApplyReq{kv.first, kv.second, sk->file});
        }
    }
    return out;
}

bool ApplyPngSpec(const WsHostV1* host,
                  uint32_t sdkSlot,
                  const std::string& weaponId,
                  int sizePx,
                  const std::string& pngBytes)
{
    if (!host || !WS_HOST_HAS(host, crosshair_set)) return false;
    if (!wsguns::IsValidPngBytes(pngBytes.data(), pngBytes.size(), 2048u, wsguns::kMaxPngBytes)) {
        return false;
    }
    WsCrosshairSpec spec{};
    spec.struct_size = sizeof(WsCrosshairSpec);
    spec.slot = sdkSlot;
    spec.size_px = static_cast<uint32_t>(wsguns::SanitizeSizePx(sizePx));
    spec.reserved = 0u;
    spec.weapon_id = (sdkSlot == WS_CROSSHAIR_WEAPON && !weaponId.empty()) ? weaponId.c_str() : nullptr;
    spec.png_data = pngBytes.data();
    spec.png_len = pngBytes.size();
    return host->crosshair_set(host, &spec) == WS_OK;
}

bool ApplySkinPng(const WsHostV1* host, const std::string& weaponName, const std::string& pngBytes)
{
    if (!host || !WS_HOST_HAS(host, weapon_skin_set) || weaponName.empty()) return false;
    if (!wsguns::IsValidPngBytes(pngBytes.data(), pngBytes.size(), 2048u, wsguns::kMaxSkinPngBytes)) {
        return false;
    }
    return host->weapon_skin_set(host, weaponName.c_str(), pngBytes.data(), pngBytes.size()) == WS_OK;
}

void ApplySlotWorker(const WsHostV1* host, const SlotApplyReq& req, bool allowDownload);
void ApplySkinWorker(const WsHostV1* host, const SkinApplyReq& req, bool allowDownload);

void ApplyAllConfiguredWorker(const WsHostV1* host, bool allowDownload)
{
    if (!host) return;
    bool enabled = false;
    std::vector<SlotApplyReq> list;
    {
        std::lock_guard<std::mutex> lk(g_mu);
        enabled = g_st.enabled;
        list = CollectConfiguredSlotsLocked();
    }
    if (!enabled) {
        if (WS_HOST_HAS(host, crosshair_clear)) {
            host->crosshair_clear(host, WS_CROSSHAIR_ALL, nullptr);
        }
        return;
    }
    for (const auto& req : list) {
        ApplySlotWorker(host, req, allowDownload);
    }
}

void ApplyAllSkinsWorker(const WsHostV1* host, bool allowDownload)
{
    if (!host) return;
    bool enabled = false;
    std::vector<SkinApplyReq> list;
    {
        std::lock_guard<std::mutex> lk(g_mu);
        enabled = g_st.skinsEnabled;
        list = CollectConfiguredSkinsLocked();
    }
    if (!enabled) {
        if (WS_HOST_HAS(host, weapon_skin_clear)) {
            host->weapon_skin_clear(host, nullptr);
        }
        return;
    }
    for (const auto& req : list) {
        ApplySkinWorker(host, req, allowDownload);
    }
}

void ApplySlotWorker(const WsHostV1* host, const SlotApplyReq& req, bool allowDownload)
{
    if (!host) return;
    fs::path cachePath;
    int sizePx = wsguns::kDefaultSizePx;
    {
        std::lock_guard<std::mutex> lk(g_mu);
        if (!g_st.enabled) return;
        cachePath = CachePathForRel(g_st.dataDir, req.relFile);
        sizePx = g_st.sizePx;
    }

    std::string pngBytes;
    if (!cachePath.empty() && ReadFileBytes(cachePath, pngBytes) &&
        wsguns::IsValidPngBytes(pngBytes.data(), pngBytes.size(), 2048u, wsguns::kMaxPngBytes)) {
        ApplyPngSpec(host, req.sdkSlot, req.weaponId, sizePx, pngBytes);
        return;
    }

    if (!allowDownload) return;
    const std::string url = wsguns::BuildAssetUrl(req.relFile);
    if (url.empty()) return;

    {
        std::lock_guard<std::mutex> lk(g_mu);
        if (!g_st.inFlightItems.insert(req.relFile).second) return;
        g_st.statusText = "Скачивание #" + req.itemId + "...";
    }
    PushUiState(host);

    StartHttpGet(host, url, [host, req, cachePath](uint32_t err, uint32_t status, std::string body) {
        bool ok = true;
        std::string msg;
        if (err == WS_HTTP_OK && status == 200u &&
            wsguns::IsValidPngBytes(body.data(), body.size(), 2048u, wsguns::kMaxPngBytes)) {
            if (!cachePath.empty()) {
                WriteFileBytes(cachePath, body);
            }
            struct Target {
                uint32_t sdkSlot = WS_CROSSHAIR_WEAPON;
                std::string wid;
            };
            std::vector<Target> targets;
            int curSize = wsguns::kDefaultSizePx;
            {
                std::lock_guard<std::mutex> lk(g_mu);
                curSize = g_st.sizePx;
                if (g_st.enabled) {
                    if (req.sdkSlot == WS_CROSSHAIR_SNIPER) {
                        if (g_st.slotSniper == req.itemId) {
                            targets.push_back(Target{WS_CROSSHAIR_SNIPER, {}});
                        }
                    } else {
                        for (const auto& kv : g_st.slotWeapons) {
                            if (kv.second == req.itemId) {
                                targets.push_back(Target{WS_CROSSHAIR_WEAPON, kv.first});
                            }
                        }
                    }
                }
            }
            for (const auto& t : targets) {
                if (!ApplyPngSpec(host, t.sdkSlot, t.wid, curSize, body)) {
                    ok = false;
                }
            }
            msg = ok ? ("Применён прицел #" + req.itemId) : ("Ошибка применения #" + req.itemId);
        } else {
            msg = "Ошибка загрузки #" + req.itemId + " (HTTP " + std::to_string(status) + ")";
        }

        {
            std::lock_guard<std::mutex> lk(g_mu);
            g_st.inFlightItems.erase(req.relFile);
            g_st.statusText = msg;
        }
        PushUiState(host);
    });
}

void ApplySkinWorker(const WsHostV1* host, const SkinApplyReq& req, bool allowDownload)
{
    if (!host) return;
    fs::path cachePath;
    {
        std::lock_guard<std::mutex> lk(g_mu);
        if (!g_st.skinsEnabled) return;
        cachePath = CachePathForRel(g_st.dataDir, req.relFile);
    }

    std::string pngBytes;
    if (!cachePath.empty() && ReadFileBytes(cachePath, pngBytes) &&
        wsguns::IsValidPngBytes(pngBytes.data(), pngBytes.size(), 2048u, wsguns::kMaxSkinPngBytes)) {
        ApplySkinPng(host, req.weaponName, pngBytes);
        return;
    }

    if (!allowDownload) return;
    const std::string url = wsguns::BuildAssetUrl(req.relFile);
    if (url.empty()) return;

    {
        std::lock_guard<std::mutex> lk(g_mu);
        if (!g_st.inFlightItems.insert(req.relFile).second) return;
        g_st.statusText = "Скачивание скина #" + req.skinId + "...";
    }
    PushUiState(host);

    StartHttpGet(host, url, [host, req, cachePath](uint32_t err, uint32_t status, std::string body) {
        bool ok = true;
        std::string msg;
        if (err == WS_HTTP_OK && status == 200u &&
            wsguns::IsValidPngBytes(body.data(), body.size(), 2048u, wsguns::kMaxSkinPngBytes)) {
            if (!cachePath.empty()) {
                WriteFileBytes(cachePath, body);
            }
            std::vector<std::string> targetWeapons;
            {
                std::lock_guard<std::mutex> lk(g_mu);
                if (g_st.skinsEnabled) {
                    for (const auto& kv : g_st.skinMap) {
                        if (kv.second == req.skinId) {
                            targetWeapons.push_back(kv.first);
                        }
                    }
                }
            }
            for (const auto& wn : targetWeapons) {
                if (!ApplySkinPng(host, wn, body)) {
                    ok = false;
                }
            }
            msg = ok ? ("Применён 3D-скин #" + req.skinId) : ("Ошибка 3D-скина #" + req.skinId);
        } else {
            msg = "Ошибка загрузки скина #" + req.skinId + " (HTTP " + std::to_string(status) + ")";
        }

        {
            std::lock_guard<std::mutex> lk(g_mu);
            g_st.inFlightItems.erase(req.relFile);
            g_st.statusText = msg;
        }
        PushUiState(host);
    });
}

void EnsureAssetsLoadedWorker(const WsHostV1* host, bool forceRefresh)
{
    if (!host) return;
    fs::path dataDir;
    std::string chMetaFile = "atlas_crosshairs.png";
    std::string snMetaFile = "atlas_sniper.png";
    std::string skMetaFile = "atlas_skins.png";
    bool haveCatalog = false;
    bool haveCh = false;
    bool haveSn = false;
    bool haveSk = false;
    bool hasSkins = false;

    {
        std::lock_guard<std::mutex> lk(g_mu);
        dataDir = g_st.dataDir;
        if (forceRefresh) {
            g_st.catalogLoaded = false;
            g_st.chAtlasB64.clear();
            g_st.snAtlasB64.clear();
            g_st.skAtlasB64.clear();
            g_st.catSentToJs = false;
            g_st.chSendState = AtlasSendState::NotQueued;
            g_st.snSendState = AtlasSendState::NotQueued;
            g_st.skSendState = AtlasSendState::NotQueued;
            g_st.pendingAtlasScripts.clear();
        } else {
            haveCatalog = g_st.catalogLoaded;
            haveCh = !g_st.chAtlasB64.empty();
            haveSn = !g_st.snAtlasB64.empty();
            haveSk = !g_st.skAtlasB64.empty();
            hasSkins = g_st.catalog.hasSkins;
            if (haveCatalog) {
                chMetaFile = g_st.catalog.atlasCrosshairs.file;
                snMetaFile = g_st.catalog.atlasSniper.file;
                if (hasSkins) skMetaFile = g_st.catalog.atlasSkins.file;
            }
        }
        if (g_st.fetchingCatalog) return;
    }

    if (!haveCatalog && !forceRefresh && !dataDir.empty()) {
        std::string diskCat;
        wsguns::GunsCatalog parsed;
        if (ReadFileBytes(dataDir / "catalog.json", diskCat) &&
            wsguns::ParseCatalogJson(diskCat, parsed, nullptr)) {
            std::lock_guard<std::mutex> lk(g_mu);
            g_st.catalog = std::move(parsed);
            g_st.catalogLoaded = true;
            chMetaFile = g_st.catalog.atlasCrosshairs.file;
            snMetaFile = g_st.catalog.atlasSniper.file;
            hasSkins = g_st.catalog.hasSkins;
            if (hasSkins) skMetaFile = g_st.catalog.atlasSkins.file;
            haveCatalog = true;
        }
    }

    if (haveCatalog && !dataDir.empty()) {
        auto tryDiskAtlas = [&](const std::string& rel, bool& haveFlag, std::string& dstB64) {
            if (haveFlag) return;
            std::string raw;
            if (ReadFileBytes(dataDir / rel, raw) &&
                wsguns::IsValidPngBytes(raw.data(), raw.size(), 4096u, wsguns::kMaxAtlasBytes)) {
                std::string b64 = wsguns::Base64Encode(raw.data(), raw.size());
                std::lock_guard<std::mutex> lk(g_mu);
                dstB64 = std::move(b64);
                haveFlag = true;
            }
        };
        tryDiskAtlas(chMetaFile, haveCh, g_st.chAtlasB64);
        tryDiskAtlas(snMetaFile, haveSn, g_st.snAtlasB64);
        if (hasSkins) {
            tryDiskAtlas(skMetaFile, haveSk, g_st.skAtlasB64);
        }
    }

    if (haveCatalog && haveCh && haveSn && (!hasSkins || haveSk)) {
        PushUiState(host);
        QueueAtlasesToJsIfNeeded(host);
        ApplyAllConfiguredWorker(host, /*allowDownload=*/true);
        ApplyAllSkinsWorker(host, /*allowDownload=*/true);
        return;
    }

    auto downloadAtlases = [host, dataDir](bool needCh, std::string chRel,
                                           bool needSn, std::string snRel,
                                           bool needSk, std::string skRel) {
        if (!needCh && !needSn && !needSk) {
            {
                std::lock_guard<std::mutex> lk(g_mu);
                g_st.fetchingCatalog = false;
                g_st.statusText = "База прицелов и скинов готова";
            }
            PushUiState(host);
            QueueAtlasesToJsIfNeeded(host);
            ApplyAllConfiguredWorker(host, /*allowDownload=*/true);
            ApplyAllSkinsWorker(host, /*allowDownload=*/true);
            return;
        }

        auto finishCheck = [host]() {
            bool allReady = false;
            {
                std::lock_guard<std::mutex> lk(g_mu);
                allReady = !g_st.chAtlasB64.empty() && !g_st.snAtlasB64.empty() &&
                           (!g_st.catalog.hasSkins || !g_st.skAtlasB64.empty());
                if (allReady) {
                    g_st.fetchingCatalog = false;
                    g_st.statusText = "База прицелов и скинов загружена";
                }
            }
            PushUiState(host);
            QueueAtlasesToJsIfNeeded(host);
            if (allReady) {
                ApplyAllConfiguredWorker(host, /*allowDownload=*/true);
                ApplyAllSkinsWorker(host, /*allowDownload=*/true);
            }
        };

        auto fetchOneAtlas = [](const WsHostV1* h, const fs::path& dir,
                                std::string rel, char kindChar, const char* label,
                                std::function<void()> onDone) {
            StartHttpGet(h, wsguns::BuildAssetUrl(rel),
                         [h, dir, rel, kindChar, label, onDone](
                             uint32_t err, uint32_t st, std::string body) {
                             if (err == WS_HTTP_OK && st == 200u &&
                                 wsguns::IsValidPngBytes(body.data(), body.size(), 4096u, wsguns::kMaxAtlasBytes)) {
                                 if (!dir.empty()) WriteFileBytes(dir / rel, body);
                                 std::string b64 = wsguns::Base64Encode(body.data(), body.size());
                                 std::lock_guard<std::mutex> lk(g_mu);
                                 if (kindChar == 'c') g_st.chAtlasB64 = std::move(b64);
                                 else if (kindChar == 's') g_st.snAtlasB64 = std::move(b64);
                                 else if (kindChar == 'k') g_st.skAtlasB64 = std::move(b64);
                             } else {
                                 std::lock_guard<std::mutex> lk(g_mu);
                                 g_st.fetchingCatalog = false;
                                 g_st.statusText = std::string("Ошибка загрузки ") + label +
                                                   " (HTTP " + std::to_string(st) + ")";
                             }
                             if (onDone) onDone();
                         });
        };

        std::function<void()> doneFn = finishCheck;
        if (needCh) fetchOneAtlas(host, dataDir, std::move(chRel), 'c', "атласа прицелов", doneFn);
        if (needSn) fetchOneAtlas(host, dataDir, std::move(snRel), 's', "атласа снайперок", doneFn);
        if (needSk) fetchOneAtlas(host, dataDir, std::move(skRel), 'k', "атласа 3D-скинов", doneFn);
    };

    if (haveCatalog) {
        {
            std::lock_guard<std::mutex> lk(g_mu);
            g_st.fetchingCatalog = true;
            g_st.statusText = "Загрузка превью...";
        }
        PushUiState(host);
        downloadAtlases(!haveCh, chMetaFile, !haveSn, snMetaFile, hasSkins && !haveSk, skMetaFile);
        return;
    }

    {
        std::lock_guard<std::mutex> lk(g_mu);
        g_st.fetchingCatalog = true;
        g_st.statusText = "Загрузка catalog.json с GitHub...";
    }
    PushUiState(host);

    StartHttpGet(host, wsguns::BuildAssetUrl("catalog.json"),
                 [host, dataDir, downloadAtlases](uint32_t err, uint32_t st, std::string body) {
                     wsguns::GunsCatalog parsed;
                     std::string parseErr;
                     if (err != WS_HTTP_OK || st != 200u ||
                         !wsguns::ParseCatalogJson(body, parsed, &parseErr)) {
                         std::lock_guard<std::mutex> lk(g_mu);
                         g_st.fetchingCatalog = false;
                         g_st.statusText = (err != WS_HTTP_OK || st != 200u)
                                               ? ("Не удалось скачать catalog.json (HTTP " + std::to_string(st) + ")")
                                               : ("Ошибка catalog.json: " + parseErr);
                         PushUiState(host);
                         return;
                     }
                     if (!dataDir.empty()) {
                         WriteFileBytes(dataDir / "catalog.json", body);
                     }
                     std::string chRel = parsed.atlasCrosshairs.file;
                     std::string snRel = parsed.atlasSniper.file;
                     std::string skRel = parsed.hasSkins ? parsed.atlasSkins.file : std::string();
                     const bool catalogHasSkins = parsed.hasSkins;
                     bool needCh = true;
                     bool needSn = true;
                     bool needSk = false;
                     {
                         std::lock_guard<std::mutex> lk(g_mu);
                         g_st.catalog = std::move(parsed);
                         g_st.catalogLoaded = true;
                         g_st.catSentToJs = false;
                         g_st.statusText = "Загрузка атласов превью...";
                         needCh = g_st.chAtlasB64.empty();
                         needSn = g_st.snAtlasB64.empty();
                         needSk = catalogHasSkins && g_st.skAtlasB64.empty();
                     }
                     PushUiState(host);
                     downloadAtlases(needCh, std::move(chRel),
                                     needSn, std::move(snRel),
                                     needSk, std::move(skRel));
                 });
}

void ShowSettingsModal(const WsHostV1* host)
{
    if (!host || !WS_HOST_HAS(host, ui_page_show)) return;
    {
        std::lock_guard<std::mutex> lk(g_mu);
        if (!g_st.settingsPageRegistered) return;
    }
    if (host->ui_page_show(host, wsguns::kSettingsPageId) != WS_OK) return;

    {
        std::lock_guard<std::mutex> lk(g_mu);
        g_st.settingsOpen = true;
        g_st.catSentToJs = false;
        ResetQueuedAtlasStatesLocked();
    }
    if (WS_HOST_HAS(host, ui_page_eval)) {
        const std::string boot = wsguns::SettingsBootScript();
        host->ui_page_eval(host, wsguns::kSettingsPageId, boot.c_str());
    }
    PushUiState(host);
    PostTask(host, [host]() { EnsureAssetsLoadedWorker(host, /*forceRefresh=*/false); });
}

void HideSettingsModal(const WsHostV1* host)
{
    StopAtlasTimer(host);
    {
        std::lock_guard<std::mutex> lk(g_mu);
        g_st.settingsOpen = false;
        g_st.pickerKind.clear();
        g_st.pickerId.clear();
        ResetQueuedAtlasStatesLocked();
    }
    if (host && WS_HOST_HAS(host, ui_page_hide)) {
        host->ui_page_hide(host, wsguns::kSettingsPageId);
    }
}

void SetEnabled(const WsHostV1* host, bool en)
{
    {
        std::lock_guard<std::mutex> lk(g_mu);
        g_st.enabled = en;
        g_st.statusText = en ? "Замена прицелов включена" : "Замена прицелов выключена";
    }
    SavePrefNum(host, wsguns::kPrefEnabled, en ? 1.0 : 0.0);
    PushUiState(host);
    PostTask(host, [host]() { ApplyAllConfiguredWorker(host, /*allowDownload=*/true); });
}

void SetSkinsEnabled(const WsHostV1* host, bool en)
{
    {
        std::lock_guard<std::mutex> lk(g_mu);
        g_st.skinsEnabled = en;
        g_st.statusText = en ? "3D-скины оружия включены" : "3D-скины оружия выключены";
    }
    SavePrefNum(host, wsguns::kPrefSkinsEnabled, en ? 1.0 : 0.0);
    PushUiState(host);
    PostTask(host, [host]() { ApplyAllSkinsWorker(host, /*allowDownload=*/true); });
}

void SetSizePx(const WsHostV1* host, double rawSize)
{
    const int clamped = wsguns::ClampSizePx(rawSize);
    {
        std::lock_guard<std::mutex> lk(g_mu);
        g_st.sizePx = clamped;
        g_st.statusText = "Размер прицела: " + std::to_string(clamped) + " px";
    }
    SavePrefNum(host, wsguns::kPrefSizePx, static_cast<double>(clamped));
    PushUiState(host);
    PostTask(host, [host]() { ApplyAllConfiguredWorker(host, /*allowDownload=*/false); });
}

size_t CountFilteredRegularCrosshairsLocked()
{
    if (!g_st.catalogLoaded) return 0u;
    if (g_st.filter == "all") return g_st.catalog.crosshairs.size();

    size_t n = 0u;
    for (const auto& it : g_st.catalog.crosshairs) {
        if (g_st.filter == "fav") {
            if (std::find(g_st.favorites.begin(), g_st.favorites.end(), it.id) != g_st.favorites.end()) {
                ++n;
            }
        } else if (g_st.filter == "assigned") {
            bool used = false;
            for (const auto& kv : g_st.slotWeapons) {
                if (kv.second == it.id) {
                    used = true;
                    break;
                }
            }
            if (used) ++n;
        }
    }
    return n;
}

void ClearAllSlots(const WsHostV1* host)
{
    {
        std::lock_guard<std::mutex> lk(g_mu);
        g_st.slotSniper.clear();
        g_st.slotWeapons.clear();
        g_st.statusText = "Все прицелы сброшены";
    }
    SavePrefStr(host, wsguns::kPrefSlotDefault, "");
    SavePrefStr(host, wsguns::kPrefSlotKill, "");
    SavePrefStr(host, wsguns::kPrefSlotSniper, "");
    SavePrefStr(host, wsguns::kPrefSlotWeapons, "");
    if (host && WS_HOST_HAS(host, crosshair_clear)) {
        host->crosshair_clear(host, WS_CROSSHAIR_ALL, nullptr);
    }
    PushUiState(host);
}

void ClearAllSkins(const WsHostV1* host)
{
    {
        std::lock_guard<std::mutex> lk(g_mu);
        g_st.skinMap.clear();
        g_st.statusText = "Все 3D-скины сброшены";
    }
    SavePrefStr(host, wsguns::kPrefSkinMap, "");
    if (host && WS_HOST_HAS(host, weapon_skin_clear)) {
        host->weapon_skin_clear(host, nullptr);
    }
    PushUiState(host);
}

void ToggleCrosshairWeapon(const WsHostV1* host, std::string_view weaponId, std::string_view chId)
{
    if (!wsguns::IsWeaponSlotId(weaponId) || !wsguns::IsValidCrosshairId(chId)) return;
    bool removed = false;
    std::string wmapStr;
    SlotApplyReq req;
    const std::string wid(weaponId);
    const std::string cid(chId);
    {
        std::lock_guard<std::mutex> lk(g_mu);
        if (!g_st.catalogLoaded) {
            g_st.statusText = "Каталог ещё не загружен";
            return;
        }
        const auto* ch = wsguns::FindCrosshair(g_st.catalog, cid);
        if (!ch) return;
        auto it = g_st.slotWeapons.find(wid);
        if (it != g_st.slotWeapons.end() && it->second == cid) {
            g_st.slotWeapons.erase(it);
            removed = true;
            g_st.statusText = "Прицел #" + cid + " снят с оружия";
        } else {
            g_st.slotWeapons[wid] = cid;
            req.sdkSlot = WS_CROSSHAIR_WEAPON;
            req.weaponId = wid;
            req.itemId = cid;
            req.relFile = ch->file;
            req.slotName = wid;
            g_st.statusText = "Назначен прицел #" + cid;
        }
        wmapStr = wsguns::SerializeWeaponMap(g_st.slotWeapons);
    }
    SavePrefStr(host, wsguns::kPrefSlotWeapons, wmapStr);
    if (removed) {
        if (host && WS_HOST_HAS(host, crosshair_clear)) {
            host->crosshair_clear(host, WS_CROSSHAIR_WEAPON, wid.c_str());
        }
    } else if (!req.relFile.empty()) {
        PostTask(host, [host, req]() { ApplySlotWorker(host, req, /*allowDownload=*/true); });
    }
    PushUiState(host);
}

void ApplyCrosshairAllWeapons(const WsHostV1* host, std::string_view chId)
{
    if (!wsguns::IsValidCrosshairId(chId)) return;
    std::string wmapStr;
    std::vector<SlotApplyReq> reqs;
    const std::string cid(chId);
    {
        std::lock_guard<std::mutex> lk(g_mu);
        if (!g_st.catalogLoaded) {
            g_st.statusText = "Каталог ещё не загружен";
            return;
        }
        const auto* ch = wsguns::FindCrosshair(g_st.catalog, cid);
        if (!ch) return;
        for (const auto& def : wsguns::kWeaponSlots) {
            g_st.slotWeapons[def.id] = cid;
            reqs.push_back(SlotApplyReq{WS_CROSSHAIR_WEAPON, def.id, cid, ch->file, def.id});
        }
        wmapStr = wsguns::SerializeWeaponMap(g_st.slotWeapons);
        g_st.statusText = "Прицел #" + cid + " установлен на всё оружие";
    }
    SavePrefStr(host, wsguns::kPrefSlotWeapons, wmapStr);
    PushUiState(host);
    if (!reqs.empty()) {
        PostTask(host, [host, reqs]() {
            for (const auto& req : reqs) {
                ApplySlotWorker(host, req, /*allowDownload=*/true);
            }
        });
    }
}

void ClearCrosshairItem(const WsHostV1* host, std::string_view chId)
{
    if (!wsguns::IsValidCrosshairId(chId)) return;
    std::vector<std::string> cleared;
    std::string wmapStr;
    const std::string cid(chId);
    {
        std::lock_guard<std::mutex> lk(g_mu);
        for (auto it = g_st.slotWeapons.begin(); it != g_st.slotWeapons.end();) {
            if (it->second == cid) {
                cleared.push_back(it->first);
                it = g_st.slotWeapons.erase(it);
            } else {
                ++it;
            }
        }
        wmapStr = wsguns::SerializeWeaponMap(g_st.slotWeapons);
        g_st.statusText = cleared.empty() ? "Нечего снимать" : ("Прицел #" + cid + " снят со всех пушек");
    }
    if (!cleared.empty()) {
        SavePrefStr(host, wsguns::kPrefSlotWeapons, wmapStr);
        if (host && WS_HOST_HAS(host, crosshair_clear)) {
            for (const auto& wid : cleared) {
                host->crosshair_clear(host, WS_CROSSHAIR_WEAPON, wid.c_str());
            }
        }
    }
    PushUiState(host);
}

void ApplySniperScope(const WsHostV1* host, std::string_view snId)
{
    if (!wsguns::IsValidCrosshairId(snId)) return;
    SlotApplyReq req;
    const std::string sid(snId);
    {
        std::lock_guard<std::mutex> lk(g_mu);
        if (!g_st.catalogLoaded) {
            g_st.statusText = "Каталог ещё не загружен";
            return;
        }
        const auto* sn = wsguns::FindSniper(g_st.catalog, sid);
        if (!sn) return;
        g_st.slotSniper = sid;
        req.sdkSlot = WS_CROSSHAIR_SNIPER;
        req.itemId = sid;
        req.relFile = sn->file;
        req.slotName = "sniper";
        g_st.statusText = "Снайперский прицел «" + sn->name + "» установлен";
    }
    SavePrefStr(host, wsguns::kPrefSlotSniper, sid);
    PushUiState(host);
    PostTask(host, [host, req]() { ApplySlotWorker(host, req, /*allowDownload=*/true); });
}

void ClearSniperScope(const WsHostV1* host)
{
    {
        std::lock_guard<std::mutex> lk(g_mu);
        g_st.slotSniper.clear();
        g_st.statusText = "Снайперский прицел снят";
    }
    SavePrefStr(host, wsguns::kPrefSlotSniper, "");
    if (host && WS_HOST_HAS(host, crosshair_clear)) {
        host->crosshair_clear(host, WS_CROSSHAIR_SNIPER, nullptr);
    }
    PushUiState(host);
}

void ToggleSkinWeapon(const WsHostV1* host, std::string_view weaponName, std::string_view skinId)
{
    if (!wsguns::IsSkinWeaponName(weaponName) || !wsguns::IsValidCrosshairId(skinId)) return;
    bool removed = false;
    std::string mapStr;
    SkinApplyReq req;
    const std::string wn(weaponName);
    const std::string sid(skinId);
    {
        std::lock_guard<std::mutex> lk(g_mu);
        if (!g_st.catalogLoaded || !g_st.catalog.hasSkins) {
            g_st.statusText = "Каталог скинов ещё не загружен";
            return;
        }
        const auto* sk = wsguns::FindSkin(g_st.catalog, sid);
        if (!sk) return;
        auto it = g_st.skinMap.find(wn);
        if (it != g_st.skinMap.end() && it->second == sid) {
            g_st.skinMap.erase(it);
            removed = true;
            g_st.statusText = "Скин «" + sk->name + "» снят с " + wn;
        } else {
            g_st.skinMap[wn] = sid;
            req.weaponName = wn;
            req.skinId = sid;
            req.relFile = sk->file;
            g_st.statusText = "Скин «" + sk->name + "» -> " + wn;
        }
        mapStr = wsguns::SerializeSkinMap(g_st.skinMap);
    }
    SavePrefStr(host, wsguns::kPrefSkinMap, mapStr);
    if (removed) {
        if (host && WS_HOST_HAS(host, weapon_skin_clear)) {
            host->weapon_skin_clear(host, wn.c_str());
        }
    } else if (!req.relFile.empty()) {
        PostTask(host, [host, req]() { ApplySkinWorker(host, req, /*allowDownload=*/true); });
    }
    PushUiState(host);
}

void ApplySkinAllWeapons(const WsHostV1* host, std::string_view skinId)
{
    if (!wsguns::IsValidCrosshairId(skinId)) return;
    std::string mapStr;
    std::vector<SkinApplyReq> reqs;
    const std::string sid(skinId);
    {
        std::lock_guard<std::mutex> lk(g_mu);
        if (!g_st.catalogLoaded || !g_st.catalog.hasSkins) {
            g_st.statusText = "Каталог скинов ещё не загружен";
            return;
        }
        const auto* sk = wsguns::FindSkin(g_st.catalog, sid);
        if (!sk) return;
        for (const auto& def : wsguns::kSkinWeapons) {
            g_st.skinMap[def.id] = sid;
            reqs.push_back(SkinApplyReq{def.id, sid, sk->file});
        }
        mapStr = wsguns::SerializeSkinMap(g_st.skinMap);
        g_st.statusText = "Скин «" + sk->name + "» установлен на всё оружие";
    }
    SavePrefStr(host, wsguns::kPrefSkinMap, mapStr);
    PushUiState(host);
    if (!reqs.empty()) {
        PostTask(host, [host, reqs]() {
            for (const auto& req : reqs) {
                ApplySkinWorker(host, req, /*allowDownload=*/true);
            }
        });
    }
}

void ClearSkinItem(const WsHostV1* host, std::string_view skinId)
{
    if (!wsguns::IsValidCrosshairId(skinId)) return;
    std::vector<std::string> cleared;
    std::string mapStr;
    const std::string sid(skinId);
    {
        std::lock_guard<std::mutex> lk(g_mu);
        for (auto it = g_st.skinMap.begin(); it != g_st.skinMap.end();) {
            if (it->second == sid) {
                cleared.push_back(it->first);
                it = g_st.skinMap.erase(it);
            } else {
                ++it;
            }
        }
        mapStr = wsguns::SerializeSkinMap(g_st.skinMap);
        g_st.statusText = cleared.empty() ? "Нечего снимать" : ("Скин #" + sid + " снят со всех пушек");
    }
    if (!cleared.empty()) {
        SavePrefStr(host, wsguns::kPrefSkinMap, mapStr);
        if (host && WS_HOST_HAS(host, weapon_skin_clear)) {
            for (const auto& wn : cleared) {
                host->weapon_skin_clear(host, wn.c_str());
            }
        }
    }
    PushUiState(host);
}

void OnPageEvent(const char* page_id, const char* event, const char* payload, void* /*user_data*/)
{
    const WsHostV1* host = ActiveHost();
    if (!host || !page_id || !event) return;
    if (std::strcmp(page_id, wsguns::kSettingsPageId) != 0) return;

    const std::string_view ev(event);
    const std::string_view pl(payload ? payload : "");

    if (ev == "close") {
        HideSettingsModal(host);
    } else if (ev == "refresh") {
        PostTask(host, [host]() { EnsureAssetsLoadedWorker(host, /*forceRefresh=*/true); });
    } else if (ev == "mode") {
        {
            std::lock_guard<std::mutex> lk(g_mu);
            g_st.mode = wsguns::SanitizeMode(pl);
            g_st.pickerKind.clear();
            g_st.pickerId.clear();
        }
        PushUiState(host);
    } else if (ev == "ch_type") {
        {
            std::lock_guard<std::mutex> lk(g_mu);
            g_st.chType = wsguns::SanitizeChType(pl);
            g_st.page = 0;
            g_st.pickerKind.clear();
            g_st.pickerId.clear();
        }
        PushUiState(host);
    } else if (ev == "toggle") {
        bool next = true;
        {
            std::lock_guard<std::mutex> lk(g_mu);
            next = !g_st.enabled;
        }
        SetEnabled(host, next);
    } else if (ev == "toggle_skins") {
        bool next = true;
        {
            std::lock_guard<std::mutex> lk(g_mu);
            next = !g_st.skinsEnabled;
        }
        SetSkinsEnabled(host, next);
    } else if (ev == "size_dec" || ev == "size_inc") {
        int cur = wsguns::kDefaultSizePx;
        {
            std::lock_guard<std::mutex> lk(g_mu);
            cur = g_st.sizePx;
        }
        const int delta = (ev == "size_inc") ? wsguns::kSizeStepPx : -wsguns::kSizeStepPx;
        SetSizePx(host, static_cast<double>(cur + delta));
    } else if (ev == "bg") {
        const std::string clean = wsguns::SanitizeBg(pl);
        {
            std::lock_guard<std::mutex> lk(g_mu);
            g_st.bg = clean;
        }
        SavePrefStr(host, wsguns::kPrefBg, clean);
        PushUiState(host);
    } else if (ev == "filter") {
        const std::string flt = wsguns::SanitizeFilter(pl);
        {
            std::lock_guard<std::mutex> lk(g_mu);
            g_st.filter = flt;
            g_st.page = 0;
        }
        PushUiState(host);
    } else if (ev == "skin_filter") {
        const std::string flt = wsguns::SanitizeFilter(pl);
        {
            std::lock_guard<std::mutex> lk(g_mu);
            g_st.skinFilter = flt;
        }
        PushUiState(host);
    } else if (ev == "page") {
        {
            std::lock_guard<std::mutex> lk(g_mu);
            const size_t totalItems = CountFilteredRegularCrosshairsLocked();
            constexpr size_t perPg = wsguns::kCrosshairsPerPage;
            const int maxPg = totalItems > 0u ? static_cast<int>((totalItems - 1u) / perPg) : 0;
            if (pl == "first") g_st.page = 0;
            else if (pl == "prev") g_st.page = std::max(0, g_st.page - 1);
            else if (pl == "next") g_st.page = std::min(maxPg, g_st.page + 1);
            else if (pl == "last") g_st.page = maxPg;
        }
        PushUiState(host);
    } else if (ev == "open_picker") {
        std::string kind, id;
        if (!wsguns::ParseTaggedId(pl, kind, id)) return;
        const std::string cleanKind = wsguns::SanitizePickerKind(kind);
        if (cleanKind != "ch" && cleanKind != "sk") return;
        {
            std::lock_guard<std::mutex> lk(g_mu);
            if (!g_st.catalogLoaded) return;
            const bool exists = (cleanKind == "ch") ? (wsguns::FindCrosshair(g_st.catalog, id) != nullptr)
                                                    : (wsguns::FindSkin(g_st.catalog, id) != nullptr);
            if (!exists) return;
            g_st.pickerKind = cleanKind;
            g_st.pickerId = std::move(id);
        }
        PushUiState(host);
    } else if (ev == "toggle_sniper") {
        bool alreadyActive = false;
        {
            std::lock_guard<std::mutex> lk(g_mu);
            alreadyActive = (!pl.empty() && g_st.slotSniper == pl);
        }
        if (alreadyActive) {
            ClearSniperScope(host);
        } else {
            ApplySniperScope(host, pl);
        }
    } else if (ev == "close_picker") {
        {
            std::lock_guard<std::mutex> lk(g_mu);
            g_st.pickerKind.clear();
            g_st.pickerId.clear();
        }
        PushUiState(host);
    } else if (ev == "fav") {
        std::string kind, id;
        if (!wsguns::ParseTaggedId(pl, kind, id)) return;
        const std::string cleanKind = wsguns::SanitizePickerKind(kind);
        if (cleanKind.empty()) return;
        const char* prefKey = wsguns::kPrefFavorites;
        std::string favStr;
        {
            std::lock_guard<std::mutex> lk(g_mu);
            if (cleanKind == "sn") {
                wsguns::ToggleFavorite(g_st.favSniper, id);
                favStr = wsguns::SerializeFavorites(g_st.favSniper);
                prefKey = wsguns::kPrefFavSniper;
            } else if (cleanKind == "sk") {
                wsguns::ToggleFavorite(g_st.favSkins, id);
                favStr = wsguns::SerializeFavorites(g_st.favSkins);
                prefKey = wsguns::kPrefFavSkins;
            } else {
                wsguns::ToggleFavorite(g_st.favorites, id);
                favStr = wsguns::SerializeFavorites(g_st.favorites);
                prefKey = wsguns::kPrefFavorites;
            }
        }
        SavePrefStr(host, prefKey, favStr);
        PushUiState(host);
    } else if (ev == "toggle_ch_weapon") {
        std::string weaponId, chId;
        if (wsguns::ParseTaggedId(pl, weaponId, chId)) {
            ToggleCrosshairWeapon(host, weaponId, chId);
        }
    } else if (ev == "apply_ch_all") {
        ApplyCrosshairAllWeapons(host, pl);
    } else if (ev == "clear_ch_item") {
        ClearCrosshairItem(host, pl);
    } else if (ev == "apply_sniper") {
        ApplySniperScope(host, pl);
    } else if (ev == "clear_sniper") {
        ClearSniperScope(host);
    } else if (ev == "clear_all") {
        ClearAllSlots(host);
    } else if (ev == "toggle_skin_weapon") {
        std::string weaponName, skinId;
        if (wsguns::ParseTaggedId(pl, weaponName, skinId)) {
            ToggleSkinWeapon(host, weaponName, skinId);
        }
    } else if (ev == "apply_skin_all") {
        ApplySkinAllWeapons(host, pl);
    } else if (ev == "clear_skin_item") {
        ClearSkinItem(host, pl);
    } else if (ev == "clear_all_skins") {
        ClearAllSkins(host);
    }
}

void OnSettingsEvent(const char* control_id, double /*value*/, void* /*user_data*/)
{
    const WsHostV1* host = ActiveHost();
    if (!host || !control_id) return;
    const std::string_view cid(control_id);
    if (cid == wsguns::kCtrlOpen) {
        ShowSettingsModal(host);
    }
}

void OnCmdOpen(const char* /*args*/, void* /*user_data*/)
{
    const WsHostV1* host = ActiveHost();
    if (!host) return;
    ShowSettingsModal(host);
}

void OnLifecycleEvent(uint32_t event, const char* payload, void* /*user_data*/)
{
    const WsHostV1* host = ActiveHost();
    if (!host) return;

    if (event == WS_EV_UI_READY) {
        StopAtlasTimer(host);
        {
            std::lock_guard<std::mutex> lk(g_mu);
            g_st.settingsOpen = false;
            g_st.catSentToJs = false;
            g_st.chSendState = AtlasSendState::NotQueued;
            g_st.snSendState = AtlasSendState::NotQueued;
            g_st.skSendState = AtlasSendState::NotQueued;
            g_st.pendingAtlasScripts.clear();
        }
        PostTask(host, [host]() {
            ApplyAllConfiguredWorker(host, /*allowDownload=*/true);
            ApplyAllSkinsWorker(host, /*allowDownload=*/true);
        });
    } else if (event == WS_EV_PAGE_HIDDEN) {
        if (payload && std::strcmp(payload, wsguns::kSettingsPageId) == 0) {
            StopAtlasTimer(host);
            std::lock_guard<std::mutex> lk(g_mu);
            g_st.settingsOpen = false;
            g_st.pickerKind.clear();
            g_st.pickerId.clear();
            ResetQueuedAtlasStatesLocked();
        }
    } else if (event == WS_EV_WINDOW_OPEN) {
        if (payload && std::strcmp(payload, "MainMenu") == 0) {
            HideSettingsModal(host);
        }
    }
}

} // namespace

extern "C" __declspec(dllexport) uint32_t WorkshopPluginInit(const WsHostV1* host)
{
    if (!host || host->sdk_abi < WS_SDK_ABI) return WS_ERR_UNSUPPORTED;
    if (!WS_HOST_HAS(host, crosshair_set) || !WS_HOST_HAS(host, crosshair_clear) ||
        !WS_HOST_HAS(host, ui_page_register) || !WS_HOST_HAS(host, http_request) ||
        !WS_HOST_HAS(host, task_post)) {
        return WS_ERR_UNSUPPORTED;
    }

    g_shuttingDown.store(false, std::memory_order_release);

    std::string dataDirStr;
    if (WS_HOST_HAS(host, get_data_dir)) {
        char buf[1024]{};
        size_t len = 0u;
        if (host->get_data_dir(host, buf, sizeof(buf), &len) == WS_OK && len > 0u) {
            dataDirStr.assign(buf, len);
        }
    }

    bool enabled = true;
    bool skinsEnabled = true;
    int sizePx = wsguns::kDefaultSizePx;
    if (WS_HOST_HAS(host, prefs_get_num)) {
        double v = 0.0;
        if (host->prefs_get_num(host, wsguns::kPrefEnabled, &v) == WS_OK) {
            enabled = (v != 0.0);
        }
        if (host->prefs_get_num(host, wsguns::kPrefSkinsEnabled, &v) == WS_OK) {
            skinsEnabled = (v != 0.0);
        }
        if (host->prefs_get_num(host, wsguns::kPrefSizePx, &v) == WS_OK) {
            sizePx = wsguns::SanitizeSizePx(static_cast<int>(v + 0.5));
        }
    }
    const std::string bg = wsguns::SanitizeBg(ReadPrefStr(host, wsguns::kPrefBg));
    const std::string sniperId = ReadPrefStr(host, wsguns::kPrefSlotSniper);
    const auto wmap = wsguns::ParseWeaponMap(ReadPrefStr(host, wsguns::kPrefSlotWeapons));
    const auto smap = wsguns::ParseSkinMap(ReadPrefStr(host, wsguns::kPrefSkinMap));
    const auto favs = wsguns::ParseFavorites(ReadPrefStr(host, wsguns::kPrefFavorites));
    const auto favSn = wsguns::ParseFavorites(ReadPrefStr(host, wsguns::kPrefFavSniper));
    const auto favSk = wsguns::ParseFavorites(ReadPrefStr(host, wsguns::kPrefFavSkins));

    {
        std::lock_guard<std::mutex> lk(g_mu);
        g_st = PluginState{};
        if (!dataDirStr.empty()) g_st.dataDir = fs::path(dataDirStr);
        g_st.enabled = enabled;
        g_st.skinsEnabled = skinsEnabled;
        g_st.sizePx = sizePx;
        g_st.bg = bg;
        if (wsguns::IsValidCrosshairId(sniperId)) g_st.slotSniper = sniperId;
        g_st.slotWeapons = wmap;
        g_st.skinMap = smap;
        g_st.favorites = favs;
        g_st.favSniper = favSn;
        g_st.favSkins = favSk;
    }

    const std::string html = wsguns::SettingsPageHtml();
    if (host->ui_page_register(host, wsguns::kSettingsPageId, html.c_str()) == WS_OK) {
        {
            std::lock_guard<std::mutex> lk(g_mu);
            g_st.settingsPageRegistered = true;
        }
        host->ui_page_set_options(host, wsguns::kSettingsPageId,
                                  WS_PAGE_OPT_INTERACTIVE | WS_PAGE_OPT_ESC_CLOSE);
        if (WS_HOST_HAS(host, ui_page_on_event)) {
            host->ui_page_on_event(host, OnPageEvent, nullptr);
        }
    }

    g_host.store(host, std::memory_order_release);

    if (WS_HOST_HAS(host, settings_add_button)) {
        host->settings_add_button(host, wsguns::kCtrlOpen, "Каталог прицелов и скинов");
    }
    if (WS_HOST_HAS(host, settings_on_event)) {
        host->settings_on_event(host, OnSettingsEvent, nullptr);
    }
    if (WS_HOST_HAS(host, command_register_raw)) {
        const uint32_t rc = host->command_register_raw(host, "/guns", OnCmdOpen, nullptr);
        if (rc != WS_OK && WS_HOST_HAS(host, log)) {
            const std::string msg = "command_register_raw(/guns) failed: " + std::to_string(rc);
            host->log(host, WS_LOG_WARN, msg.c_str());
        }
    }
    if (WS_HOST_HAS(host, command_register)) {
        host->command_register(host, "open", OnCmdOpen, nullptr);
    }
    if (WS_HOST_HAS(host, event_subscribe)) {
        host->event_subscribe(host, WS_EV_UI_READY, OnLifecycleEvent, nullptr, &g_evUiReady);
        host->event_subscribe(host, WS_EV_WINDOW_OPEN, OnLifecycleEvent, nullptr, &g_evWinOpen);
        host->event_subscribe(host, WS_EV_PAGE_HIDDEN, OnLifecycleEvent, nullptr, &g_evPageHidden);
    }

    PostTask(host, [host]() {
        fs::path dataDir;
        {
            std::lock_guard<std::mutex> lk(g_mu);
            dataDir = g_st.dataDir;
        }
        if (!dataDir.empty()) {
            std::string diskCat;
            wsguns::GunsCatalog parsed;
            if (ReadFileBytes(dataDir / "catalog.json", diskCat) &&
                wsguns::ParseCatalogJson(diskCat, parsed, nullptr)) {
                std::lock_guard<std::mutex> lk(g_mu);
                g_st.catalog = std::move(parsed);
                g_st.catalogLoaded = true;
            }
        }
        ApplyAllConfiguredWorker(host, /*allowDownload=*/true);
        ApplyAllSkinsWorker(host, /*allowDownload=*/true);
    });

    if (WS_HOST_HAS(host, log)) {
        host->log(host, WS_LOG_INFO, "sokolovds.guns initialized (crosshairs + 3D skins)");
    }
    return WS_OK;
}

extern "C" __declspec(dllexport) void WorkshopPluginShutdown(void)
{
    g_shuttingDown.store(true, std::memory_order_release);
    const WsHostV1* host = g_host.exchange(nullptr, std::memory_order_acq_rel);
    if (!host) return;

    StopAtlasTimer(host);
    if (WS_HOST_HAS(host, unsubscribe)) {
        WsHandle* handles[] = {&g_evUiReady, &g_evWinOpen, &g_evPageHidden};
        for (WsHandle* h : handles) {
            if (*h != WS_INVALID_HANDLE) {
                host->unsubscribe(host, *h);
                *h = WS_INVALID_HANDLE;
            }
        }
    }
    if (WS_HOST_HAS(host, settings_on_event)) {
        host->settings_on_event(host, nullptr, nullptr);
    }
    if (WS_HOST_HAS(host, ui_page_on_event)) {
        host->ui_page_on_event(host, nullptr, nullptr);
    }
    if (WS_HOST_HAS(host, crosshair_clear)) {
        host->crosshair_clear(host, WS_CROSSHAIR_ALL, nullptr);
    }
    if (WS_HOST_HAS(host, weapon_skin_clear)) {
        host->weapon_skin_clear(host, nullptr);
    }

    bool pageReg = false;
    {
        std::lock_guard<std::mutex> lk(g_mu);
        pageReg = g_st.settingsPageRegistered;
        g_st.settingsPageRegistered = false;
        g_st.settingsOpen = false;
        g_st.pendingAtlasScripts.clear();
    }
    if (pageReg) {
        if (WS_HOST_HAS(host, ui_page_hide)) {
            host->ui_page_hide(host, wsguns::kSettingsPageId);
        }
        if (WS_HOST_HAS(host, ui_page_unregister)) {
            host->ui_page_unregister(host, wsguns::kSettingsPageId);
        }
    }
}
