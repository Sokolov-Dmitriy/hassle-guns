#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include <doctest/doctest.h>

#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

#include "guns_logic.h"

namespace {

std::vector<uint8_t> MakePngHeader(uint32_t w, uint32_t h)
{
    std::vector<uint8_t> b = {
        0x89u, 'P', 'N', 'G', 0x0Du, 0x0Au, 0x1Au, 0x0Au,
        0x00u, 0x00u, 0x00u, 0x0Du, 'I', 'H', 'D', 'R',
        static_cast<uint8_t>((w >> 24) & 0xFFu),
        static_cast<uint8_t>((w >> 16) & 0xFFu),
        static_cast<uint8_t>((w >> 8) & 0xFFu),
        static_cast<uint8_t>(w & 0xFFu),
        static_cast<uint8_t>((h >> 24) & 0xFFu),
        static_cast<uint8_t>((h >> 16) & 0xFFu),
        static_cast<uint8_t>((h >> 8) & 0xFFu),
        static_cast<uint8_t>(h & 0xFFu),
    };
    return b;
}

std::string SampleCatalogJson(bool withSkins)
{
    std::string s = R"({
      "version": 1,
      "atlas_crosshairs": {
        "file": "atlas_crosshairs.png",
        "cols": 26,
        "rows": 20,
        "cell_w": 48,
        "cell_h": 48,
        "width": 1248,
        "height": 960,
        "sha256": "abcd"
      },
      "atlas_sniper": {
        "file": "atlas_sniper.png",
        "cols": 4,
        "rows": 3,
        "cell_w": 160,
        "cell_h": 90,
        "width": 640,
        "height": 270,
        "sha256": "ef01"
      },
      "crosshairs": [
        {"id": "549", "file": "crosshairs/549.png", "idx": 0, "w": 512, "h": 512},
        {"id": "100", "file": "crosshairs/100.png", "idx": 1, "w": 256, "h": 256}
      ],
      "sniper": [
        {"id": "01", "name": "Classic Mil-Dot", "file": "sniper/01_classic_mildot.png", "idx": 0}
      ])";
    if (withSkins) {
        s += R"(,
      "atlas_skins": {
        "file": "atlas_skins.png",
        "cols": 6,
        "rows": 4,
        "cell_w": 112,
        "cell_h": 112,
        "width": 672,
        "height": 448,
        "sha256": "deadbeef"
      },
      "skins": [
        {"id": "01", "name": "Gold Carbon", "file": "skins/01_gold_carbon.png", "idx": 0},
        {"id": "04", "name": "Asiimov", "file": "skins/04_asiimov.png", "idx": 3}
      ])";
    }
    s += "}";
    return s;
}

} // namespace

TEST_CASE("path safety and asset URL construction")
{
    CHECK(wsguns::IsSafeAssetRelPath("catalog.json"));
    CHECK(wsguns::IsSafeAssetRelPath("atlas_crosshairs.png"));
    CHECK(wsguns::IsSafeAssetRelPath("atlas_skins.png"));
    CHECK(wsguns::IsSafeAssetRelPath("crosshairs/549.png"));
    CHECK(wsguns::IsSafeAssetRelPath("sniper/01_classic_mildot.png"));
    CHECK(wsguns::IsSafeAssetRelPath("skins/01_gold_carbon.png"));

    CHECK_FALSE(wsguns::IsSafeAssetRelPath(""));
    CHECK_FALSE(wsguns::IsSafeAssetRelPath("/crosshairs/549.png"));
    CHECK_FALSE(wsguns::IsSafeAssetRelPath("../secret.json"));
    CHECK_FALSE(wsguns::IsSafeAssetRelPath("crosshairs\\549.png"));
    CHECK_FALSE(wsguns::IsSafeAssetRelPath("crosshairs//549.png"));
    CHECK_FALSE(wsguns::IsSafeAssetRelPath("crosshairs/549.exe"));
    CHECK_FALSE(wsguns::IsSafeAssetRelPath("C:/evil.png"));

    CHECK(wsguns::BuildAssetUrl("crosshairs/549.png") ==
          "https://raw.githubusercontent.com/Sokolov-Dmitriy/hassle-guns/master/assets/crosshairs/549.png");
    CHECK(wsguns::BuildAssetUrl("../bad.png").empty());
}

TEST_CASE("PNG validation and Base64 encoding")
{
    const auto ok = MakePngHeader(512, 512);
    CHECK(wsguns::IsValidPngBytes(ok.data(), ok.size()));

    const auto big = MakePngHeader(2049, 512);
    CHECK_FALSE(wsguns::IsValidPngBytes(big.data(), big.size()));

    const auto zero = MakePngHeader(0, 128);
    CHECK_FALSE(wsguns::IsValidPngBytes(zero.data(), zero.size()));

    const char* html = "<html>404</html>";
    CHECK_FALSE(wsguns::IsValidPngBytes(html, std::strlen(html)));
    CHECK_FALSE(wsguns::IsValidPngBytes(ok.data(), ok.size(), 2048u, 16u));

    CHECK(wsguns::Base64Encode("Man", 3) == "TWFu");
    CHECK(wsguns::Base64Encode("Ma", 2) == "TWE=");
    CHECK(wsguns::Base64Encode("M", 1) == "TQ==");
}

TEST_CASE("slot ids, skin weapons, maps and favorites")
{
    CHECK_FALSE(wsguns::IsKnownSlotId("default"));
    CHECK_FALSE(wsguns::IsKnownSlotId("kill"));
    CHECK(wsguns::IsKnownSlotId("sniper"));
    CHECK(wsguns::IsKnownSlotId("24"));
    CHECK(wsguns::IsKnownSlotId("26"));
    CHECK(wsguns::IsKnownSlotId("27"));
    CHECK(wsguns::IsKnownSlotId("22"));
    CHECK(wsguns::IsKnownSlotId("23"));
    CHECK(wsguns::IsKnownSlotId("28"));
    CHECK_FALSE(wsguns::IsKnownSlotId("999"));
    CHECK_FALSE(wsguns::IsWeaponSlotId("default"));

    CHECK(wsguns::IsSkinWeaponName("desert_eagle"));
    CHECK(wsguns::IsSkinWeaponName("ak47"));
    CHECK(wsguns::IsSkinWeaponName("sawnoff"));
    CHECK(wsguns::IsSkinWeaponName("brassknuckle"));
    CHECK_FALSE(wsguns::IsSkinWeaponName("tec9"));
    CHECK_FALSE(wsguns::IsSkinWeaponName("rpg"));

    CHECK(wsguns::SanitizeMode("skins") == "skins");
    CHECK(wsguns::SanitizeMode("other") == "xhair");
    CHECK(wsguns::SanitizeChType("sniper") == "sniper");
    CHECK(wsguns::SanitizeChType("regular") == "regular");
    CHECK(wsguns::SanitizeChType("other") == "regular");
    CHECK(wsguns::SanitizeFilter("all") == "all");
    CHECK(wsguns::SanitizeFilter("fav") == "fav");
    CHECK(wsguns::SanitizeFilter("assigned") == "assigned");
    CHECK(wsguns::SanitizeFilter("cached") == "all");
    CHECK(wsguns::SanitizePickerKind("ch") == "ch");
    CHECK(wsguns::SanitizePickerKind("sn") == "sn");
    CHECK(wsguns::SanitizePickerKind("sk") == "sk");
    CHECK(wsguns::SanitizePickerKind("other").empty());

    std::string tk, tid;
    REQUIRE(wsguns::ParseTaggedId("ch:549", tk, tid));
    CHECK(tk == "ch");
    CHECK(tid == "549");
    REQUIRE(wsguns::ParseTaggedId("desert_eagle:04", tk, tid));
    CHECK(tk == "desert_eagle");
    CHECK(tid == "04");
    CHECK_FALSE(wsguns::ParseTaggedId("bad", tk, tid));
    CHECK_FALSE(wsguns::ParseTaggedId(":549", tk, tid));
    CHECK_FALSE(wsguns::ParseTaggedId("ch:", tk, tid));
    CHECK_FALSE(wsguns::ParseTaggedId("ch:bad/id", tk, tid));

    CHECK(wsguns::SanitizeSizePx(16) == 16);
    CHECK(wsguns::SanitizeSizePx(15) == wsguns::kDefaultSizePx);
    CHECK(wsguns::ClampSizePx(4.0) == 16);
    CHECK(wsguns::ClampSizePx(400.0) == 256);

    const auto wmap = wsguns::ParseWeaponMap("24:549,999:111,31:bad/id,30:278");
    REQUIRE(wmap.size() == 2u);
    CHECK(wmap.at("24") == "549");
    CHECK(wmap.at("30") == "278");
    CHECK(wsguns::SerializeWeaponMap(wmap) == "24:549,30:278");

    const auto smap = wsguns::ParseSkinMap("desert_eagle:01,unknown:02,ak47:bad/id,m4:04");
    REQUIRE(smap.size() == 2u);
    CHECK(smap.at("desert_eagle") == "01");
    CHECK(smap.at("m4") == "04");
    CHECK(wsguns::SerializeSkinMap(smap) == "desert_eagle:01,m4:04");

    auto favs = wsguns::ParseFavorites("549,278,549,bad/id,100");
    REQUIRE(favs.size() == 3u);
    CHECK(wsguns::SerializeFavorites(favs) == "549,278,100");
    CHECK_FALSE(wsguns::ToggleFavorite(favs, "278"));
    CHECK(wsguns::SerializeFavorites(favs) == "549,100");
    CHECK(wsguns::ToggleFavorite(favs, "01"));
    CHECK(wsguns::SerializeFavorites(favs) == "549,100,01");
}

TEST_CASE("catalog JSON parsing (with and without skins) and JS builders")
{
    std::string err;

    // Legacy catalog without skins still parses cleanly.
    wsguns::GunsCatalog legacy;
    REQUIRE(wsguns::ParseCatalogJson(SampleCatalogJson(false), legacy, &err));
    CHECK_FALSE(legacy.hasSkins);
    CHECK(legacy.skins.empty());

    // Extended catalog with skins.
    wsguns::GunsCatalog cat;
    REQUIRE(wsguns::ParseCatalogJson(SampleCatalogJson(true), cat, &err));
    CHECK(cat.version == 1);
    CHECK(cat.atlasCrosshairs.cols == 26);
    CHECK(cat.atlasSniper.cellW == 160);
    CHECK(cat.hasSkins);
    CHECK(cat.atlasSkins.cols == 6);
    CHECK(cat.atlasSkins.cellW == 112);
    REQUIRE(wsguns::FindCrosshair(cat, "549") != nullptr);
    CHECK(wsguns::FindCrosshair(cat, "549")->file == "crosshairs/549.png");
    REQUIRE(wsguns::FindSniper(cat, "01") != nullptr);
    CHECK(wsguns::FindSniper(cat, "01")->name == "Classic Mil-Dot");
    REQUIRE(wsguns::FindSkin(cat, "04") != nullptr);
    CHECK(wsguns::FindSkin(cat, "04")->name == "Asiimov");
    CHECK(wsguns::FindSkin(cat, "04")->file == "skins/04_asiimov.png");

    wsguns::GunsCatalog bad;
    CHECK_FALSE(wsguns::ParseCatalogJson(R"({"version":2})", bad, &err));
    CHECK_FALSE(wsguns::ParseCatalogJson(
        R"({"version":1,"atlas_crosshairs":{"file":"../a.png","cols":1,"rows":1,"cell_w":1,"cell_h":1,"width":1,"height":1}})",
        bad, &err));

    const std::string pageHtml = wsguns::SettingsPageHtml();
    CHECK(pageHtml.size() < wsguns::kMaxUiPayloadBytes);
    CHECK(pageHtml.find("<script") == std::string::npos);
    CHECK(pageHtml.find("wsguns-modal") != std::string::npos);
    CHECK(pageHtml.find("Прицелы") != std::string::npos);
    CHECK(pageHtml.find("Оружие") != std::string::npos);
    CHECK(pageHtml.find("Основной") == std::string::npos);
    CHECK(pageHtml.find("Убийство") == std::string::npos);
    CHECK(pageHtml.find("display: grid") == std::string::npos);
    CHECK(pageHtml.find("inline-flex") == std::string::npos);
    CHECK(pageHtml.find("backdrop-filter") == std::string::npos);

    const std::string boot = wsguns::SettingsBootScript();
    CHECK(boot.size() < wsguns::kMaxUiPayloadBytes);
    CHECK(boot.find("(root);") != std::string::npos);
    CHECK(boot.find("toggle_sniper") != std::string::npos);
    CHECK(boot.find("__wsgunsDragBound") != std::string::npos);

    const std::string catJs = wsguns::BuildCatalogScript(cat);
    CHECK(catJs.size() < wsguns::kMaxUiPayloadBytes);
    CHECK(catJs.find("\"549\"") != std::string::npos);
    CHECK(catJs.find("\"Asiimov\"") != std::string::npos);

    std::string bigB64(wsguns::kAtlasChunkBytes * 2u + 123u, 'A');
    const auto chunks = wsguns::BuildAtlasChunkScripts("sk", bigB64);
    REQUIRE(chunks.size() == 3u);
    for (const auto& c : chunks) {
        CHECK(c.size() < wsguns::kMaxUiPayloadBytes);
    }

    wsguns::UiStateSnapshot snap;
    snap.mode = "skins";
    snap.chType = "sniper";
    snap.filter = "fav";
    snap.skinFilter = "assigned";
    snap.pickerKind = "sk";
    snap.pickerId = "04";
    snap.slotSniper = "01";
    snap.slotWeapons["24"] = "100";
    snap.skinMap["desert_eagle"] = "01";
    snap.favorites = {"549"};
    snap.favSniper = {"01"};
    snap.favSkins = {"04"};
    const std::string stJs = wsguns::BuildStateScript(snap);
    CHECK(stJs.size() < wsguns::kMaxUiPayloadBytes);
    CHECK(stJs.find("cht:\"sniper\"") != std::string::npos);
    CHECK(stJs.find("sflt:\"assigned\"") != std::string::npos);
    CHECK(stJs.find("pk:\"sk\"") != std::string::npos);
    CHECK(stJs.find("pid:\"04\"") != std::string::npos);
    CHECK(stJs.find("\"desert_eagle\":\"01\"") != std::string::npos);
    CHECK(stJs.find("favs:[\"01\"]") != std::string::npos);
    CHECK(stJs.find("favk:[\"04\"]") != std::string::npos);
}
