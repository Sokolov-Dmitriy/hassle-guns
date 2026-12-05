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

std::string SampleCatalogJson()
{
    return R"({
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
      ]
    })";
}

} // namespace

TEST_CASE("path safety and asset URL construction")
{
    CHECK(wsguns::IsSafeAssetRelPath("catalog.json"));
    CHECK(wsguns::IsSafeAssetRelPath("atlas_crosshairs.png"));
    CHECK(wsguns::IsSafeAssetRelPath("crosshairs/549.png"));
    CHECK(wsguns::IsSafeAssetRelPath("sniper/01_classic_mildot.png"));

    CHECK_FALSE(wsguns::IsSafeAssetRelPath(""));
    CHECK_FALSE(wsguns::IsSafeAssetRelPath("/crosshairs/549.png"));
    CHECK_FALSE(wsguns::IsSafeAssetRelPath("../secret.json"));
    CHECK_FALSE(wsguns::IsSafeAssetRelPath("crosshairs\\549.png"));
    CHECK_FALSE(wsguns::IsSafeAssetRelPath("crosshairs//549.png"));
    CHECK_FALSE(wsguns::IsSafeAssetRelPath("crosshairs/549.exe"));
    CHECK_FALSE(wsguns::IsSafeAssetRelPath("C:/evil.png"));

    CHECK(wsguns::BuildAssetUrl("crosshairs/549.png") ==
          "https://raw.githubusercontent.com/Sokolov-Dmitriy/hassle-guns/main/assets/crosshairs/549.png");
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

TEST_CASE("slot ids, size clamping, weapon map and favorites")
{
    CHECK(wsguns::IsKnownSlotId("default"));
    CHECK(wsguns::IsKnownSlotId("kill"));
    CHECK(wsguns::IsKnownSlotId("sniper"));
    CHECK(wsguns::IsKnownSlotId("24"));
    CHECK_FALSE(wsguns::IsKnownSlotId("999"));
    CHECK_FALSE(wsguns::IsWeaponSlotId("default"));

    CHECK(wsguns::SanitizeSizePx(16) == 16);
    CHECK(wsguns::SanitizeSizePx(15) == wsguns::kDefaultSizePx);
    CHECK(wsguns::ClampSizePx(4.0) == 16);
    CHECK(wsguns::ClampSizePx(400.0) == 256);

    const auto wmap = wsguns::ParseWeaponMap("24:549,999:111,31:bad/id,30:278");
    REQUIRE(wmap.size() == 2u);
    CHECK(wmap.at("24") == "549");
    CHECK(wmap.at("30") == "278");
    CHECK(wsguns::SerializeWeaponMap(wmap) == "24:549,30:278");

    auto favs = wsguns::ParseFavorites("549,278,549,bad/id,100");
    REQUIRE(favs.size() == 3u);
    CHECK(wsguns::SerializeFavorites(favs) == "549,278,100");
    CHECK_FALSE(wsguns::ToggleFavorite(favs, "278"));
    CHECK(wsguns::SerializeFavorites(favs) == "549,100");
    CHECK(wsguns::ToggleFavorite(favs, "01"));
    CHECK(wsguns::SerializeFavorites(favs) == "549,100,01");
}

TEST_CASE("catalog JSON parsing and JS builders stay within host limits")
{
    wsguns::GunsCatalog cat;
    std::string err;
    REQUIRE(wsguns::ParseCatalogJson(SampleCatalogJson(), cat, &err));
    CHECK(cat.version == 1);
    CHECK(cat.atlasCrosshairs.cols == 26);
    CHECK(cat.atlasSniper.cellW == 160);
    REQUIRE(wsguns::FindCrosshair(cat, "549") != nullptr);
    CHECK(wsguns::FindCrosshair(cat, "549")->file == "crosshairs/549.png");
    REQUIRE(wsguns::FindSniper(cat, "01") != nullptr);
    CHECK(wsguns::FindSniper(cat, "01")->name == "Classic Mil-Dot");

    wsguns::GunsCatalog bad;
    CHECK_FALSE(wsguns::ParseCatalogJson(R"({"version":2})", bad, &err));
    CHECK_FALSE(wsguns::ParseCatalogJson(
        R"({"version":1,"atlas_crosshairs":{"file":"../a.png","cols":1,"rows":1,"cell_w":1,"cell_h":1,"width":1,"height":1}})",
        bad, &err));

    const std::string pageHtml = wsguns::SettingsPageHtml();
    CHECK(pageHtml.size() < wsguns::kMaxUiPayloadBytes);
    CHECK(pageHtml.find("<script") == std::string::npos);
    CHECK(pageHtml.find("wsguns-modal") != std::string::npos);

    const std::string boot = wsguns::SettingsBootScript();
    CHECK(boot.size() < wsguns::kMaxUiPayloadBytes);
    CHECK(boot.find("(root);") != std::string::npos);

    const std::string catJs = wsguns::BuildCatalogScript(cat);
    CHECK(catJs.size() < wsguns::kMaxUiPayloadBytes);
    CHECK(catJs.find("\"549\"") != std::string::npos);

    std::string bigB64(wsguns::kAtlasChunkBytes * 2u + 123u, 'A');
    const auto chunks = wsguns::BuildAtlasChunkScripts("ch", bigB64);
    REQUIRE(chunks.size() == 3u);
    for (const auto& c : chunks) {
        CHECK(c.size() < wsguns::kMaxUiPayloadBytes);
    }

    wsguns::UiStateSnapshot snap;
    snap.slotDefault = "549";
    snap.slotWeapons["24"] = "100";
    snap.favorites = {"549"};
    const std::string stJs = wsguns::BuildStateScript(snap);
    CHECK(stJs.size() < wsguns::kMaxUiPayloadBytes);
    CHECK(stJs.find("\"549\"") != std::string::npos);
}
