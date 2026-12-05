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

struct PluginState {
    fs::path dataDir;
    bool settingsPageRegistered = false;
    bool settingsOpen = false;

    bool enabled = true;
    int sizePx = wsguns::kDefaultSizePx;
    std::string bg = "dark";
    std::string activeSlot = "default";
    std::string filter = "all";
    int page = 0;
    std::string statusText = "Готово";

    std::string slotDefault;
    std::string slotKill;
    std::string slotSniper;
    std::map<std::string, std::string> slotWeapons;
    std::vector<std::string> favorites;

    wsguns::GunsCatalog catalog;
    bool catalogLoaded = false;
    std::string chAtlasB64;
    std::string snAtlasB64;
    bool fetchingCatalog = false;

    bool catSentToJs = false;
    bool chSentToJs = false;
    bool snSentToJs = false;
    std::deque<std::string> pendingAtlasScripts;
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
    snap.enabled = g_st.enabled;
    snap.sizePx = g_st.sizePx;
    snap.bg = g_st.bg;
    snap.activeSlot = g_st.activeSlot;
    snap.filter = g_st.filter;
    snap.page = g_st.page;
    snap.statusText = g_st.statusText;
    snap.slotDefault = g_st.slotDefault;
    snap.slotKill = g_st.slotKill;
    snap.slotSniper = g_st.slotSniper;
    snap.slotWeapons = g_st.slotWeapons;
    snap.favorites = g_st.favorites;
    snap.catalogLoaded = g_st.catalogLoaded;
    snap.atlasCrosshairsReady = !g_st.chAtlasB64.empty();
    snap.atlasSniperReady = !g_st.snAtlasB64.empty();
    snap.busy = g_st.fetchingCatalog || !g_st.inFlightItems.empty();

    if (g_st.catalogLoaded && !g_st.dataDir.empty()) {
        std::error_code ec;
        for (const auto& it : g_st.catalog.crosshairs) {
            const fs::path p = CachePathForRel(g_st.dataDir, it.file);
            if (!p.empty() && fs::is_regular_file(p, ec)) {
                snap.cachedCrosshairs.push_back(it.id);
            }
        }
        for (const auto& it : g_st.catalog.sniper) {
            const fs::path p = CachePathForRel(g_st.dataDir, it.file);
            if (!p.empty() && fs::is_regular_file(p, ec)) {
                snap.cachedSnipers.push_back(it.id);
            }
        }
    }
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
    if (g_atlasTimer != WS_INVALID_HANDLE && host && WS_HOST_HAS(host, unsubscribe)) {
        host->unsubscribe(host, g_atlasTimer);
    }
    g_atlasTimer = WS_INVALID_HANDLE;
}

void OnAtlasTimerTick(void* /*user_data*/)
{
    const WsHostV1* host = ActiveHost();
    if (!host || !WS_HOST_HAS(host, ui_page_eval)) return;

    std::vector<std::string> batch;
    bool finishedNow = false;
    {
        std::lock_guard<std::mutex> lk(g_mu);
        if (!g_st.settingsOpen || g_st.pendingAtlasScripts.empty()) {
            finishedNow = !g_st.pendingAtlasScripts.empty();
            g_st.pendingAtlasScripts.clear();
        } else {
            const size_t n = std::min<size_t>(10u, g_st.pendingAtlasScripts.size());
            batch.reserve(n);
            for (size_t i = 0; i < n; ++i) {
                batch.push_back(std::move(g_st.pendingAtlasScripts.front()));
                g_st.pendingAtlasScripts.pop_front();
            }
            if (g_st.pendingAtlasScripts.empty()) {
                finishedNow = true;
            }
        }
    }

    for (size_t i = 0; i < batch.size(); ++i) {
        const uint32_t rc = host->ui_page_eval(host, wsguns::kSettingsPageId, batch[i].c_str());
        if (rc != WS_OK) {
            std::lock_guard<std::mutex> lk(g_mu);
            if (!g_st.settingsOpen) {
                g_st.pendingAtlasScripts.clear();
                StopAtlasTimer(host);
                return;
            }
            for (size_t k = batch.size(); k > i; --k) {
                g_st.pendingAtlasScripts.push_front(std::move(batch[k - 1u]));
            }
            return;
        }
    }

    bool emptyAfter = false;
    {
        std::lock_guard<std::mutex> lk(g_mu);
        emptyAfter = g_st.pendingAtlasScripts.empty();
        if (emptyAfter && g_st.settingsOpen) {
            if (!g_st.chAtlasB64.empty()) g_st.chSentToJs = true;
            if (!g_st.snAtlasB64.empty()) g_st.snSentToJs = true;
        }
    }

    if (emptyAfter) {
        StopAtlasTimer(host);
        if (finishedNow) {
            PushUiState(host);
        }
    }
}

void QueueAtlasesToJsIfNeeded(const WsHostV1* host)
{
    if (!host) return;
    bool needTimer = false;
    {
        std::lock_guard<std::mutex> lk(g_mu);
        if (!g_st.settingsOpen || !g_st.pendingAtlasScripts.empty()) return;
        if (!g_st.chSentToJs && !g_st.chAtlasB64.empty()) {
            auto chunks = wsguns::BuildAtlasChunkScripts("ch", g_st.chAtlasB64);
            for (auto& c : chunks) g_st.pendingAtlasScripts.push_back(std::move(c));
        }
        if (!g_st.snSentToJs && !g_st.snAtlasB64.empty()) {
            auto chunks = wsguns::BuildAtlasChunkScripts("sn", g_st.snAtlasB64);
            for (auto& c : chunks) g_st.pendingAtlasScripts.push_back(std::move(c));
        }
        needTimer = !g_st.pendingAtlasScripts.empty();
    }
    if (needTimer && g_atlasTimer == WS_INVALID_HANDLE && WS_HOST_HAS(host, task_timer)) {
        host->task_timer(host, 50u, OnAtlasTimerTick, nullptr, &g_atlasTimer);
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

    addItem(WS_CROSSHAIR_DEFAULT, {}, g_st.slotDefault, "default", false);
    addItem(WS_CROSSHAIR_KILL, {}, g_st.slotKill, "kill", false);
    addItem(WS_CROSSHAIR_SNIPER, {}, g_st.slotSniper, "sniper", true);
    for (const auto& kv : g_st.slotWeapons) {
        addItem(WS_CROSSHAIR_WEAPON, kv.first, kv.second, kv.first, false);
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

void ApplySlotWorker(const WsHostV1* host, const SlotApplyReq& req, bool allowDownload);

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
        bool ok = false;
        std::string msg;
        if (err == WS_HTTP_OK && status == 200u &&
            wsguns::IsValidPngBytes(body.data(), body.size(), 2048u, wsguns::kMaxPngBytes)) {
            if (!cachePath.empty()) {
                WriteFileBytes(cachePath, body);
            }
            bool stillWanted = false;
            int curSize = wsguns::kDefaultSizePx;
            {
                std::lock_guard<std::mutex> lk(g_mu);
                curSize = g_st.sizePx;
                if (g_st.enabled) {
                    if (req.slotName == "default") stillWanted = (g_st.slotDefault == req.itemId);
                    else if (req.slotName == "kill") stillWanted = (g_st.slotKill == req.itemId);
                    else if (req.slotName == "sniper") stillWanted = (g_st.slotSniper == req.itemId);
                    else if (wsguns::IsWeaponSlotId(req.slotName)) {
                        auto it = g_st.slotWeapons.find(req.slotName);
                        stillWanted = (it != g_st.slotWeapons.end() && it->second == req.itemId);
                    }
                }
            }
            if (stillWanted) {
                ok = ApplyPngSpec(host, req.sdkSlot, req.weaponId, curSize, body);
            } else {
                ok = true;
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

void EnsureAssetsLoadedWorker(const WsHostV1* host, bool forceRefresh)
{
    if (!host) return;
    fs::path dataDir;
    std::string chMetaFile = "atlas_crosshairs.png";
    std::string snMetaFile = "atlas_sniper.png";
    bool haveCatalog = false;
    bool haveCh = false;
    bool haveSn = false;

    {
        std::lock_guard<std::mutex> lk(g_mu);
        dataDir = g_st.dataDir;
        if (forceRefresh) {
            g_st.catalogLoaded = false;
            g_st.chAtlasB64.clear();
            g_st.snAtlasB64.clear();
            g_st.catSentToJs = false;
            g_st.chSentToJs = false;
            g_st.snSentToJs = false;
            g_st.pendingAtlasScripts.clear();
        } else {
            haveCatalog = g_st.catalogLoaded;
            haveCh = !g_st.chAtlasB64.empty();
            haveSn = !g_st.snAtlasB64.empty();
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
            haveCatalog = true;
        }
    }

    if (haveCatalog && !dataDir.empty()) {
        if (!haveCh) {
            std::string diskCh;
            if (ReadFileBytes(dataDir / chMetaFile, diskCh) &&
                wsguns::IsValidPngBytes(diskCh.data(), diskCh.size(), 4096u, wsguns::kMaxAtlasBytes)) {
                std::string b64 = wsguns::Base64Encode(diskCh.data(), diskCh.size());
                std::lock_guard<std::mutex> lk(g_mu);
                g_st.chAtlasB64 = std::move(b64);
                haveCh = true;
            }
        }
        if (!haveSn) {
            std::string diskSn;
            if (ReadFileBytes(dataDir / snMetaFile, diskSn) &&
                wsguns::IsValidPngBytes(diskSn.data(), diskSn.size(), 4096u, wsguns::kMaxAtlasBytes)) {
                std::string b64 = wsguns::Base64Encode(diskSn.data(), diskSn.size());
                std::lock_guard<std::mutex> lk(g_mu);
                g_st.snAtlasB64 = std::move(b64);
                haveSn = true;
            }
        }
    }

    if (haveCatalog && haveCh && haveSn) {
        PushUiState(host);
        QueueAtlasesToJsIfNeeded(host);
        ApplyAllConfiguredWorker(host, /*allowDownload=*/true);
        return;
    }

    auto downloadAtlases = [host, dataDir](bool needCh, std::string chRel, bool needSn, std::string snRel) {
        if (!needCh && !needSn) {
            {
                std::lock_guard<std::mutex> lk(g_mu);
                g_st.fetchingCatalog = false;
                g_st.statusText = "База прицелов готова";
            }
            PushUiState(host);
            QueueAtlasesToJsIfNeeded(host);
            ApplyAllConfiguredWorker(host, /*allowDownload=*/true);
            return;
        }

        auto finishCheck = [host]() {
            bool allReady = false;
            {
                std::lock_guard<std::mutex> lk(g_mu);
                allReady = !g_st.chAtlasB64.empty() && !g_st.snAtlasB64.empty();
                if (allReady) {
                    g_st.fetchingCatalog = false;
                    g_st.statusText = "База прицелов загружена";
                }
            }
            PushUiState(host);
            QueueAtlasesToJsIfNeeded(host);
            if (allReady) {
                ApplyAllConfiguredWorker(host, /*allowDownload=*/true);
            }
        };

        if (needCh) {
            StartHttpGet(host, wsguns::BuildAssetUrl(chRel),
                         [host, dataDir, chRel, finishCheck](uint32_t err, uint32_t st, std::string body) {
                             if (err == WS_HTTP_OK && st == 200u &&
                                 wsguns::IsValidPngBytes(body.data(), body.size(), 4096u, wsguns::kMaxAtlasBytes)) {
                                 if (!dataDir.empty()) WriteFileBytes(dataDir / chRel, body);
                                 std::string b64 = wsguns::Base64Encode(body.data(), body.size());
                                 std::lock_guard<std::mutex> lk(g_mu);
                                 g_st.chAtlasB64 = std::move(b64);
                             } else {
                                 std::lock_guard<std::mutex> lk(g_mu);
                                 g_st.fetchingCatalog = false;
                                 g_st.statusText = "Ошибка загрузки атласа прицелов (HTTP " + std::to_string(st) + ")";
                             }
                             finishCheck();
                         });
        }
        if (needSn) {
            StartHttpGet(host, wsguns::BuildAssetUrl(snRel),
                         [host, dataDir, snRel, finishCheck](uint32_t err, uint32_t st, std::string body) {
                             if (err == WS_HTTP_OK && st == 200u &&
                                 wsguns::IsValidPngBytes(body.data(), body.size(), 4096u, wsguns::kMaxAtlasBytes)) {
                                 if (!dataDir.empty()) WriteFileBytes(dataDir / snRel, body);
                                 std::string b64 = wsguns::Base64Encode(body.data(), body.size());
                                 std::lock_guard<std::mutex> lk(g_mu);
                                 g_st.snAtlasB64 = std::move(b64);
                             } else {
                                 std::lock_guard<std::mutex> lk(g_mu);
                                 g_st.fetchingCatalog = false;
                                 g_st.statusText = "Ошибка загрузки атласа снайперок (HTTP " + std::to_string(st) + ")";
                             }
                             finishCheck();
                         });
        }
    };

    if (haveCatalog) {
        {
            std::lock_guard<std::mutex> lk(g_mu);
            g_st.fetchingCatalog = true;
            g_st.statusText = "Загрузка превью прицелов...";
        }
        PushUiState(host);
        downloadAtlases(!haveCh, chMetaFile, !haveSn, snMetaFile);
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
                     bool needCh = true;
                     bool needSn = true;
                     {
                         std::lock_guard<std::mutex> lk(g_mu);
                         g_st.catalog = std::move(parsed);
                         g_st.catalogLoaded = true;
                         g_st.catSentToJs = false;
                         g_st.statusText = "Загрузка атласов превью...";
                         needCh = g_st.chAtlasB64.empty();
                         needSn = g_st.snAtlasB64.empty();
                     }
                     PushUiState(host);
                     downloadAtlases(needCh, std::move(chRel), needSn, std::move(snRel));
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
        g_st.pendingAtlasScripts.clear();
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
        g_st.pendingAtlasScripts.clear();
    }
    if (host && WS_HOST_HAS(host, ui_page_hide)) {
        host->ui_page_hide(host, wsguns::kSettingsPageId);
    }
}

void SetEnabled(const WsHostV1* host, bool en, bool syncSettings)
{
    {
        std::lock_guard<std::mutex> lk(g_mu);
        g_st.enabled = en;
        g_st.statusText = en ? "Замена прицелов включена" : "Замена прицелов выключена";
    }
    SavePrefNum(host, wsguns::kPrefEnabled, en ? 1.0 : 0.0);
    if (syncSettings && WS_HOST_HAS(host, settings_set)) {
        host->settings_set(host, wsguns::kCtrlEnabled, en ? 1.0 : 0.0);
    }
    PushUiState(host);
    PostTask(host, [host]() { ApplyAllConfiguredWorker(host, /*allowDownload=*/true); });
}

void SetSizePx(const WsHostV1* host, double rawSize, bool syncSettings)
{
    const int clamped = wsguns::ClampSizePx(rawSize);
    {
        std::lock_guard<std::mutex> lk(g_mu);
        g_st.sizePx = clamped;
        g_st.statusText = "Размер прицела: " + std::to_string(clamped) + " px";
    }
    SavePrefNum(host, wsguns::kPrefSizePx, static_cast<double>(clamped));
    if (syncSettings && WS_HOST_HAS(host, settings_set)) {
        host->settings_set(host, wsguns::kCtrlSize, static_cast<double>(clamped));
    }
    PushUiState(host);
    PostTask(host, [host]() { ApplyAllConfiguredWorker(host, /*allowDownload=*/false); });
}

void ClearActiveSlot(const WsHostV1* host)
{
    std::string slotName;
    uint32_t sdkSlot = WS_CROSSHAIR_DEFAULT;
    std::string wid;
    std::string wmapStr;
    {
        std::lock_guard<std::mutex> lk(g_mu);
        slotName = g_st.activeSlot;
        if (slotName == "default") {
            g_st.slotDefault.clear();
            sdkSlot = WS_CROSSHAIR_DEFAULT;
        } else if (slotName == "kill") {
            g_st.slotKill.clear();
            sdkSlot = WS_CROSSHAIR_KILL;
        } else if (slotName == "sniper") {
            g_st.slotSniper.clear();
            sdkSlot = WS_CROSSHAIR_SNIPER;
        } else if (wsguns::IsWeaponSlotId(slotName)) {
            g_st.slotWeapons.erase(slotName);
            sdkSlot = WS_CROSSHAIR_WEAPON;
            wid = slotName;
            wmapStr = wsguns::SerializeWeaponMap(g_st.slotWeapons);
        }
        g_st.statusText = "Слот очищен";
    }
    if (slotName == "default") SavePrefStr(host, wsguns::kPrefSlotDefault, "");
    else if (slotName == "kill") SavePrefStr(host, wsguns::kPrefSlotKill, "");
    else if (slotName == "sniper") SavePrefStr(host, wsguns::kPrefSlotSniper, "");
    else if (wsguns::IsWeaponSlotId(slotName)) SavePrefStr(host, wsguns::kPrefSlotWeapons, wmapStr);

    if (host && WS_HOST_HAS(host, crosshair_clear)) {
        host->crosshair_clear(host, sdkSlot, wid.empty() ? nullptr : wid.c_str());
    }
    PushUiState(host);
}

void ClearAllSlots(const WsHostV1* host)
{
    {
        std::lock_guard<std::mutex> lk(g_mu);
        g_st.slotDefault.clear();
        g_st.slotKill.clear();
        g_st.slotSniper.clear();
        g_st.slotWeapons.clear();
        g_st.statusText = "Все слоты сброшены";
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

void SelectCrosshairItem(const WsHostV1* host, std::string_view itemId)
{
    if (!wsguns::IsValidCrosshairId(itemId)) return;
    SlotApplyReq req;
    const char* prefKey = nullptr;
    std::string prefVal;
    {
        std::lock_guard<std::mutex> lk(g_mu);
        if (!g_st.catalogLoaded) {
            g_st.statusText = "Каталог ещё не загружен";
            return;
        }
        req.slotName = g_st.activeSlot;
        req.itemId = std::string(itemId);
        if (req.slotName == "sniper") {
            const auto* sn = wsguns::FindSniper(g_st.catalog, itemId);
            if (!sn) return;
            req.sdkSlot = WS_CROSSHAIR_SNIPER;
            req.relFile = sn->file;
            g_st.slotSniper = req.itemId;
            prefKey = wsguns::kPrefSlotSniper;
            prefVal = req.itemId;
        } else {
            const auto* ch = wsguns::FindCrosshair(g_st.catalog, itemId);
            if (!ch) return;
            req.relFile = ch->file;
            if (req.slotName == "kill") {
                req.sdkSlot = WS_CROSSHAIR_KILL;
                g_st.slotKill = req.itemId;
                prefKey = wsguns::kPrefSlotKill;
                prefVal = req.itemId;
            } else if (wsguns::IsWeaponSlotId(req.slotName)) {
                req.sdkSlot = WS_CROSSHAIR_WEAPON;
                req.weaponId = req.slotName;
                g_st.slotWeapons[req.slotName] = req.itemId;
                prefKey = wsguns::kPrefSlotWeapons;
                prefVal = wsguns::SerializeWeaponMap(g_st.slotWeapons);
            } else {
                req.slotName = "default";
                req.sdkSlot = WS_CROSSHAIR_DEFAULT;
                g_st.slotDefault = req.itemId;
                prefKey = wsguns::kPrefSlotDefault;
                prefVal = req.itemId;
            }
        }
        g_st.statusText = "Выбран прицел #" + req.itemId;
    }
    if (prefKey) SavePrefStr(host, prefKey, prefVal);
    PushUiState(host);
    PostTask(host, [host, req]() { ApplySlotWorker(host, req, /*allowDownload=*/true); });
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
    } else if (ev == "toggle") {
        bool next = true;
        {
            std::lock_guard<std::mutex> lk(g_mu);
            next = !g_st.enabled;
        }
        SetEnabled(host, next, /*syncSettings=*/true);
    } else if (ev == "size_dec" || ev == "size_inc") {
        int cur = wsguns::kDefaultSizePx;
        {
            std::lock_guard<std::mutex> lk(g_mu);
            cur = g_st.sizePx;
        }
        const int delta = (ev == "size_inc") ? wsguns::kSizeStepPx : -wsguns::kSizeStepPx;
        SetSizePx(host, static_cast<double>(cur + delta), /*syncSettings=*/true);
    } else if (ev == "bg") {
        const std::string clean = wsguns::SanitizeBg(pl);
        {
            std::lock_guard<std::mutex> lk(g_mu);
            g_st.bg = clean;
        }
        SavePrefStr(host, wsguns::kPrefBg, clean);
        PushUiState(host);
    } else if (ev == "slot") {
        if (!wsguns::IsKnownSlotId(pl)) return;
        {
            std::lock_guard<std::mutex> lk(g_mu);
            g_st.activeSlot = std::string(pl);
            g_st.page = 0;
        }
        PushUiState(host);
    } else if (ev == "clear_slot") {
        ClearActiveSlot(host);
    } else if (ev == "clear_all") {
        ClearAllSlots(host);
    } else if (ev == "filter") {
        const std::string flt = wsguns::SanitizeFilter(pl);
        {
            std::lock_guard<std::mutex> lk(g_mu);
            g_st.filter = flt;
            g_st.page = 0;
        }
        PushUiState(host);
    } else if (ev == "page") {
        {
            std::lock_guard<std::mutex> lk(g_mu);
            const bool isSn = (g_st.activeSlot == "sniper");
            const size_t totalItems = isSn ? g_st.catalog.sniper.size() : g_st.catalog.crosshairs.size();
            const size_t perPg = isSn ? 12u : 35u;
            const int maxPg = totalItems > 0u ? static_cast<int>((totalItems - 1u) / perPg) : 0;
            if (pl == "first") g_st.page = 0;
            else if (pl == "prev") g_st.page = std::max(0, g_st.page - 1);
            else if (pl == "next") g_st.page = std::min(maxPg, g_st.page + 1);
            else if (pl == "last") g_st.page = maxPg;
        }
        PushUiState(host);
    } else if (ev == "select") {
        SelectCrosshairItem(host, pl);
    } else if (ev == "fav") {
        std::string favStr;
        {
            std::lock_guard<std::mutex> lk(g_mu);
            wsguns::ToggleFavorite(g_st.favorites, pl);
            favStr = wsguns::SerializeFavorites(g_st.favorites);
        }
        SavePrefStr(host, wsguns::kPrefFavorites, favStr);
        PushUiState(host);
    }
}

void OnSettingsEvent(const char* control_id, double value, void* /*user_data*/)
{
    const WsHostV1* host = ActiveHost();
    if (!host || !control_id) return;
    const std::string_view cid(control_id);
    if (cid == wsguns::kCtrlEnabled) {
        SetEnabled(host, value != 0.0, /*syncSettings=*/false);
    } else if (cid == wsguns::kCtrlSize) {
        SetSizePx(host, value, /*syncSettings=*/false);
    } else if (cid == wsguns::kCtrlOpen) {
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
            g_st.chSentToJs = false;
            g_st.snSentToJs = false;
            g_st.pendingAtlasScripts.clear();
        }
        PostTask(host, [host]() { ApplyAllConfiguredWorker(host, /*allowDownload=*/true); });
    } else if (event == WS_EV_PAGE_HIDDEN) {
        if (payload && std::strcmp(payload, wsguns::kSettingsPageId) == 0) {
            StopAtlasTimer(host);
            std::lock_guard<std::mutex> lk(g_mu);
            g_st.settingsOpen = false;
            g_st.pendingAtlasScripts.clear();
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
    int sizePx = wsguns::kDefaultSizePx;
    if (WS_HOST_HAS(host, prefs_get_num)) {
        double v = 0.0;
        if (host->prefs_get_num(host, wsguns::kPrefEnabled, &v) == WS_OK) {
            enabled = (v != 0.0);
        }
        if (host->prefs_get_num(host, wsguns::kPrefSizePx, &v) == WS_OK) {
            sizePx = wsguns::SanitizeSizePx(static_cast<int>(v + 0.5));
        }
    }
    const std::string bg = wsguns::SanitizeBg(ReadPrefStr(host, wsguns::kPrefBg));
    const std::string defId = ReadPrefStr(host, wsguns::kPrefSlotDefault);
    const std::string killId = ReadPrefStr(host, wsguns::kPrefSlotKill);
    const std::string sniperId = ReadPrefStr(host, wsguns::kPrefSlotSniper);
    const auto wmap = wsguns::ParseWeaponMap(ReadPrefStr(host, wsguns::kPrefSlotWeapons));
    const auto favs = wsguns::ParseFavorites(ReadPrefStr(host, wsguns::kPrefFavorites));

    {
        std::lock_guard<std::mutex> lk(g_mu);
        g_st = PluginState{};
        if (!dataDirStr.empty()) g_st.dataDir = fs::path(dataDirStr);
        g_st.enabled = enabled;
        g_st.sizePx = sizePx;
        g_st.bg = bg;
        if (wsguns::IsValidCrosshairId(defId)) g_st.slotDefault = defId;
        if (wsguns::IsValidCrosshairId(killId)) g_st.slotKill = killId;
        if (wsguns::IsValidCrosshairId(sniperId)) g_st.slotSniper = sniperId;
        g_st.slotWeapons = wmap;
        g_st.favorites = favs;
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

    if (WS_HOST_HAS(host, settings_add_toggle)) {
        host->settings_add_toggle(host, wsguns::kCtrlEnabled, "Замена прицелов", enabled ? 1 : 0);
    }
    if (WS_HOST_HAS(host, settings_add_slider)) {
        host->settings_add_slider(host, wsguns::kCtrlSize, "Размер прицела (px)",
                                  wsguns::kMinSizePx, wsguns::kMaxSizePx, 2, sizePx);
    }
    if (WS_HOST_HAS(host, settings_add_button)) {
        host->settings_add_button(host, wsguns::kCtrlOpen, "Каталог прицелов");
    }
    if (WS_HOST_HAS(host, settings_on_event)) {
        host->settings_on_event(host, OnSettingsEvent, nullptr);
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
    });

    if (WS_HOST_HAS(host, log)) {
        host->log(host, WS_LOG_INFO, "sokolovds.guns initialized");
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
