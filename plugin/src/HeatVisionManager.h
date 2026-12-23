#pragma once

#include <optional>

namespace HeatVision
{
	class Manager final :
		public RE::BSTEventSink<RE::TESDeathEvent>,
		public RE::BSTEventSink<RE::TESSpellCastEvent>,
		public RE::BSTEventSink<RE::MenuOpenCloseEvent>
	{
	public:
		static Manager& GetSingleton();

		void InstallHooks();
		void OnDataLoaded();
		void OnGameLoaded();
		void OnGameUnloading();
		void ApplyRuntimeSpellSettings();

		// Called every frame from hooked BeamProjectile::UpdateImpl
		void OnBeamUpdate(RE::BeamProjectile* a_projectile);
		void QueueBeamUpdate();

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
			std::chrono::steady_clock::time_point timestamp{};
		};

		struct BeamFrame
		{
			RE::NiTransform aim;
			std::optional<RE::NiPoint3> hit;
			RE::MagicSystem::CastingSource source;
			float pulseTime;
			std::chrono::steady_clock::time_point updated;
		};

		void EnsureDFAPI();
		void WireVanillaAudio();
		void GrantSpellIfNeeded();
		void UpdateCameraBeam(RE::PlayerCharacter& a_player);
		void UpdateBeamGeometry(
			RE::NiAVObject& a_visuals,
			const RE::NiTransform& a_pose,
			const BeamFrame& a_frame,
			bool a_eyeCast);
		void UpdateBeamVisuals(RE::NiAVObject* a_root, float a_pulseFactor);
		void TrackBeamImpacts(RE::BeamProjectile* a_projectile, const RE::NiPoint3& a_origin, const RE::NiPoint3& a_end);
		void TriggerDismember(RE::Actor* a_target, const RE::NiPoint3& a_hitPos, const RE::NiPoint3& a_hitDir, bool a_isCorpseSlice);
		RE::TESObjectWEAP* ResolveSlicingWeapon() const;

		static constexpr const char* kPluginName = "SkyrimVRHeatVision.esp";
		static constexpr RE::FormID  kLocalProjID = 0x800;
		static constexpr RE::FormID  kLocalMgefID = 0x801;
		static constexpr RE::FormID  kLocalSpelID = 0x802;

		// Vanilla Skyrim.esm reference FormIDs
		static constexpr RE::FormID kVanillaLightningStormSpel = 0x0007E8E5;
		static constexpr RE::FormID kVanillaIronSword          = 0x00012EB7;
		static constexpr RE::FormID kVanillaIronGreatsword     = 0x0001359D;
		static constexpr RE::FormID kVanillaIronWarAxe         = 0x00013790;
		static constexpr RE::FormID kVanillaIronBattleaxe      = 0x00013980;
		static constexpr RE::FormID kVanillaIronDagger         = 0x0001397E;

		RE::BGSProjectile* _proj{ nullptr };
		RE::EffectSetting* _mgef{ nullptr };
		RE::SpellItem*     _spell{ nullptr };

		bool  _dfAvailable{ false };
		bool  _dfChecked{ false };
		bool  _eventsRegistered{ false };

		std::mutex _beamMutex;
		std::optional<BeamFrame> _beamFrame;
		std::chrono::steady_clock::time_point _lastPlayerCast{};
		std::atomic_bool _beamActive{ false };
		std::atomic_bool _beamTaskQueued{ false };
		RE::NiPointer<RE::NiNode> _beamModel;
		RE::NiAVObject* _beamVisuals{ nullptr };  // Owned by _beamModel.
		bool _beamModelUnavailable{ false };
		bool _loggedBeamPose{ false };

		std::mutex _hitMutex;
		std::unordered_map<RE::FormID, HitRecord>                             _recentHits;
		std::unordered_map<RE::FormID, std::chrono::steady_clock::time_point> _corpseCooldowns;
		std::unordered_set<RE::FormID>                                        _deathHandled;
	};
}
