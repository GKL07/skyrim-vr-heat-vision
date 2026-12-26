#pragma once

#include "BeamChannel.h"
#include <optional>

namespace HeatVision
{
	class Manager final :
		public RE::BSTEventSink<RE::TESDeathEvent>,
		public RE::BSTEventSink<RE::TESSpellCastEvent>,
		public RE::BSTEventSink<RE::TESMagicEffectApplyEvent>,
		public RE::BSTEventSink<RE::MenuOpenCloseEvent>
	{
	public:
		static Manager& GetSingleton();

		void InstallHooks();
		void OnDataLoaded();
		void OnGameLoaded();
		void OnGameUnloading();
		void ApplyRuntimeSpellSettings();

		void QueueBeamUpdate(float a_delta);

		RE::BSEventNotifyControl ProcessEvent(
			const RE::TESMagicEffectApplyEvent* a_event,
			RE::BSTEventSource<RE::TESMagicEffectApplyEvent>* a_source) override;

		// RE::BSTEventSink<RE::TESDeathEvent>
		RE::BSEventNotifyControl ProcessEvent(
			const RE::TESDeathEvent*        a_event,
			RE::BSTEventSource<RE::TESDeathEvent>* a_source) override;

		RE::BSEventNotifyControl ProcessEvent(
			const RE::TESSpellCastEvent* a_event,
			RE::BSTEventSource<RE::TESSpellCastEvent>* a_source) override;

		// RE::BSTEventSink<RE::MenuOpenCloseEvent>
		RE::BSEventNotifyControl ProcessEvent(
			const RE::MenuOpenCloseEvent*        a_event,
			RE::BSTEventSource<RE::MenuOpenCloseEvent>* a_source) override;

	private:
		struct HitRecord
		{
			RE::NiPoint3                          hitPosition{};
			RE::NiPoint3                          hitDirection{};
			bool                                  strong{};
			std::chrono::steady_clock::time_point timestamp{};
		};

		struct Variant
		{
			RE::SpellItem* toggle{};
			RE::SpellItem* pulse{};
			RE::BGSProjectile* projectile{};
		};

		void EnsureDFAPI();
		void GrantSpellIfNeeded();
		void QueueToggle(Mode a_mode);
		void StopBeam();
		void UpdateCameraBeam(RE::PlayerCharacter& a_player, float a_delta);
		void UpdateBeamGeometry(RE::NiAVObject& a_visuals, const RE::NiTransform& a_pose, std::optional<RE::NiPoint3> a_hit);
		void UpdateBeamVisuals(RE::NiAVObject* a_root, float a_pulseFactor);
		void FirePulse(RE::Actor& a_player, RE::bhkWorld& a_world, const RE::NiPoint3& a_origin,
			const RE::NiPoint3& a_direction, const Variant& a_variant);
		void TrackHit(RE::Actor& a_target, const HitRecord& a_record, bool a_corpse);
		void TriggerDismember(RE::Actor* a_target, const HitRecord& a_hit, bool a_isCorpseSlice);
		RE::TESObjectWEAP* ResolveSlicingWeapon() const;

		static constexpr const char* kPluginName = "SkyrimVRHeatVision.esp";
		// Vanilla Skyrim.esm reference FormIDs
		static constexpr RE::FormID kVanillaLightningStormSpel = 0x0007E8E5;
		static constexpr RE::FormID kVanillaIronSword          = 0x00012EB7;
		static constexpr RE::FormID kVanillaIronGreatsword     = 0x0001359D;
		static constexpr RE::FormID kVanillaIronWarAxe         = 0x00013790;
		static constexpr RE::FormID kVanillaIronBattleaxe      = 0x00013980;
		static constexpr RE::FormID kVanillaIronDagger         = 0x0001397E;

		Variant _normal;
		Variant _strong;
		RE::BGSSoundDescriptorForm* _loopSound{};
		RE::BSSoundHandle _sound;
		float _stormForce{ 8.0f };

		bool  _dfAvailable{ false };
		bool  _dfChecked{ false };
		bool  _eventsRegistered{ false };

		BeamChannel _channel;
		std::atomic_uint _generation{};
		std::optional<RE::NiPoint3> _impact;
		std::chrono::steady_clock::time_point _impactTime{};
		std::atomic_bool _beamActive{ false };
		std::atomic_bool _beamTaskQueued{ false };
		RE::NiPointer<RE::NiNode> _beamModel;
		RE::NiAVObject* _beamVisuals{ nullptr };  // Owned by _beamModel.
		bool _beamModelUnavailable{ false };
		bool _loggedBeamPose{ false };
		bool _loggedTrace{};
		bool _loggedDamage{};
		std::unordered_map<RE::FormID, BeamChannel::Clock::time_point> _lastStagger;

		std::mutex _hitMutex;
		std::unordered_map<RE::FormID, HitRecord>                             _recentHits;
		std::unordered_map<RE::FormID, std::chrono::steady_clock::time_point> _corpseCooldowns;
		std::unordered_set<RE::FormID>                                        _deathHandled;
	};
}
