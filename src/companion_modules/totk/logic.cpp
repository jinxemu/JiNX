// SPDX-FileCopyrightText: Copyright 2026 JiNX Project
// SPDX-License-Identifier: GPL-2.0-or-later

/* TotK 1.4.3 companion module: pure logic. See logic.hpp. */
#include "logic.hpp"

namespace totkcmp {

using cmpcommon::CopyStr;
using cmpcommon::RoundF;
using cmpcommon::StartsWith;
using cmpcommon::StrEq;
using cmpcommon::StrLen;
using cmpcommon::TextBuf;

/* ================================================================== 1 build check, 12 entry words */
const uint8_t kBuildId[kBuildIdSize] = {0x27, 0x71, 0x78, 0xB7, 0xDB, 0xA1, 0xB6, 0xD4, 0x94, 0x9A,
                                        0x84, 0x77, 0x8D, 0x4A, 0xBC, 0x58, 0xB3, 0x1B, 0x34, 0xF5};

/* Every function the module calls or hooks, row by row: name, offset, number of words, fingerprint (CodeHash). */
const EntryWords kEntryWords[] = {
    {"Framework_FrameBody", 0x2daa20, 2, 0x554d2b48fea6885full},
    {"Gmd_GetStruct", 0x3cffe8, 2, 0x31ace51b2ded1264ull},
    {"Gmd_GetStructAt", 0xb3bdd0, 2, 0xe32abd9a7d6380f3ull},
    {"Gmd_GetMember", 0x16fac0, 2, 0x419cbd7ef3e7961dull},
    {"Gmd_GetElement", 0x282ed8, 2, 0x101e1082810dbe53ull},
    {"Gmd_GetArrayLength", 0x9ef600, 2, 0x9a5930a88baacfd9ull},
    {"Gmd_GetS32", 0x19f9d4, 2, 0x5553c748feabfd21ull},
    {"Gmd_GetBool", 0x1b02f8, 2, 0x5553c748feabfd21ull},
    {"Gmd_GetF32", 0x6e044c, 2, 0xb6f9010c305dd546ull},
    {"Gmd_GetVec3", 0x5462c0, 2, 0xb6f9010c305dd546ull},
    {"Gmd_GetString", 0x6e8e88, 2, 0x5553c748feabfd21ull},
    {"Gmd_GetStringHash", 0x735698, 2, 0x5553c748feabfd21ull},
    {"Gmd_GetBoolFlag", 0x4561c, 2, 0x4fc3cc6e18a9a41full},
    {"Murmur3_Hash32", 0x7d4310, 2, 0xc305afac194f7582ull},
    {"PouchModel_GetTabHandle", 0xd61a80, 2, 0x6def9ad20dc15849ull},
    {"ActorInfo_Find", 0x63307c, 2, 0x243031bf95ccd1efull},
    {"SceneComponentTable_Get", 0x89f9b0, 2, 0xaef1917d329d4047ull},
    {"MapLayer_FromPosition", 0x401ad0, 2, 0xb2c7ae99024189a1ull},
    {"UiSystem_FindScreen", 0x1fe8640, 2, 0x053669b8aaa97ac5ull},
    {"UiScreen_IsOpenOrBusy", 0x28ff698, 2, 0xad6a01c291831ab8ull},
    {"UiScreen_IsOpening", 0x28ff680, 2, 0x155be5c2cc63411cull},
    {"Gmd_GetU64", 0x982c78, 2, 0x4c2e26ee35b874a2ull},
    {"EventMgr_IsEventActive", 0xd779e4, 2, 0x21cfab0b3c804761ull},
    {"GameSafety_IsRestricted", 0x1fa8c88, 2, 0x950fb3583aa46571ull},
    {"TypeKey_LoadingPauseMgr", 0xc1ed98, 2, 0x389272aa729329aaull},
    {"TypeKey_GameSafetyMgr", 0xc1e62c, 2, 0x389272aa729329aaull},
    {"TypeKey_WarpMgr", 0xc1e574, 2, 0x389272aa729329aaull},
    {"PouchModel_EquipFromPouch", 0x20a1128, 2, 0x053669b8aaa97ac5ull},
    {"PouchModel_UnequipTab", 0x20a9a28, 2, 0xfb2dc6135e48b794ull},
    {"PouchModel_ApplyEquipmentToPlayer", 0xd97dac, 2, 0x053669b8aaa97ac5ull},
    {"PouchModel_RemoveByKind", 0x20a5028, 2, 0x389272aa729329aaull},
    {"Pouch_UseItem", 0x20af148, 2, 0x053669b8aaa97ac5ull},
    {"Pouch_CarryAdd", 0x20b0040, 4, 0x75a4cedf03e98626ull},   /* four words (H2 calls it) */
    {"Pouch_CancelCarry", 0x209c8f0, 4, 0x5bdc9b1e35c58f55ull},
    {"Pouch_CarryRemoveIndex", 0x20b02b4, 4, 0x28087cf253afd175ull},   /* The undo of an add, run by H2 */
    {"Player_GetCarryBoxEntry", 0x4cf044, 4, 0xf7cd203bfb39ad91ull},   /* The box serial, read by H2 */
    {"WarpMgr_WarpToLocation", 0x1fd1700, 2, 0x5dded59a9c17972cull},
    {"SystemFlag4fe69c14", 0xcfee20, 2, 0x559dfd6d058ee0d0ull},
    {"EventMgr_RequestEvent", 0xcac4cc, 2, 0x3fc65a75b6c29c96ull},
    {"GameSafety_Select", 0x1fa8b84, 2, 0x053669b8aaa97ac5ull},
    {"GameSafety_Reload", 0x1fa8cc0, 2, 0x98442dd309f45ee1ull},
    {"WarpMgr_RequestWarp", 0x1fd147c, 2, 0xb261b157b5813f30ull},
    {"Gmd_GetEnumFlag", 0xba1924, 2, 0x14da51c425bf1302ull},
    {"Terrain_GetHeightRate", 0x402180, 2, 0xd1ba03f354d1b366ull},
    {"WarpMgr_WarpToPos", 0x1fd1470, 2, 0xed92a60d9a3a16ddull},
    {"PlayerAbyssState_RequestFallEvent", 0x24009c4, 2, 0xaef1917d329d4047ull},
    {"PlayerAbyssState_Enter", 0x240097c, 2, 0x389272aa729329aaull},
    {"Action_GetPlayerData", 0xbd3698, 2, 0x28ecda12f626f0aaull},
    /* read from the 1.4.3 main NSO with nso_words.py */
    {"IsGet_Check", 0x3d01a0, 2, 0xb6fb290c305e9c15ull},
    {"Player_IsOutsideStoryArea", 0x8848d0, 2, 0x554d2b48fea6885full},
    /* The first two words are the shared accessor prologue (Gmd_GetU64 and Gmd_SetVec2 start the same), so four are checked */
    {"Gmd_GetVec2", 0x2aa72e4, 4, 0x7acd2364aeffe06dull},
    /* calls, and the read-only hold hooks */
    {"Player_IsCarryBoxActive", 0x459460, 4, 0x4b797c8336aa3dd9ull},
    {"Pouch_PushCarryToBox", 0x20b01b4, 4, 0x91b34560e2460f8dull},
    {"Pouch_IsCarryBoxCreationFinished", 0x20b0b58, 4, 0xa6e0e07a5ca24dd6ull},
    {"BoolExp_Eval", 0x478c0, 4, 0xda35299462b221ecull},
    {"Lifter_StartLift", 0x1ba75d0, 4, 0x4b797c8336aa3dd9ull},
    {"CarryBox_Refresh", 0x1b5c7c0, 4, 0xf47e4ed4962acc3bull},
    {"CarryBox_WakeForContents", 0x1b5c89c, 4, 0x63cabb2ebecc2e65ull},
    {"Actor_RequestSleep", 0x55251c, 4, 0x8c1123ae56afea42ull},
    {"Actor_ClearSleepRequest", 0x9d5414, 4, 0xd6a390be241a7ef1ull},
    {"Pouch_SleepCarryBoxIfEmpty", 0x20b0a58, 4, 0x9387c12a0a38bcd4ull},
    {"ExecutePlayerCarry_Enter", 0x23ddb24, 4, 0x0e5e9f218762a17bull},
    {"Pouch_CommitCarry", 0x20b06ec, 4, 0xd7f583dce50c89e8ull},
    /* H2, the actor job calc (first word sub sp, not PC-relative) */
    {"ActorSysJob_Calc", 0x3bc580, 4, 0x54bc709478ac4795ull},
    {"PouchScreen_DispatchAction", 0x2173d18, 4, 0x5652d3472426d8c4ull},
    {"PouchScreen_FindCell", 0x2179f1c, 4, 0x795cbefa11a82f41ull},
    {"PouchCell_Clear", 0x217a028, 4, 0x5268d2f57dd1ae7dull},
    {"PouchCell_SetCount", 0x20f3d38, 4, 0x816734960b873bb4ull},
    {"PouchModel_GetCurrentPage", 0x20c0414, 4, 0xa5956b284e9c71ddull},
    {"Pouch_CanDropNow", 0x20aff18, 4, 0x59a6ae492bcd82e5ull},
    {"Pouch_CanHoldNow", 0x20affa8, 4, 0x59a6ae492bcd82e5ull},
    {"MapPlayer_GetMapPos", 0x91a954, 4, 0x5652d3472426d8c4ull},
    {"BancLoadMgr_GetStageName", 0x657390, 4, 0x4b797c8336aa3dd9ull},
    {"BancLoadMgr_TypeKey", 0xb00edc, 4, 0x0744ad419956c44bull},
    {"LargeDungeonMapMgr_TypeKey", 0xc1e404, 4, 0x2f412cffe4f76c56ull},
    {"Gmd_SetStringHash", 0x170210, 4, 0x7acd2364aeffe06dull},
    {"Gmd_SetVec2", 0x2aa7c88, 4, 0x7acd2364aeffe06dull},
    {"Gmd_SetVec3", 0x881150, 4, 0xa6e0e07a5ca24dd6ull},
    {"Gmd_SetBool", 0x923d20, 4, 0xbb93a1077a9c869dull},
};
/* Words that tell apart functions whose first four words are equal. */
const ExtraWord kExtraWords[] = {
    {"Pouch_CanDropNow+0x5c", 0x20aff74, 0x075a88b4d23e03cdull},
    {"Pouch_CanDropNow+0x60", 0x20aff78, 0x4c7b018a6485b713ull},
    {"Pouch_CanHoldNow+0x5c", 0x20b0004, 0x8ddbde1e8e5c1891ull},
    {"Pouch_CanHoldNow+0x60", 0x20b0008, 0x3c01788a5b6e63b4ull},
    {"MapPlayer_GetMapPos+0x10", 0x91a964, 0xa1fe385cb64832acull},
    {"MapPlayer_GetMapPos+0x14", 0x91a968, 0x2faee48c5b171085ull},
    {"MapPlayer_GetMapPos+0x18", 0x91a96c, 0x0702ac7f21e4bbdaull},
    {"MapPlayer_GetMapPos+0x1c", 0x91a970, 0xe9d2702bd7609307ull},
    {"Gmd_SetStringHash+0x10", 0x170220, 0xab054fd6f0b29e52ull},
    {"Gmd_SetStringHash+0x14", 0x170224, 0xaf9ea7197b393249ull},
    {"Gmd_SetStringHash+0x18", 0x170228, 0x4399471142703901ull},
    {"Gmd_SetStringHash+0x1c", 0x17022c, 0xe0c9ad43340ad2f4ull},
    {"Gmd_SetVec2+0x38", 0x2aa7cc0, 0x4ca50347b2d6c611ull},
    {"Gmd_SetBool+0x10", 0x923d30, 0x8ac1e7e8889e2914ull},
    {"Gmd_SetBool+0x14", 0x923d34, 0x5a4ec70301994e2full},
};
const int kExtraWordCount = (int)(sizeof kExtraWords / sizeof kExtraWords[0]);
const int kEntryWordCount = (int)(sizeof kEntryWords / sizeof kEntryWords[0]);

bool BuildIdMatches(const MemoryReader& m) {
    uint8_t got[kBuildIdSize];
    if (!m.readBytes(m.ctx, (uint32_t)kBuildIdOffset, got, kBuildIdSize)) return false;
    for (size_t i = 0; i < kBuildIdSize; i++)
        if (got[i] != kBuildId[i]) return false;
    return true;
}
int FirstEntryMismatchIn(const MemoryReader& m, const EntryWords* rows, int nRows, const ExtraWord* extra, int nExtra) {
    for (int i = 0; i < nRows; i++) {
        uint32_t w[4] = {};
        const int n = rows[i].words <= 4 ? rows[i].words : 4;
        for (int k = 0; k < n; k++)
            if (!m.readWord(m.ctx, rows[i].off + 4u * (uint32_t)k, &w[k])) return i;
        if (n != rows[i].words || cmpcommon::CodeHash(w, n) != rows[i].hash) return i;
    }
    for (int k = 0; k < nExtra; k++) {
        uint32_t w = 0;
        if (!m.readWord(m.ctx, extra[k].off, &w) || cmpcommon::CodeHash(&w, 1) != extra[k].hash) return nRows + k;
    }
    return -1;
}
int FirstEntryMismatch(const MemoryReader& m) {
    return FirstEntryMismatchIn(m, kEntryWords, kEntryWordCount, kExtraWords, kExtraWordCount);
}
const char* EntryRowName(int i) {
    if (i >= 0 && i < kEntryWordCount) return kEntryWords[i].name;
    if (i >= kEntryWordCount && i < kEntryWordCount + kExtraWordCount) return kExtraWords[i - kEntryWordCount].name;
    return "?";
}

/* ================================================================== Murmur3 */
static uint32_t Rotl32(uint32_t x, int r) { return (x << r) | (x >> (32 - r)); }

uint32_t Murmur3(const void* data, size_t len, uint32_t seed) {
    const uint8_t* d = (const uint8_t*)data;
    const size_t blocks = len / 4;
    constexpr uint32_t c1 = 0xcc9e2d51u, c2 = 0x1b873593u;
    uint32_t h = seed;
    for (size_t i = 0; i < blocks; i++) {   /* little-endian blocks, read bytewise (no alignment assumption) */
        uint32_t k = (uint32_t)d[4 * i] | ((uint32_t)d[4 * i + 1] << 8) | ((uint32_t)d[4 * i + 2] << 16) | ((uint32_t)d[4 * i + 3] << 24);
        k *= c1;
        k = Rotl32(k, 15);
        k *= c2;
        h ^= k;
        h = Rotl32(h, 13);
        h = h * 5 + 0xe6546b64u;
    }
    const uint8_t* tail = d + blocks * 4;
    uint32_t k = 0;
    switch (len & 3) {
    case 3: k ^= (uint32_t)tail[2] << 16; [[fallthrough]];
    case 2: k ^= (uint32_t)tail[1] << 8; [[fallthrough]];
    case 1:
        k ^= (uint32_t)tail[0];
        k *= c1;
        k = Rotl32(k, 15);
        k *= c2;
        h ^= k;
        break;
    default: break;
    }
    h ^= (uint32_t)len;
    h ^= h >> 16;
    h *= 0x85ebca6bu;
    h ^= h >> 13;
    h *= 0xc2b2ae35u;
    h ^= h >> 16;
    return h;
}
uint32_t Murmur3Str(const char* s) { return Murmur3(s, StrLen(s), 0); }

/* ================================================================== named constants */
const NamedHash kNamedHashes[] = {
    {"Red", hash::PinRed}, {"Blue", hash::PinBlue}, {"Yellow", hash::PinYellow}, {"Green", hash::PinGreen}, {"Purple", hash::PinPurple},
    {"LightBlue", hash::PinLightBlue}, {"Layer", hash::Layer}, {"Sky", hash::LayerSky}, {"Ground", hash::LayerGround},
    {"Underground", hash::LayerUnderground},
    {"GameOverReason", hash::GameOverReason}, {"PlayerDeath", hash::PlayerDeath}, {"DefenseFailure", hash::DefenseFailure},
    {"OpenDoorFailure", hash::OpenDoorFailure}, {"IsOpenGround", hash::MapDataFlagBd12317d}, {"IsOpenUnderGround", hash::MapDataFlagA35ba227},
    {"MapData.IsOpenGround", hash::MapDataIsOpenGround}, {"MapData.IsOpenUnderGround", hash::MapDataIsOpenUnderGround},
    {"PlayerStatus", hash::PlayerStatus}, {"Pouch", hash::Pouch}, {"MapData", hash::MapData},
    {"ArrivalPointState", hash::ArrivalPointState}, {"DungeonState", hash::DungeonState},
    {"KeyCrystalDungeonState", hash::KeyCrystalDungeonState}, {"IsVisitLocation", hash::IsVisitLocation},
    {"RecipeCard", hash::RecipeCard}, {"IsGet", hash::IsGet}, {"LightBallBud", hash::LightBallBud},
    {"Content", hash::Content}, {"Name", hash::Name}, {"StockNum", hash::StockNum}, {"Life", hash::Life},
    {"ExtraLife", hash::ExtraLife}, {"RecordExtraLife", hash::RecordExtraLife}, {"EquipIndex", hash::EquipIndex},
    {"SerialNumber", hash::SerialNumber}, {"IsValid", hash::IsValid}, {"IsNew", hash::IsNew}, {"IsFavorite", hash::IsFavorite},
    {"ValidNum", hash::ValidNum}, {"Combined", hash::Combined}, {"Effect", hash::Effect}, {"Type", hash::Type},
    {"Value", hash::Value}, {"Level", hash::Level}, {"Time", hash::Time}, {"LifeRecover", hash::LifeRecover},
    {"Price", hash::Price}, {"ColorVariation", hash::ColorVariation}, {"Head", hash::Head}, {"Upper", hash::Upper},
    {"Bottom", hash::Bottom}, {"MaxLife", hash::MaxLife}, {"BreakLife", hash::BreakLife}, {"Stamina", hash::Stamina},
    {"MaxStamina", hash::MaxStamina}, {"ExtraStamina", hash::ExtraStamina}, {"MaxEnergy", hash::MaxEnergy},
    {"CurrentRupee", hash::CurrentRupee}, {"CurrentPos", hash::CurrentPos}, {"CurrentDir", hash::CurrentDir},
    {"IconData", hash::IconData}, {"StampData", hash::StampData}, {"MapPinData", hash::MapPinData},
    {"WarpMarkerData", hash::WarpMarkerData}, {"DeadIcon", hash::DeadIcon}, {"Pos", hash::Pos}, {"Rot", hash::Rot},
    {"Index", hash::Index},
    {"Weapon", hash::TabWeapon}, {"Bow", hash::TabBow}, {"Arrow", hash::TabArrow}, {"Shield", hash::TabShield},
    {"Armor", hash::TabArmor}, {"Material", hash::TabMaterial}, {"Food", hash::TabFood},
    {"SpecialParts", hash::TabSpecialParts}, {"KeyItem", hash::TabKeyItem}, {"SpecialPower", hash::TabSpecialPower},
    {"Open", hash::Open}, {"Close", hash::Close}, {"Clear", hash::Clear}, {"Enter", hash::Enter}, {"Hidden", hash::Hidden},
    {"Appear", hash::Appear}, {"PointAndActiveWarp", hash::PointAndActiveWarp}, {"Invalid", hash::Invalid},
    {"None", hash::None},
    {"AttackUp", hash::AttackUp}, {"AttackUpPlus", hash::AttackUpPlus}, {"DurabilityUp", hash::DurabilityUp},
    {"DurabilityUpPlus", hash::DurabilityUpPlus}, {"FinishBlow", hash::FinishBlow}, {"LongThrow", hash::LongThrow},
    {"RapidFire", hash::RapidFire}, {"FiveWay", hash::FiveWay}, {"GuardUp", hash::GuardUp},
    {"GuardUpPlus", hash::GuardUpPlus}, {"ZoomRapid", hash::ZoomRapid},
    {"Sword", hash::StampSword}, {"Pot", hash::StampPot}, {"Human", hash::StampHuman}, {"Rhombus", hash::StampRhombus},
    {"Heart", hash::StampHeart}, {"Star", hash::StampStar}, {"TreasureBox", hash::StampTreasureBox},
    {"Skull", hash::StampSkull}, {"Leaf", hash::StampLeaf}, {"Ore", hash::StampOre},
};
const int kNamedHashCount = (int)(sizeof kNamedHashes / sizeof kNamedHashes[0]);

bool HashSelfTest() {
    /* A few known constants of different lengths and tails (0, 1, 2, 3 remainder bytes). */
    return Murmur3Str("PlayerStatus") == hash::PlayerStatus && Murmur3Str("Pouch") == hash::Pouch &&
           Murmur3Str("Life") == hash::Life && Murmur3Str("Name") == hash::Name && Murmur3Str("Open") == hash::Open &&
           Murmur3Str("Content") == hash::Content && Murmur3Str("CurrentPos") == hash::CurrentPos;
}

const ScreenName kScreens[kScreenCount] = {
    {"Pouch_00", 0xef4dd7ae}, {"PauseMenuOverlay_00", 0xf97ab744}, {"AppMenuOverlay_00", 0x257932c8},
    {"AppMap_00", 0x69aa084f}, {"RecipeCard_00", 0xad55b708}, {"ShortCut_00", 0x42fefb65},
    {"ShortCutMainItem_00", 0x691f2be1}, {"AutoBuilderShortCut_00", 0xf03f6dcd}, {"SystemSaveLoad_00", 0x342876f1},
    {"SystemOption_00", 0x87ebe934}, {"ShopMenu_00", 0x373b7112}, {"AppAlbum_00", 0x200a22cc},
    {"AppPictureBook_00", 0x34b0d672}, {"ChallengeLog_00", 0xbfbc0fff}, {"OwnedHorseList_00", 0xe63fce4b},
    {"SystemWindow_00", 0x6d47deab}, {"GetWindow_00", 0x1cd6e4a7}, {"DoCommand_00", 0x2d9798a8},
    {"CameraSystemWindow_00", 0x7aad9138}, {"PickUp_00", 0x3f4f927f}, {"InstantTips_00", 0xd3158021},
    {"Unknown_d74c790f", 0xd74c790f},
};

/* ================================================================== layers, facing */
Layer LayerFromGameId(uint32_t id) {
    switch (id) {
    case 0: return Layer::Sky;
    case 1: return Layer::Surface;
    case 2: return Layer::Depths;
    default: return Layer::Unknown;
    }
}
Layer LayerFromStampEnum(uint32_t h) {
    switch (h) {
    case hash::LayerSky: return Layer::Sky;
    case hash::LayerGround: return Layer::Surface;
    case hash::LayerUnderground: return Layer::Depths;
    default: return Layer::Unknown;
    }
}
const char* LayerName(Layer l) {
    switch (l) {
    case Layer::Sky: return "sky";
    case Layer::Surface: return "surface";
    case Layer::Depths: return "depths";
    default: return nullptr;
    }
}

int FacingDeg(float dirX, float dirZ) {
    if (!cmpcommon::Finite(dirX) || !cmpcommon::Finite(dirZ)) return 0;
    float d = cmpcommon::Atan2Deg(dirX, -dirZ);  /* north = -Z, east = +X (measured; as BotW) */
    if (d < 0) d += 360.0f;
    int r = (int)RoundF(d);
    if (r >= 360) r -= 360;
    if (r < 0) r += 360;
    return r;
}

/* ================================================================== status */
bool StaminaWheels(float raw, float* out) {
    if (!cmpcommon::Finite(raw) || raw < 0.0f) return false;
    *out = raw / kStaminaPerWheel;
    return true;
}
int UsableQuarterHearts(int maxLife, int breakLife) {
    const int v = maxLife - breakLife;
    return v < 0 ? 0 : v;
}
void QuartersToHearts(int quarters, int* whole, int* quarter) {
    const int q = quarters < 0 ? 0 : quarters;
    *whole = q / kQuartersPerHeart;
    *quarter = q % kQuartersPerHeart;
}
Tri HealthFull(bool lifeOk, int life, bool maxOk, int maxLife, bool breakOk, int breakLife) {
    if (!lifeOk || !maxOk) return Tri::Unknown;
    if (life == maxLife) return Tri::True;
    if (!breakOk) return Tri::Unknown;   /* could still be MaxLife - BreakLife */
    return life == maxLife - breakLife ? Tri::True : Tri::False;
}
Tri StaminaFull(bool stOk, float stamina, bool maxOk, float maxStamina) {
    if (!stOk || !maxOk || !cmpcommon::Finite(stamina) || !cmpcommon::Finite(maxStamina)) return Tri::Unknown;
    return stamina >= maxStamina ? Tri::True : Tri::False;
}

/* ================================================================== inventory */
const uint32_t kTabHash[kTabCount] = {hash::TabWeapon, hash::TabBow, hash::TabArrow, hash::TabShield, hash::TabArmor,
                                      hash::TabMaterial, hash::TabFood, hash::TabSpecialParts, hash::TabKeyItem};
const char* const kCategoryIds[kTabCount] = {"weapons", "bows", "arrows", "shields", "armor", "materials", "food", "devices", "key"};

bool TabHasStock(int tab) { return tab == 2 || (tab >= 5 && tab <= 8); }

const char* ModifierKind(uint32_t t) {
    switch (t) {
    case hash::AttackUp: return "attack_up";
    case hash::AttackUpPlus: return "attack_up_plus";
    case hash::DurabilityUp: return "durability_up";
    case hash::DurabilityUpPlus: return "durability_up_plus";
    case hash::FinishBlow: return "finish_blow";
    case hash::LongThrow: return "long_throw";
    case hash::RapidFire: return "rapid_fire";
    case hash::FiveWay: return "five_way";
    case hash::GuardUp: return "guard_up";
    case hash::GuardUpPlus: return "guard_up_plus";
    case hash::ZoomRapid: return "zoom_rapid";
    default: return "unknown";
    }
}

/* The game's effect names (read directly in the code) -> the app's effect kinds. */
static const struct { const char* name; const char* kind; } kEffectKinds[] = {
    {"ResistHot", "heat_resist"}, {"ResistBurn", "fire_resist"}, {"ResistCold", "cold_resist"},
    {"ResistElectric", "shock_resist"}, {"AttackUp", "attack_up"}, {"DefenseUp", "defense_up"}, {"AllSpeed", "speed"},
    {"LifeRecover", "hearts"}, {"LifeMaxUp", "extra_hearts"}, {"StaminaRecover", "stamina"},
    {"ExStaminaMaxUp", "extra_stamina"},
    {"LifeRepair", "life_repair"}, {"MiasmaGuard", "gloom_guard"}, {"LightEmission", "glow"},
    {"NotSlippy", "grip"}, {"QuietnessUp", "stealth"}, {"SwimSpeedUp", "swim_speed"},
    {"AttackUpCold", "attack_up_cold"}, {"AttackUpHot", "attack_up_hot"}, {"AttackUpThunderstorm", "attack_up_thunderstorm"},
};
static constexpr int kEffectKindCount = (int)(sizeof kEffectKinds / sizeof kEffectKinds[0]);

const char* EffectKindFromName(const char* effectName) {
    if (!effectName) return "unknown";
    for (const auto& e : kEffectKinds)
        if (StrEq(effectName, e.name)) return e.kind;
    return "unknown";
}
const char* EffectKindFromHash(uint32_t typeHash) {
    static uint32_t hashes[kEffectKindCount];
    static bool ready = false;
    if (!ready) {   /* no function-local static initializer: it would need the C++ guard runtime */
        for (int i = 0; i < kEffectKindCount; i++) hashes[i] = Murmur3Str(kEffectKinds[i].name);
        ready = true;
    }
    for (int i = 0; i < kEffectKindCount; i++)
        if (hashes[i] == typeHash) return kEffectKinds[i].kind;
    return "unknown";
}

int32_t ItemCount(const ItemFields& it) {
    if (!TabHasStock(it.tab)) return 1;
    return it.hasStock ? it.stock : 0;
}
bool ItemCountKnown(const ItemFields& it) { return !TabHasStock(it.tab) || it.hasStock; }

static void NumOrDash(TextBuf& b, bool has, int64_t v) {
    if (has) b.I(v); else b.C('-');
}
size_t ItemKeyPrefix(const ItemFields& it, char* out, size_t cap) {
    TextBuf b(out, cap);
    b.S("item:");
    b.S(it.name);
    b.C('|');
    const char* fuse = (it.hasFuse && it.fuseName[0]) ? it.fuseName : "-";
    if (TabIsGear(it.tab)) {
        b.S("l:"); NumOrDash(b, it.hasLife, it.life);
        b.S("|x:"); NumOrDash(b, it.hasExtraLife, it.extraLife);
        b.S("|f:"); b.S(fuse); b.C('.'); NumOrDash(b, it.hasFuseLife, it.fuseLife);
        b.S("|m:");
        if (it.hasEffectType) b.H(it.effectType); else b.C('-');
        b.C('.'); NumOrDash(b, it.hasEffectValue, it.effectValue);
    } else if (it.tab == 4) {
        b.S("lv:"); NumOrDash(b, it.hasLevel, it.level);
        b.S("|c:");
        if (it.hasDye) b.H(it.dye); else b.C('-');
    } else if (it.tab == 6) {
        b.S("f:");
        if (it.hasEffectType) b.H(it.effectType); else b.C('-');
        b.C('.'); NumOrDash(b, it.hasEffectLevel, it.effectLevel);
        b.C('.'); NumOrDash(b, it.hasEffectTime, it.effectTime);
        b.C('.'); NumOrDash(b, it.hasRecover, it.recover);
    } else if (it.tab == 2) {
        b.S("f:"); b.S(fuse);
    } else {
        b.C('-');
    }
    return b.bad ? 0 : b.n;
}

/* ================================================================== held items */
int AggregateHeld(const int32_t* ring, int n, HeldEntry* out, int cap) {
    int m = 0;
    for (int i = 0; i < n; i++) {
        int j = 0;
        for (; j < m; j++)
            if (out[j].index == ring[i]) { out[j].count++; break; }
        if (j == m && m < cap) out[m++] = HeldEntry{ring[i], 1};
    }
    return m;
}
int RingOccurrences(const int32_t* ring, int n, int32_t index) {
    int c = 0;
    for (int i = 0; i < n; i++)
        if (ring[i] == index) c++;
    return c;
}

/* ================================================================== actions */
bool KindIsNotPushToPouch(const ActorFacts& f) { return f.kindKnown && StrEq(f.kind, "NotPushToPouch"); }
bool KindIsMasterSword(const ActorFacts& f) {
    return f.kindKnown && (StrEq(f.kind, "MasterSword") || StrEq(f.kind, "BrokenMasterSword"));
}
bool IsEatUseKind(const char* u) {
    static const char* const kinds[] = {"EatFood", "EatCookingDish", "EatCookingSkewer", "EatBizarre", "EatTooHard",
                                        "Drink", "UseFairy", "UseEnergyRecoverMaterial"};
    for (const char* k : kinds)
        if (StrEq(u, k)) return true;
    return false;
}

Tri EffectIsNone(const ItemFields& it) {
    if (it.tab == 5) return Tri::True;
    if (it.tab != 6 || !it.hasEffectType) return Tri::Unknown;
    return it.effectType == hash::None ? Tri::True : Tri::False;
}

static Tri TAnd(Tri a, Tri b) {
    if (a == Tri::False || b == Tri::False) return Tri::False;
    if (a == Tri::True && b == Tri::True) return Tri::True;
    return Tri::Unknown;
}
static Tri TNot(Tri a) { return a == Tri::Unknown ? a : (a == Tri::True ? Tri::False : Tri::True); }
static Tri TB(bool v) { return v ? Tri::True : Tri::False; }

bool EatWordFor(int tab, const char* u, EatWord* out) {
    *out = EatWord{};
    if ((tab != 5 && tab != 6) || !u) return false;
    if (StrEq(u, "EatFood") || StrEq(u, "EatCookingDish") || StrEq(u, "EatCookingSkewer") || StrEq(u, "EatBizarre") || StrEq(u, "EatTooHard")) {
        *out = EatWord{"Eat", kLabelEat, kActIdEat, false};
        return true;
    }
    if (StrEq(u, "Drink")) { *out = EatWord{"Drink", kLabelDrink, kActIdDrink, false}; return true; }
    if (StrEq(u, "UseFairy")) { *out = EatWord{"Use", kLabelUse, kActIdUse, false}; return true; }
    if (tab == 5 && StrEq(u, "UseEnergyRecoverMaterial")) { *out = EatWord{"Use", kLabelUseEnergy, kActIdUseEnergy, true}; return true; }
    return false;
}

bool HasFreeUnits(const ItemFields& it, const ActorFacts& f, int carried) {
    if (it.name[0] == 0) return false;
    if (f.hasStack && f.stack == 0) return true;   /* non-stackable: the name is enough */
    return it.hasStock && it.stock - carried >= 1;
}

Buttons GameButtons(const ItemFields& it, const ActorFacts& f, const ActionContext& c, int carried) {
    Buttons b;
    if (it.name[0] == 0 || it.tab < 0 || it.tab > 6) return b;
    auto put = [&](uint32_t bit, Tri en) {
        b.shown |= bit;
        if (en == Tri::True) b.enabled |= bit;
        else if (en == Tri::False) b.greyed |= bit;
    };
    const uint32_t eqBit = it.equipped ? kActUnequip : kActEquip;
    switch (it.tab) {
    case 0: case 1: case 3: {
        put(eqBit, c.w33);
        const Tri ms = f.kindKnown ? TB(KindIsMasterSword(f)) : Tri::Unknown;
        Tri en = TAnd(c.canDrop, TNot(ms));
        if (it.equipped) en = TAnd(en, c.w33);
        en = TAnd(en, TNot(c.dropEventBlock));
        put(kActDrop, en);
        break;
    }
    case 2: put(kActEquip, Tri::True); break;   /* the game always writes Equip, enabled */
    case 4: put(eqBit, Tri::True); break;
    case 5: {
        const Tri freeU = TB(HasFreeUnits(it, f, carried));
        if (f.useKnown && EatWordFor(5, f.useKind, &b.eat)) {
            Tri en;
            if (b.eat.energy) en = Tri::False;   /* off in v1 (shown greyed) */
            else {
                const Tri hearts = f.hasHearts ? TB(f.hearts > 0) : Tri::Unknown;
                const Tri edible = f.hasEdible ? TB(f.edible != 0) : Tri::Unknown;
                en = TAnd(TAnd(hearts, edible), freeU);
            }
            put(kActEat, en);
        }
        put(kActHold, TAnd(freeU, c.canHold));
        break;
    }
    case 6:
        if (f.useKnown && EatWordFor(6, f.useKind, &b.eat)) put(kActEat, Tri::True);
        break;
    default: break;
    }
    return b;
}

uint32_t ActionsFor(const ItemFields& it, const ActorFacts& ai, const ActionContext& c, int carried) {
    uint32_t m = 0;
    if ((!c.inGameplay && !c.menuOpen) || it.name[0] == 0 || it.tab < 0 || it.tab > 8) return 0;
    const bool menu = !c.inGameplay && c.menuOpen;
    const bool unbroken = !TabIsGear(it.tab) || (it.hasLife && it.life > 0);   /* an unreadable Life never enables equip */

    /* equip: tabs 0-4, not equipped, ActorInfo kind known and not NotPushToPouch, durability left; arrows with the menu
       open only on the Bows page */
    if (it.tab <= 4 && !it.equipped && ai.found && ai.kindKnown && !KindIsNotPushToPouch(ai) && unbroken &&
        !(menu && it.tab == 2 && c.menuPage != 1))
        m |= kActEquip;
    /* unequip: tabs 0, 1, 3, 4, the equipped entry */
    if ((it.tab == 0 || it.tab == 1 || it.tab == 3 || it.tab == 4) && it.equipped) m |= kActUnequip;
    /* drop: tabs 0, 1, 3, kind known and not MasterSword / BrokenMasterSword / NotPushToPouch */
    if (TabIsGear(it.tab) && ai.found && ai.kindKnown && !KindIsMasterSword(ai) && !KindIsNotPushToPouch(ai)) m |= kActDrop;
    /* hold: tab 5, a free unit, room in the carry list, a record; menu-free: the 4fe flag clear; menu open: only on the
       visible Materials page (the game's own Hold through its handler) */
    if (it.tab == 5 && it.hasStock && it.stock - carried >= 1 && c.carryKnown && c.carryCount < c.carryCapacity && ai.found &&
        (menu ? c.menuPage == 4 : c.flag4fe == Tri::False))
        m |= kActHold;
    /* eat: tabs 5, 6, StockNum >= 1, a use kind of the eight, not an energy material (off). Never refused for
       health (the game asks; the item carries `confirm`). */
    if ((it.tab == 5 || it.tab == 6) && it.hasStock && it.stock >= 1 && ai.found && ai.useKnown && IsEatUseKind(ai.useKind) &&
        !StrEq(ai.useKind, "UseEnergyRecoverMaterial"))
        m |= kActEat;
    /* the game's popup: a button it greys, or one whose rule cannot be read, is not offered */
    return m & GameButtons(it, ai, c, carried).enabled;
}

EatConfirm EatConfirmFor(const ItemFields& it, int eatActionId, const ActionContext& c) {
    EatConfirm r;
    if (eatActionId != kActIdEat && eatActionId != kActIdDrink && eatActionId != kActIdUse) return r;
    if (!c.lifeOk || !c.maxOk) return r;   /* a read failed: the game makes no check */
    bool full = false, gloom = false;
    if (c.life == c.maxLife) full = true;
    else if (c.breakOk && c.life == c.maxLife - c.breakLife) gloom = true;
    if (!full && !gloom) return r;
    /* only tab 6 reads Effect.Type; tab 5 counts as None (an unread type stays None, as the game's local) */
    const bool none = it.tab != 6 || !it.hasEffectType || it.effectType == hash::None;
    if (!none) return r;
    r.need = true;
    r.variant = full ? "full" : "gloom";
    switch (eatActionId) {
    case kActIdEat:
        r.labelId = full ? 2000 : 2002;
        r.text = full ? "Your hearts are already full. Do you still want to eat this?" : "Gloom damage will not be recovered. Do you still want to eat it?";
        break;
    case kActIdUse:
        r.labelId = full ? 2001 : 2003;
        r.text = full ? "Your hearts are already full. Do you still want to use this?" : "Gloom damage will not be recovered. Do you still want to use it?";
        break;
    default:
        r.labelId = full ? 2005 : 2006;
        r.text = full ? "Your hearts are already full. Do you still want to drink this?" : "Gloom damage will not be recovered. Do you still want to drink it?";
        break;
    }
    return r;
}

int PageOfTab(int tab) {
    switch (tab) {
    case 4: return 0;
    case 1: case 2: return 1;
    case 3: return 2;
    case 0: return 3;
    case 5: return 4;
    case 6: return 5;
    case 7: return 6;
    case 8: case 11: return 7;
    default: return -1;
    }
}
bool TabOnPage(int tab, int page) { return page >= 0 && page < kPageSystem && PageOfTab(tab) == page; }
const char* PageCategory(int page) {
    static const char* const ids[9] = {"armor", "bows", "shields", "weapons", "materials", "food", "devices", "key", "system"};
    return page >= 0 && page <= kPageSystem ? ids[page] : nullptr;
}
Tri CategoryVisible(int tab, const Tri v[kPouchTabsWithPower]) {
    int a = tab, b = -1;
    if (tab == 1 || tab == 2) { a = 1; b = 2; }
    else if (tab == 8) { a = 8; b = 11; }
    else if (tab < 0 || tab > 7) return Tri::Unknown;
    const Tri x = v[a], y = b >= 0 ? v[b] : Tri::False;
    if (x == Tri::True || y == Tri::True) return Tri::True;
    if (x == Tri::False && y == Tri::False) return Tri::False;
    return Tri::Unknown;
}
int CellIndexFor(int tab, int index, int bowCap) { return tab == 2 ? bowCap + index : index; }

const char* MenuGateBlocker(const MenuGateIn& in) {
    if (in.loading == Tri::True) return "loading";
    if (in.event == Tri::True) return "in_cutscene";
    if (!in.playerOk || in.event != Tri::False || in.loading != Tri::False) return "unknown";
    if (!in.screenFound || !in.vtableOk || in.state16e != 2 || in.request16d < 0) return "in_menu";
    if (in.lock1fcc3 != Tri::False || in.popupOpen != Tri::False || in.s6c0 != Tri::False || in.s308 != Tri::False) return "in_menu";
    if (in.carryMode != Tri::False || in.takeMode != Tri::False || in.backMode != Tri::False) return "in_menu";
    if (in.recipeOpen || in.otherScreenOpen) return "in_menu";
    if (in.page < 0 || in.page > kPageSystem) return "in_menu";
    return nullptr;
}

MenuChoice MenuPathFor(uint32_t action, int tab, int page, int eatActionId, bool confirmNeeded) {
    MenuChoice c;
    const bool visible = TabOnPage(tab, page);
    switch (action) {
    case kActEquip: c.actionId = kActIdEquip; break;
    case kActUnequip: c.actionId = kActIdRemove; break;
    case kActDrop: c.actionId = kActIdDrop; break;
    case kActHold: c.actionId = kActIdHold; break;
    case kActEat: c.actionId = eatActionId; break;
    default: c.reason = "unknown"; return c;
    }
    if (action == kActHold) {
        if (tab == 5 && visible) c.path = MenuPath::Handler;
        else { c.reason = "in_menu"; c.message = kMsgCloseToHold; }
        return c;
    }
    if (tab == 2 || tab == 7 || tab == 8) {   /* arrows (and key items): only through the handler of their visible page */
        if (visible && tab == 2) c.path = MenuPath::Handler;
        else { c.reason = "in_menu"; c.message = tab == 2 ? kMsgArrowPage : nullptr; }
        return c;
    }
    if (action == kActEat) {
        if (eatActionId != kActIdEat && eatActionId != kActIdDrink && eatActionId != kActIdUse) { c.reason = "not_edible"; c.message = kMsgNotSupported; return c; }
        c.path = (visible && !confirmNeeded) ? MenuPath::Handler : MenuPath::Silent;
        return c;
    }
    c.path = visible ? MenuPath::Handler : MenuPath::Silent;
    return c;
}

int32_t PlayerVerb(int32_t at28, bool ok4c, int32_t at4c, bool* ok) {
    if (at28 == 0x11c) { *ok = ok4c; return ok4c ? at4c : 0; }
    *ok = true;
    return at28;
}
Tri IsCrouching(bool verbOk, int32_t verb, bool e50Ok, uint8_t e50) {
    if (!verbOk) return Tri::Unknown;
    if (verb != 0xc && verb != 0x3f) return Tri::False;
    if (!e50Ok) return Tri::Unknown;
    return (e50 & 0x10) ? Tri::False : Tri::True;
}
const char* HoldGateRefusal(Tri lifting, Tri crouching, Tri g1, Tri g4) {
    if (crouching == Tri::True) return kMsgStandUp;
    if (lifting != Tri::False || crouching != Tri::False || g1 != Tri::False || g4 != Tri::False) return kMsgCannotHold;
    return nullptr;
}
H2Plan H2Decide(uint32_t state, uint8_t phase, int added, int units, int lastRet, int kind, int held, int undone) {
    if (phase != 0) return {H2Act::None, state};   /* never a game call while an actor phase runs */
    switch (state) {
    case kMbPosted:
    case kMbRunning:
        if (kind == 1) {
            if (held < 0) return {H2Act::Check, kMbRunning};   /* the first call re-checks carryHeld */
            if (held == 0) return {H2Act::None, kMbDone};
        }
        if (lastRet != 0 && added < units) return {H2Act::Add, kMbRunning};
        if (added > 0) return {H2Act::Push, kMbDone};
        return {H2Act::None, kMbDone};
    case kMbCancelPosted:
        if (kind == 1) {   /* one Pouch_CarryRemoveIndex per unit this action added; Pouch_CancelCarry would end the whole carry */
            if (undone >= added) return {H2Act::None, kMbCancelDone};
            return {H2Act::Undo, undone + 1 >= added ? kMbCancelDone : kMbCancelPosted};
        }
        return {H2Act::Cancel, kMbCancelDone};
    default:
        return {H2Act::None, state};
    }
}
HoldJob HoldJobStep(uint32_t state, int fr, int frDone, bool h2Ran, int added, int pushOk, bool lifting) {
    switch (state) {
    case kMbPosted:
        return (fr >= kHoldH2Frames && !h2Ran) ? HoldJob::NoH2 : HoldJob::Wait;
    case kMbRunning:
        return fr >= kHoldStuckFrames ? HoldJob::CancelStuck : HoldJob::Wait;
    case kMbDone:
        if (lifting) return HoldJob::Lifted;
        if (added <= 0) return HoldJob::CancelNoAdd;
        if (pushOk != 1) return HoldJob::CancelNoPush;
        if (frDone >= kHoldLiftFrames) return HoldJob::CancelNoLift;
        return HoldJob::Wait;
    case kMbCancelDone:
        return HoldJob::Finish;
    default:
        return HoldJob::Wait;
    }
}

bool IsBuffOnlyDish(const ItemFields& it, int idx) {
    if (it.tab != 6 || !it.hasRecover || it.recover != 0 || !it.hasEffectType || it.effectType == hash::None) return false;
    if (idx >= 0) {
        static const int buffs[] = {1, 2, 3, 4, 8, 14, 15, 16, 17, 20, 24, 25, 26, 27, 28, 41, 43};
        for (int b : buffs) if (b == idx) return true;
        return false;
    }
    static const char* const notBuff[] = {"LifeRecover", "LifeMaxUp", "StaminaRecover", "ExStaminaMaxUp", "LifeRepair"};
    for (const char* n : notBuff) if (Murmur3Str(n) == it.effectType) return false;
    return true;
}

bool StemFromPath(const char* path, char* out, size_t cap) {
    if (!path || !out || cap == 0) return false;
    out[0] = 0;
    const char* start = path;
    for (const char* p = path; *p; p++)
        if (*p == '/' || *p == '\\') start = p + 1;
    size_t n = 0;
    while (start[n] && start[n] != '.') n++;
    if (n == 0 || n + 1 > cap) return false;
    for (size_t i = 0; i < n; i++) out[i] = start[i];
    out[n] = 0;
    return true;
}

static const char* const kWindActive[] = {"GoDungeon", "CheckTerminal", "DungeonStart", "BossBattle", "DefeatBoss", "TouchSecretStone", "Finish"};
static const char* const kFireActive[] = {"GoDungeon", "Dungeon", "StartBossBattle", "DefeatBoss", "TouchSecretStone", "Finale"};
static const char* const kZoraActive[] = {"GoToDungeonStart", "TryOneTank", "GoToBossArea", "DefeatBoss", "TouchSecretStone", "Finish"};
static const char* const kGerudoActive[] = {"DungeonStart", "DungeonBossDead", "DungeonEnd"};
static const char* const kSoulActive[] = {"Dungeon_DuringDungeonCapture", "Dungeon_Entrance", "Dungeon_BeforeBossBattle", "Dungeon_DefeatedBoss"};
#define N_(a) a, (int)(sizeof a / sizeof a[0])
const TempleInfo kTemples[kTempleCount] = {
    {"LargeDungeonWind", "Wind", 3, 0x683b1363, 0x803049e5, 0xda9d30a0, N_(kWindActive)},
    {"LargeDungeonFire", "Fire", 2, 0xeea87aec, 0xd99300b6, 0xaaf6b668, N_(kFireActive)},
    {"LargeDungeonWater", "Water", 1, 0x16c8291d, 0xe4ade3dd, 0x598c963e, N_(kZoraActive)},
    {"LargeDungeonThunder", "Electric", 4, 0xc2bf4337, 0xd5e6d859, 0xf4fc438f, N_(kGerudoActive)},
    {"LargeDungeonSoul", "Soul", 5, 0x2b47272e, 0xabe7da59, 0x400b19aa, N_(kSoulActive)},
    {"LargeDungeonHyruleCastle", "HyruleCastle", 6, 0, 0, 0, nullptr, 0},
};
#undef N_
int TempleIndex(const char* id) {
    for (int i = 0; i < kTempleCount; i++) if (StrEq(id, kTemples[i].id)) return i;
    return -1;
}
const char* TempleState(int t, bool stepOk, uint32_t h) {
    if (t < 0 || t >= kTempleCount || !kTemples[t].stepFlag || !stepOk) return nullptr;
    if (h == kStepComplete) return "complete";
    if (h == Murmur3Str("NotReady")) return "locked";
    for (int i = 0; i < kTemples[t].activeN; i++)
        if (Murmur3Str(kTemples[t].active[i]) == h) return "active";
    return "quest";
}

int PinColourFromIcon(const char* icon) {
    static const char* const names[6] = {"red", "blue", "yellow", "green", "purple", "lightblue"};
    if (!icon) return -2;
    if (StrEq(icon, "pin")) return -1;
    for (int i = 0; i < 6; i++) if (StrEq(icon, names[i])) return i;
    return -2;
}
uint32_t PinColourHash(int c) {
    static const uint32_t h[6] = {hash::PinRed, hash::PinBlue, hash::PinYellow, hash::PinGreen, hash::PinPurple, hash::PinLightBlue};
    return c >= 0 && c < 6 ? h[c] : 0;
}
int PinColourIndex(uint32_t hv) {
    for (int c = 0; c < 6; c++) if (PinColourHash(c) == hv) return c;
    return -1;
}
uint32_t StampTypeFromIcon(const char* icon) {
    static const uint32_t types[] = {hash::StampSword, hash::StampPot, hash::StampHuman, hash::StampRhombus, hash::StampHeart,
                                     hash::StampStar, hash::StampTreasureBox, hash::StampSkull, hash::StampLeaf, hash::StampOre};
    if (!icon) return 0;
    for (uint32_t t : types) if (StrEq(icon, StampIcon(t))) return t;
    return 0;
}
Layer LayerFromName(const char* n) {
    if (StrEq(n, "sky")) return Layer::Sky;
    if (StrEq(n, "surface")) return Layer::Surface;
    if (StrEq(n, "depths")) return Layer::Depths;
    return Layer::Unknown;
}
uint32_t StampLayerHash(Layer l) {
    switch (l) {
    case Layer::Sky: return hash::LayerSky;
    case Layer::Surface: return hash::LayerGround;
    case Layer::Depths: return hash::LayerUnderground;
    default: return 0;
    }
}
float PinDefaultY(Layer l) { return l == Layer::Depths ? -800.0f : (l == Layer::Sky ? 2500.0f : 0.0f); }
uint32_t LayerGameId(Layer l) { return l == Layer::Unknown ? 0xffffffffu : (uint32_t)l; }
void MarkerId(const char* prefix, int idx, char* out, size_t cap) {
    TextBuf b(out, cap);
    b.S(prefix);
    if (idx >= 0) { b.C(':'); b.I(idx); }
}

static const struct { uint32_t bit; const char* name; } kActNames[] = {
    {kActEat, "eat"}, {kActEquip, "equip"}, {kActUnequip, "unequip"}, {kActDrop, "drop"}, {kActHold, "hold"},
};
void WriteActions(JsonWriter& w, uint32_t mask) {
    w.BeginArray();
    for (const auto& a : kActNames)
        if (mask & a.bit) w.Str(a.name);
    w.EndArray();
}
void ActionList(uint32_t mask, char* out, size_t cap) {
    TextBuf b(out, cap);
    bool first = true;
    for (const auto& a : kActNames) {
        if (!(mask & a.bit)) continue;
        if (!first) b.C(',');
        b.S(a.name);
        first = false;
    }
    if (first) b.C('-');
}
uint32_t ActionBit(const char* name) {
    for (const auto& a : kActNames)
        if (StrEq(name, a.name)) return a.bit;
    return 0;
}
const char* ActionName(uint32_t bit) {
    for (const auto& a : kActNames)
        if (a.bit == bit) return a.name;
    return "?";
}

Refusal RefuseForItem(uint32_t action, const ItemFields& it, const ActionContext& c) {
    switch (action) {
    case kActEat: return {"not_edible", nullptr};
    case kActEquip: return {it.equipped ? "already_equipped" : "cannot_equip", nullptr};
    case kActUnequip: return {!it.equipped ? "not_equipped" : "cannot_equip", nullptr};
    case kActDrop: return {"cannot_drop", nullptr};
    case kActHold:
        if (c.carryKnown && c.carryCount >= c.carryCapacity) return {"hands_full", kMsgHandsFull};
        return {"unknown", nullptr};
    default: return {"unknown", nullptr};
    }
}

CarryClass ClassifyCarry(uint32_t lift, uint32_t lser, uint64_t lslot, uint32_t bser, uint64_t bslot, int mode, int n) {
    if (!LifterLifting(lift)) return CarryClass::NotLifting;
    if (bser == kNoSerial || lser != bser || lslot != bslot) return CarryClass::Other;
    return (mode == 1 && n >= 1) ? CarryClass::Held : CarryClass::Ending;
}
AddVerdict AddGate(CarryClass c, int room, Tri crouching) {
    switch (c) {
    case CarryClass::Other: return {false, "unknown", kMsgHoldingElse};
    case CarryClass::Ending: return {false, "unknown", kMsgCannotHold};
    case CarryClass::NotLifting: return {false, "unknown", kMsgCannotHold};   /* not an add: the caller takes the first-hold path before this */
    case CarryClass::Held: break;
    }
    if (room <= 0) return {false, "hands_full", kMsgHandsFull};
    if (crouching == Tri::True) return {false, "unknown", kMsgStandUp};
    return {true, nullptr, nullptr};
}
AddVerdict AddNoneAdded(int held, CarryClass nowClass) {
    if (held == 1) return {false, "hands_full", kMsgHandsFull};   /* the re-check passed, so CarryAdd refused the first unit */
    if (nowClass == CarryClass::Other) return {false, "unknown", kMsgHoldingElse};
    if (nowClass == CarryClass::NotLifting) return {false, "unknown", kMsgItemsAway};
    return {false, "unknown", kMsgCannotHold};
}
int AddUnits(int wanted, int room, int freeUnits) { return HoldUnits(wanted, room, 0, freeUnits); }
AddJob AddJobStep(uint32_t state, int fr, int frDone, bool h2Ran, int added, int pushOk, CarryClass cls, bool countRose) {
    switch (state) {
    case kMbPosted:
        return (fr >= kHoldH2Frames && !h2Ran) ? AddJob::NoH2 : AddJob::Wait;
    case kMbRunning:
        return fr >= kHoldStuckFrames ? AddJob::UndoStuck : AddJob::Wait;
    case kMbDone:
        if (added <= 0) return AddJob::NoneAdded;
        if (cls != CarryClass::Held) return AddJob::Ended;   /* the game's carry end returns the lists itself: nothing to undo */
        if (pushOk != 1) return AddJob::UndoNoPush;
        if (countRose) return AddJob::Success;
        return frDone >= kAddJudgeFrames ? AddJob::UndoNoCount : AddJob::Wait;
    case kMbCancelDone:
        return AddJob::Finish;
    default:
        return AddJob::Wait;
    }
}

int HoldUnits(int wanted, int capacity, int carried, int freeUnits) {
    int n = wanted;
    const int room = capacity - carried;
    if (n > room) n = room;
    if (n > freeUnits) n = freeUnits;
    return n < 0 ? 0 : n;
}

Recheck RecheckItem(bool found, bool sameCell, bool sameKey, uint32_t actions, uint32_t bit) {
    if (!found || !sameCell || !sameKey) return Recheck::Stale;
    return (actions & bit) ? Recheck::Ok : Recheck::Refused;
}

/* ================================================================== gates */
bool InGameplay(const GateTerms& t) {
    return t.playerOk && t.event == Tri::False && t.loading == Tri::False && t.menu == Tri::False && t.restrict == Tri::False;
}
const char* BusyReason(const GateTerms& t) {
    if (t.loading == Tri::True) return "loading";
    if (t.event == Tri::True) return "in_cutscene";
    if (t.menu == Tri::True) return "in_menu";
    if (InGameplay(t)) return nullptr;
    return "unknown";   /* restrict set, no player, or a term that could not be read */
}
bool CallsAllowed(const GateTerms& t) { return t.playerOk && t.event == Tri::False && t.loading != Tri::True; }
const uint32_t kTowerActivateFlat[kSkyviewTowers] = {0xb8fb6253, 0xd0236be5, 0x1f4b2837, 0x1f365304, 0x8da52227, 0x8462f080, 0xb0ef5321, 0xe8931088, 0x0aab3354, 0x9ee68f49, 0xb2295624, 0xfcb4ddb7, 0x71fb216e, 0xdc645a4b, 0xf6c6d844};
const uint32_t kTowerOpenFlat[kSkyviewTowers] = {0x034a2acf, 0x1b6b8850, 0x41791b8b, 0xca45e956, 0x0d153cc2, 0x1dc77e40, 0xf43e73ac, 0xdaa808e8, 0x46404d81, 0xd1b133ab, 0x0acfd32d, 0x81393e2f, 0x14763a6d, 0xd4258836, 0x436547d5};
bool TowerPointId(int nn, char* out, size_t cap) {
    if (nn < 1 || nn > kSkyviewTowers) { if (cap) out[0] = 0; return false; }
    TowerMemberName(nn, out, cap);
    return true;
}
TowerPointState TowerStateFor(Tri activated, Tri open) {
    TowerPointState s;
    s.unlocked = activated;
    if (activated == Tri::True || open == Tri::True) s.discovered = Tri::True;
    else if (activated == Tri::False && open == Tri::False) s.discovered = Tri::False;
    return s;
}
const char* GameOverReasonName(uint32_t h) {
    if (h == hash::PlayerDeath) return "PlayerDeath";
    if (h == hash::DefenseFailure) return "DefenseFailure";
    if (h == hash::OpenDoorFailure) return "OpenDoorFailure";
    return nullptr;
}
bool PrintableOnly(char* s) {
    bool clean = true;
    for (; *s; s++)
        if ((unsigned char)*s < 0x20 || (unsigned char)*s > 0x7e) { *s = '?'; clean = false; }
    return clean;
}
const char* CallsBlockedReason(const GateTerms& t) {
    if (CallsAllowed(t)) return "ok";
    if (!t.playerOk) return "noplayer";
    if (t.event == Tri::True) return "event";
    if (t.loading == Tri::True) return "loading";
    return "unknown";
}

/* ================================================================== map */
bool PlaceNameFromPath(const char* path, char* out, size_t cap) {
    if (!path || !out || cap == 0) return false;
    const char* start = path;
    for (const char* p = path; *p; p++)
        if (*p == '/') start = p + 1;
    size_t n = 0;
    while (start[n] && start[n] != '.') n++;
    if (n == 0 || n + 1 > cap) return false;
    for (size_t i = 0; i < n; i++) out[i] = start[i];
    out[n] = 0;
    return true;
}
bool StartPosName(uint32_t type, const char* place, char* out, size_t cap) {
    const char* prefix = (type == kPlaceArrivalPoint || type == kPlaceLargeDungeon) ? "StartPos_" : (type == kPlaceDungeon ? "StartPos_C" : nullptr);
    if (!prefix || !place || !out || cap == 0) return false;
    const size_t need = StrLen(prefix) + StrLen(place);
    if (need > 63 || need + 1 > cap) return false;
    TextBuf b(out, cap);
    b.S(prefix);
    b.S(place);
    return !b.bad;
}
PointState PointStateFor(uint32_t type, bool stateOk, uint32_t s, bool kcOk, uint32_t kc) {
    PointState r;
    if (!stateOk) return r;
    if (type == kPlaceArrivalPoint) {
        r.unlocked = s == hash::Open ? Tri::True : Tri::False;
        return r;
    }
    if (type == kPlaceDungeon || type == kPlaceLargeDungeon) {
        r.cleared = s == hash::Clear ? Tri::True : Tri::False;
        if (s == hash::Open || s == hash::Clear || s == hash::Enter) r.unlocked = Tri::True;
        else if (s == hash::Hidden || s == hash::Appear) r.unlocked = (kcOk && kc == hash::PointAndActiveWarp) ? Tri::True : Tri::False;
        else r.unlocked = Tri::False;
    }
    return r;
}
const char* StateName(uint32_t s) {
    switch (s) {
    case hash::Open: return "Open";
    case hash::Close: return "Close";
    case hash::Hidden: return "Hidden";
    case hash::Appear: return "Appear";
    case hash::Enter: return "Enter";
    case hash::Clear: return "Clear";
    case hash::PointAndActiveWarp: return "PointAndActiveWarp";
    default: return "?";
    }
}

void TowerMemberName(int nn, char* out, size_t cap) {
    TextBuf b(out, cap);
    b.S("Tower");
    if (nn < 10) b.C('0');
    b.I(nn);
}
void TowerRegionId(int nn, char* out, size_t cap) {
    TextBuf b(out, cap);
    b.S("rg:");
    if (nn < 10) b.C('0');
    b.I(nn);
}

const char* StampName(uint32_t t) {
    switch (t) {
    case hash::StampSword: return "Sword";
    case hash::StampPot: return "Pot";
    case hash::StampHuman: return "Human";
    case hash::StampRhombus: return "Rhombus";
    case hash::StampHeart: return "Heart";
    case hash::StampStar: return "Star";
    case hash::StampTreasureBox: return "TreasureBox";
    case hash::StampSkull: return "Skull";
    case hash::StampLeaf: return "Leaf";
    case hash::StampOre: return "Ore";
    default: return nullptr;
    }
}
const char* StampIcon(uint32_t t) {   /* the app theme's pin_stamp_<name> art, one per stamp type */
    switch (t) {
    case hash::StampSword: return "stamp_sword";
    case hash::StampPot: return "stamp_pot";
    case hash::StampHuman: return "stamp_human";
    case hash::StampRhombus: return "stamp_rhombus";
    case hash::StampHeart: return "stamp_heart";
    case hash::StampStar: return "stamp_star";
    case hash::StampTreasureBox: return "stamp_treasurebox";
    case hash::StampSkull: return "stamp_skull";
    case hash::StampLeaf: return "stamp_leaf";
    case hash::StampOre: return "stamp_ore";
    default: return "pin";
    }
}
void DecodeBud(uint64_t packed, float out[3]) {
    for (int i = 0; i < 3; i++) {
        const uint32_t field = (uint32_t)((packed >> (21 * i)) & 0x1FFFFFu);
        out[i] = ((float)field - 1048576.0f) * 5000.0f / 1048575.0f;   /* (field - 0x100000) * 5000 / 1048575 */
    }
}

/* ================================================================== travel */
Verdict TravelPrecheck(const TravelInputs& in, bool pointIndependent) {
    if (in.gameplayBlocker) return {"busy", in.gameplayBlocker, nullptr};
    if (!pointIndependent) {
        if (!in.pointKnown) return {"error", nullptr, "Unknown point."};
        if (in.unlocked == Tri::Unknown) return {"refused", "unknown", nullptr};
        if (in.unlocked == Tri::False) return {"refused", "not_unlocked", kMsgNotActivated};
    }
    if (in.safetyOk == Tri::Unknown) return {"refused", "unknown", nullptr};
    if (in.safetyOk == Tri::False) return {"refused", "cannot_warp_here", kMsgNoTravel};
    if (in.warpPending == Tri::Unknown) return {"refused", "unknown", nullptr};
    if (in.warpPending == Tri::True) return {"busy", nullptr, nullptr};
    return {nullptr, nullptr, nullptr};
}

/* ================================================================== JSON sections */
void WritePlayer(JsonWriter& w, const PlayerOut& p) {
    w.Key("player");
    w.BeginObject();
    w.KFloat("x", p.x, 1);
    w.KFloat("y", p.y, 1);
    w.KFloat("z", p.z, 1);
    w.KInt("facing", p.facing);
    if (p.layer) w.KStr("layer", p.layer);
    w.KBool("interior", p.interior);
    if (p.interior && p.place[0]) w.KStr("place", p.place);
    w.EndObject();
}

void WriteStatus(JsonWriter& w, const StatusOut& s) {
    w.Key("status");
    w.BeginObject();
    if (s.hasHearts) w.KInt("hearts", s.hearts);
    if (s.hasHeartsMax) w.KInt("heartsMax", s.heartsMax);
    if (s.hasBroken) w.KInt("heartsBroken", s.broken);
    if (s.hasExtraHearts) w.KInt("extraHearts", s.extraHearts);
    if (s.hasStamina) w.KFloat("stamina", s.stamina, 3);
    if (s.hasStaminaMax) w.KFloat("staminaMax", s.staminaMax, 3);
    if (s.hasExtraStamina) w.KFloat("extraStamina", s.extraStamina, 3);
    if (s.hasRupees) w.KInt("rupees", s.rupees);
    w.KBool("inCombat", false);
    w.KBool("canWarp", s.canWarp);
    w.KBool("busy", s.busy);
    w.EndObject();
}

void WriteLabels(JsonWriter& w, const Buttons& b) {
    static const struct { uint32_t bit; const char* name; const char* word; int id; } kWords[] = {
        {kActEquip, "equip", "Equip", kLabelEquip}, {kActUnequip, "unequip", "Remove", kLabelRemove},
        {kActDrop, "drop", "Drop", kLabelDrop}, {kActHold, "hold", "Hold", kLabelHold},
    };
    if (!b.shown) return;
    w.Key("labels");
    w.BeginObject();
    if ((b.shown & kActEat) && b.eat.word) w.KStr("eat", b.eat.word);
    for (const auto& k : kWords) if (b.shown & k.bit) w.KStr(k.name, k.word);
    w.EndObject();
    w.Key("labelIds");
    w.BeginObject();
    if ((b.shown & kActEat) && b.eat.word) w.KInt("eat", b.eat.labelId);
    for (const auto& k : kWords) if (b.shown & k.bit) w.KInt(k.name, k.id);
    w.EndObject();
    if (b.greyed) {
        w.Key("greyed");
        WriteActions(w, b.greyed);
    }
}

void WriteItem(JsonWriter& w, const ItemFields& it, const char* key, uint32_t actions, const char* effectName, const ItemUi* ui) {
    w.BeginObject();
    w.KStr("key", key);
    /* "name" is left out on purpose: the app's service fills the display name from items.json by the internal name in
       the key, and keeps a sent name (which would show the internal name). */
    w.KStr("category", CategoryFor(it.tab));
    w.KInt("count", ItemCount(it));
    if (TabIsGear(it.tab) && it.hasLife) {
        w.Key("durability");
        w.BeginObject();
        w.KInt("value", it.life);   /* game units */
        if (it.hasExtraLife) w.KInt("extra", it.extraLife);
        w.EndObject();
    }
    if ((TabIsGear(it.tab) || it.tab == 2) && it.hasFuse && it.fuseName[0]) {
        w.Key("fused");
        w.BeginObject();
        w.KStr("name", it.fuseName);
        w.EndObject();
    }
    if (TabIsGear(it.tab) && it.hasEffectType && it.effectType != hash::None) {
        w.Key("modifier");
        w.BeginObject();
        w.KStr("kind", ModifierKind(it.effectType));
        if (it.hasEffectValue) w.KInt("value", it.effectValue);
        w.KInt("typeHash", it.effectType);
        w.EndObject();
    }
    if (it.tab == 6) {
        const bool buff = it.hasEffectType && it.effectType != hash::None;
        if (buff) {
            w.Key("effect");
            w.BeginObject();
            w.KStr("kind", effectName && effectName[0] ? EffectKindFromName(effectName) : EffectKindFromHash(it.effectType));
            if (it.hasEffectValue) w.KInt("value", it.effectValue);
            if (it.hasEffectTime) w.KInt("duration", it.effectTime);
            if (it.hasEffectLevel) w.KInt("level", it.effectLevel);
            w.KInt("typeHash", it.effectType);
            if (effectName && effectName[0]) w.KStr("typeName", effectName);
            w.EndObject();
        } else if (it.hasRecover && it.recover > 0) {
            w.Key("effect");
            w.BeginObject();
            w.KStr("kind", "hearts");
            w.KInt("value", it.recover);
            w.KInt("duration", 0);
            w.EndObject();
        }
        if (it.hasRecover) w.KInt("recover", it.recover);   /* quarter hearts; also set when a buff takes the effect slot */
    }
    if (it.tab == 4) {
        if (it.hasLevel) w.KInt("level", it.level);
        if (it.hasDye) w.KInt("dye", it.dye);
    }
    w.KBool("equipped", it.equipped);
    w.Key("actions");
    WriteActions(w, actions);
    if (ui) {
        WriteLabels(w, ui->buttons);
        if (ui->confirm.need && (ui->buttons.shown & kActEat)) {   /* the game would ask; the app asks first */
            w.KBool("confirm", true);
            w.KStr("confirmText", ui->confirm.text);
            w.KInt("confirmLabel", ui->confirm.labelId);
        }
    }
    w.EndObject();
}

void WritePoint(JsonWriter& w, const PointOut& p) {
    w.BeginObject();
    w.KStr("id", p.id);
    if (p.type) w.KStr("type", p.type);
    if (p.unlocked != Tri::Unknown) w.KBool("unlocked", p.unlocked == Tri::True);
    if (p.discovered != Tri::Unknown) w.KBool("discovered", p.discovered == Tri::True);
    if (!p.omitTravel) w.KBool("travel", p.travel);
    if (p.cleared != Tri::Unknown) w.KBool("cleared", p.cleared == Tri::True);
    if (p.state) w.KStr("state", p.state);
    if (p.map != Tri::Unknown) w.KBool("map", p.map == Tri::True);
    w.EndObject();
}
void WritePin(JsonWriter& w, const PinOut& p) {
    w.BeginObject();
    w.KStr("id", p.id);
    w.KStr("icon", p.icon);
    if (p.hasKind) w.KInt("kind", p.kind);
    w.KFloat("x", p.x, 1);
    if (p.hasY) w.KFloat("y", p.y, 1);
    w.KFloat("z", p.z, 1);
    if (p.layer) w.KStr("layer", p.layer);
    if (p.fixed) w.KBool("fixed", true);
    w.EndObject();
}
void WriteMarker(JsonWriter& w, const MarkerOut& m) {
    w.BeginObject();
    w.KInt("index", m.index);
    w.KFloat("x", m.x, 1);
    w.KFloat("y", m.y, 1);
    w.KFloat("z", m.z, 1);
    w.EndObject();
}
void WriteBud(JsonWriter& w, const BudOut& b) {
    w.BeginObject();
    w.KFloat("x", b.x, 0);
    w.KFloat("y", b.y, 0);
    w.KFloat("z", b.z, 0);
    w.EndObject();
}
void WriteRegion(JsonWriter& w, int nn, bool revealed) {
    char id[8];
    TowerRegionId(nn, id, sizeof id);
    w.BeginObject();
    w.KStr("id", id);
    w.KBool("revealed", revealed);
    w.EndObject();
}

void PinId(uint32_t kind, float x, float z, char* out, size_t cap) {
    TextBuf b(out, cap);
    b.S("pin:");
    b.H(kind);
    b.C(':');
    b.I(RoundF(x));
    b.C(':');
    b.I(RoundF(z));
}
static const char* const kStepNames[kMainQuestStepCount] = {
    "NotReady", "Ready", "GetZonauMajic", "GoToAlterAfterGetRR", "WarpToCaveOfAwake", "GoToBackToGolemInTemple", "GoToBackOfTempleOfTimeAfterWD",
    "LookingForZelda", "GoToDeepHole", "DefeatMonsterArmy", "DefeatGanon1", "DefeatGanon2", "DefeatBlackDragon", "CatchZelda", "Complete"};
int MainQuestStepIndex(uint32_t h) {
    for (int i = 0; i < kMainQuestStepCount; i++) if (Murmur3Str(kStepNames[i]) == h) return i;
    return -1;
}
const char* MainQuestStepName(uint32_t h) {
    const int i = MainQuestStepIndex(h);
    return i < 0 ? nullptr : kStepNames[i];
}
const char* PinIconName(uint32_t h) {
    switch (h) {
    case hash::PinRed: return "red";
    case hash::PinBlue: return "blue";
    case hash::PinYellow: return "yellow";
    case hash::PinGreen: return "green";
    case hash::PinPurple: return "purple";
    case hash::PinLightBlue: return "lightblue";
    default: return "pin";
    }
}
const char* StampLayerName(uint32_t h) {
    switch (h) {
    case hash::LayerSky: return "Sky";
    case hash::LayerGround: return "Ground";
    case hash::LayerUnderground: return "Underground";
    default: return nullptr;
    }
}
void MedallionId(int32_t index, float x, float z, char* out, size_t cap) {
    TextBuf b(out, cap);
    b.S("medallion:");
    b.I(index);
    b.C(':');
    b.I(RoundF(x));
    b.C(':');
    b.I(RoundF(z));
}
void StampId(const char* name, float x, float z, char* out, size_t cap) {
    TextBuf b(out, cap);
    b.S("stamp:");
    b.S(name);
    b.C(':');
    b.I(RoundF(x));
    b.C(':');
    b.I(RoundF(z));
}

}  // namespace totkcmp
