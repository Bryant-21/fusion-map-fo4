#pragma once

#include <REL/Relocation.h>

namespace fo76mm::ids {
    inline constexpr REL::VariantID LocalMapInit{433445, 2224093};
    inline constexpr REL::VariantID LocalMapDestroy{1277377, 2194684};
    inline constexpr REL::VariantID LocalMapSetRotation{972949, 2194680};
    inline constexpr REL::VariantID LocalMapSetMinFrustum{773115, 2194682};
    inline constexpr REL::VariantID LocalMapSetExtents{600273, 2194681};
    inline constexpr REL::VariantID LocalMapSetInitialPosition{1066266, 2194679};
    inline constexpr REL::VariantID LocalMapLoadedAreaExtents{274773, 2224091};
    inline constexpr REL::VariantID LocalMapFogEnabled{819616, 2661507};
    inline constexpr REL::VariantID LocalMapSetupFogOfWar{859982, 2194686};
    // LocalMapRenderer::Render's per-cell `AccumulateSceneFunctor::operator()` (land, statics, portals, multibounds).
    // OG 1.10.163 1DF940, NG 1.11.221 372BF0.
    inline constexpr REL::VariantID LocalMapAccumulateCell{63649, 2194693};
    // JobListManager::WaitForThreads(): Main::OnIdle, its only caller, waits here after Main::Swap for the frame's job thread.
    // OG 1.10.163 CBCFA0, AE 1.11.240 BD51C0.
    inline constexpr REL::VariantID JobListWaitForThreads{790315, 2227538};
    // BGSSaveLoadManager::BufferSceneScreenShot(): copies the scene for the next save's picture. OG 1.10.163 CF1130,
    // NG 1.10.984 B7C3D0, AE 1.11.240 BFE8E0.
    inline constexpr REL::VariantID BufferSceneScreenShot{1234898, 2228079};
    inline constexpr REL::VariantID HUDDataModelSingleton{910584, 2694613, 4801904};
    inline constexpr REL::VariantID NiTextureCreateEmpty{1255534, 2270138};
    inline constexpr REL::VariantID RendererCreateEmptyTexture{1024513, 2276912};
    inline constexpr REL::VariantID ExternalTextureSetTexture{119731, 2287494};
    // PlayerCharacter::CanFastTravel(markerId, BSString& failureMessage): the Pip-Boy map's own checks
    // (hostiles, alarm, health damage, script block, overencumbered, in air, cell). OG 1.10.163 E9C730, NG 1.11.221 D57C60.
    inline constexpr REL::VariantID PlayerCanFastTravel{82743, 2232916};
    // PlayerCharacter::GetCanTravelToDestByFlyingMount(handle): the vertibird rule CanFastTravel applies to a Pip-Boy
    // marker id. OG 1.10.163 EBAA70, AE 1.11.240 D783A0.
    inline constexpr REL::VariantID PlayerCanTravelByFlyingMount{151746, 2233227};
    // The Papyrus native Actor.SetAllowFlying(vm, stackID, actor, allow, ...). OG 1.10.163 138A790, AE 1.11.240 10FABE0.
    inline constexpr REL::VariantID ActorSetAllowFlying{1437748, 2251637};
    // PlayerCamera::Force1stPerson / Force3rdPerson (Game.ForceFirstPerson / ForceThirdPerson).
    // OG 1.10.163 124A230 / 124A520, AE 1.11.240 1026AE0 / 1026DD0.
    inline constexpr REL::VariantID PlayerCameraForce1stPerson{110083, 2248340};
    inline constexpr REL::VariantID PlayerCameraForce3rdPerson{162201, 2248348};
    // MapMarker::GetTrackingRef(ObjectRefHandle* out, const ObjectRefHandle* target, const TeleportPath*, scope (0 world,
    // 1 local), validatePath): the ref the Pip-Boy map marks for a quest target. OG 1.10.163 AF8790, AE 1.11.240 A482A0.
    inline constexpr REL::VariantID MapMarkerGetTrackingRef{616987, 2222688};
    // TESQuestTarget::REF_DATA::GetReference(ObjectRefHandle* out, allowPickUpActor). OG 1.10.163 5FAF50, AE 1.11.240 6841B0.
    inline constexpr REL::VariantID QuestTargetGetReference{1237673, 2208083};
    // Actor::GetFactionFightReaction(Actor*) -> FIGHT_REACTION. OG 1.10.163 DA2FB0, AE 1.11.240 C8E360 (same body in both).
    inline constexpr REL::VariantID ActorGetFactionFightReaction{1417088, 2230089};
    // InventoryUserUIUtils::IsValidItem(const BGSInventoryItem&, stackIndex): whether the container menu lists a stack.
    // OG 1.10.163 AED530, AE 1.11.240 A40ED0.
    inline constexpr REL::VariantID InventoryIsValidItem{1567424, 2222621};
    // Actor::GetWalkSpeed. OG 1.10.163 D97B30, AE 1.11.240 C82CF0.
    inline constexpr REL::VariantID ActorGetWalkSpeed{108143, 2230019};
    // The door search PlayerCharacter::HandlePositionPlayerRequest times a fast travel with: Pathing's instance,
    // Pathing::MakePathingLocation(BSPathingLocation* out, TESObjectREFR*), Pathing::BuildTeleportDoorPath,
    // ~BSPathingLocation, PathingLockData(const ActorHandle*, bool) and its destructor.
    // OG 1.10.163 data 58CD038, 768620, 76AB60, 24891C0, 779CF0, 779DB0;
    // AE 1.11.240 data 30E54A0, 794610, 796DC0, 1DF0410, 7A0E20, 7A0F40.
    inline constexpr REL::VariantID PathingSingleton{358426, 2688746, 4796010};
    inline constexpr REL::VariantID PathingMakeLocation{689281, 2212578};
    inline constexpr REL::VariantID PathingBuildTeleportDoorPath{1112543, 2212598};
    inline constexpr REL::VariantID PathingLocationDestroy{983101, 2300638};
    inline constexpr REL::VariantID PathingLockDataCreate{708780, 2212778};
    inline constexpr REL::VariantID PathingLockDataDestroy{1226715, 2212779};
    // WorldCameraMode: Skyrim's world-map mode, still in FO4 with no callers (docs/re/skyrim_world_map.md in the
    // toolkit). OG 1.10.163 840C60 / 840E60 / 840E00 / 841230, data 5A592B3;
    // AE 1.11.240 8354D0 / 835760 / 835700 / 835B90, data 326DA53 (bodies checked by disassembly).
    inline constexpr REL::VariantID WorldMapDoImmediateTransition{727257, 2214954};
    inline constexpr REL::VariantID WorldMapDoCameraMoveTransition{526713, 2214956};
    inline constexpr REL::VariantID WorldMapUndoImmediateTransition{1058505, 2214955};
    inline constexpr REL::VariantID WorldMapDetermineMapWorld{392016, 2214960};
    inline constexpr REL::VariantID WorldMapInMapMode{1289129, 2693721, 4801013};
    // IAnimationGraphManagerHolder::UpdateAnimationGraphManager(this, const BSAnimationUpdateData&) -> updated.
    // OG 1.10.163 81CF50, AE 1.11.240 818C80.
    inline constexpr REL::VariantID UpdateAnimationGraphManager{1492656, 2214536};
    // Precipitation::FlushAll(this): takes the current and last rain or snow out of the scene and releases them.
    // OG 1.10.163 649A70, AE 1.11.240 6B81D0.
    inline constexpr REL::VariantID PrecipitationFlushAll{258883, 2208821};
    // TESImageSpaceModifier::bEnable, read by Main::OnIdle_UpdateImageSpace before applying each active modifier.
    // OG 1.10.163 36E95E8, AE 1.11.240 2EE3F70 (both read at that site).
    inline constexpr REL::VariantID ImageSpaceModifiersEnabled{209788, 2661740};
    // BGSTerrainNode::RefreshSettings: copies the INI LOD settings, [MapMenu] uLockedTerrainLOD / uLockedObjectMapLOD
    // among them, into BGSTerrainNode::Settings, which map mode's SetMapMode / LeaveMapMode read. OG 1.10.163 7C7070,
    // AE 1.11.240 7DC0B0.
    inline constexpr REL::VariantID TerrainNodeRefreshSettings{18053, 2213671};
    // BGSTerrainManager::Update(this, const NiPoint3* view, const UPDATE_TYPE* type, bool exteriorPreload): the LOD
    // update; the per-frame job (JobListManager::UpdatePartialBGSTerrainManager) passes the camera position.
    // OG 1.10.163 7C1800, AE 1.11.240 7D6D50.
    inline constexpr REL::VariantID TerrainManagerUpdate{1011681, 2213602};
    // BGSTerrainManager::bLockedUpdates (bool): Update returns at once while it is set; DoCameraMoveTransition clears it.
    // OG 1.10.163 data 5A54484, AE 1.11.240 data 3269194.
    inline constexpr REL::VariantID TerrainLockedUpdates{96918, 2693288, 4800580};
    // TES::UpdateMultiBoundVisibility (RE::ID::TES) calls BGSTerrainManager::RecomputeQuickCullData
    // (RE::ID::BGSTerrainManager) with a 5-byte call at this offset: OG 1.10.163 FE4E7, AE 1.11.240 2D78B7.
    inline constexpr std::ptrdiff_t QuickCullCallOG = 0x3B7;
    inline constexpr std::ptrdiff_t QuickCullCallAE = 0x3C7;
    // BGSTerrainManager::SetMapMode(this, bool). OG 1.10.163 7C2970, AE 1.11.240 7D8030.
    inline constexpr REL::VariantID TerrainManagerSetMapMode{6961, 2213618};
    // BSShaderManager::SetLoadedRange(const RECT*): the area LOD is clipped around. OG 1.10.163 27D6EF0, AE 1.11.240 2183680.
    inline constexpr REL::VariantID SetLoadedRange{864616, 2316561};
    // BSSubIndexTriShape::bDisableSegmentedTriShapes (bool), written by BGSTerrainManager::SetMapMode.
    // OG 1.10.163 data 609A008, AE 1.11.240 data 38DF4B8.
    inline constexpr REL::VariantID DisableSegmentedTriShapes{257594, 2704306};
    // BSShaderAccumulator::bSimpleWaterMode (bool): DoImmediateTransition sets it right after flagging the water
    // reflection cube map, and no undo clears it. OG 1.10.163 data 6723030, AE 1.11.240 data 3E5F510.
    inline constexpr REL::VariantID SimpleWaterMode{1424912, 2712787};
    // BGSLocation::GetLinkedLocations(BGSKeyword&, BSTArray<BSTTuple<uint, uint>>&): every location pair linked by the keyword.
    inline constexpr REL::VariantID LocationGetLinkedLocations{63721, 2199665};
    // PlayerCharacter::HandlePositionPlayerRequest calls PlayerCharacter::FastTravel(marker, PLAYER_TARGET_LOC&), its only caller,
    // with a 5-byte call at this offset: OG 1.10.163 E9B725 in E9AC60, AE 1.11.221/1.11.240 +0x9FD (1.11.240 D56D2D).
    inline constexpr REL::VariantID HandlePositionPlayerRequest{146861, 2232905};
    inline constexpr REL::VariantID PlayerFastTravel{746423, 2232917};
    inline constexpr std::ptrdiff_t FastTravelCallOG = 0xAC5;
    inline constexpr std::ptrdiff_t FastTravelCallAE = 0x9FD;
}
