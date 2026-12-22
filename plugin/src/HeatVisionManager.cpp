#include "HeatVisionManager.h"

#include "DismemberingFrameworkAPI.h"
#include "Settings.h"

namespace HeatVision
{
	namespace
	{
		// Skyrim world scale: ~70 units per meter => 0.70 units per centimeter
		constexpr float kCmToSkyrim = 0.70f;

		struct BeamUpdateHook
		{
			static void thunk(RE::BeamProjectile* a_projectile, float a_delta)
			{
				func(a_projectile, a_delta);
				if (a_projectile) {
					Manager::GetSingleton().OnBeamUpdate(a_projectile, a_delta);
				}
			}

			static inline REL::Relocation<decltype(thunk)> func;

			static void Install()
			{
				REL::Relocation<std::uintptr_t> vtbl{ RE::BeamProjectile::VTABLE[0] };
				// Projectile::UpdateImpl vtable slot: 0xAB on SE/AE, 0xAC on VR
				func = vtbl.write_vfunc(REL::Relocate(0xAB, 0xAB, 0xAC), thunk);
				logger::info("Hooked RE::BeamProjectile::UpdateImpl (VR/SE/AE)");
			}
		};

		RE::NiPoint3 NormalizeOr(const RE::NiPoint3& a_v, const RE::NiPoint3& a_fallback)
		{
			const float len = a_v.Length();
			if (len > 1e-4f) {
				return a_v / len;
			}
			return a_fallback;
		}

		// Build an orthonormal NiMatrix3 whose +Y column points along a_forward.
		RE::NiMatrix3 BuildBeamBasis(const RE::NiPoint3& a_forward, const RE::NiPoint3& a_upHint)
		{
			const RE::NiPoint3 fwd = NormalizeOr(a_forward, RE::NiPoint3{ 0.0f, 1.0f, 0.0f });
			RE::NiPoint3       upRef = a_upHint;
			if (std::abs(fwd.Dot(upRef)) > 0.98f) {
				upRef = RE::NiPoint3{ 1.0f, 0.0f, 0.0f };
			}
			const RE::NiPoint3 right = NormalizeOr(fwd.Cross(upRef), RE::NiPoint3{ 1.0f, 0.0f, 0.0f });
			const RE::NiPoint3 up = NormalizeOr(right.Cross(fwd), RE::NiPoint3{ 0.0f, 0.0f, 1.0f });

			RE::NiMatrix3 m{};
			// Column 0 = Right (+X), Column 1 = Forward (+Y), Column 2 = Up (+Z)
			m.entry[0][0] = right.x;
			m.entry[1][0] = right.y;
			m.entry[2][0] = right.z;

			m.entry[0][1] = fwd.x;
			m.entry[1][1] = fwd.y;
			m.entry[2][1] = fwd.z;

			m.entry[0][2] = up.x;
			m.entry[1][2] = up.y;
			m.entry[2][2] = up.z;
			return m;
		}

		RE::NiPoint3 GetColumn(const RE::NiMatrix3& a_m, std::size_t a_col)
		{
			return RE::NiPoint3{ a_m.entry[0][a_col], a_m.entry[1][a_col], a_m.entry[2][a_col] };
		}

		void ApplyColorToShape(
			RE::NiAVObject* a_root,
			const char*     a_shapeName,
			float           a_r,
			float           a_g,
			float           a_b,
			float           a_a,
			float           a_scale)
		{
			if (!a_root) {
				return;
			}
			auto* obj = a_root->GetObjectByName(RE::BSFixedString(a_shapeName));
			auto* geom = obj ? obj->AsGeometry() : nullptr;
			if (!geom) {
				return;
			}
			auto& effectProp = geom->GetGeometryRuntimeData().properties[RE::BSGeometry::States::kEffect];
			auto* effectShader = netimmerse_cast<RE::BSEffectShaderProperty*>(effectProp.get());
			if (!effectShader) {
				return;
			}
			if (auto* mat = effectShader->GetMaterial()) {
				mat->baseColor.red = a_r;
				mat->baseColor.green = a_g;
				mat->baseColor.blue = a_b;
				mat->baseColor.alpha = a_a;
				mat->baseColorScale = a_scale;
			}
		}
	}

	Manager& Manager::GetSingleton()
	{
		static Manager instance;
		return instance;
	}

	void Manager::InstallHooks()
	{
		BeamUpdateHook::Install();
	}

	void Manager::OnDataLoaded()
	{
		auto* dh = RE::TESDataHandler::GetSingleton();
		if (!dh) {
			logger::error("TESDataHandler unavailable at kDataLoaded.");
			return;
		}

		_proj = dh->LookupForm<RE::BGSProjectile>(kLocalProjID, kPluginName);
		_mgef = dh->LookupForm<RE::EffectSetting>(kLocalMgefID, kPluginName);
		_spell = dh->LookupForm<RE::SpellItem>(kLocalSpelID, kPluginName);

		if (!_proj || !_mgef || !_spell) {
			logger::error(
				"Failed to resolve forms from {} (proj={}, mgef={}, spell={}). Make sure the ESL plugin is enabled!",
				kPluginName, _proj != nullptr, _mgef != nullptr, _spell != nullptr);
			return;
		}

		logger::info(
			"Resolved Heat Vision forms: PROJ={:08X}, MGEF={:08X}, SPEL={:08X}",
			_proj->GetFormID(), _mgef->GetFormID(), _spell->GetFormID());

		WireVanillaAudio();
		ApplyRuntimeSpellSettings();

		if (!_eventsRegistered) {
			if (auto* events = RE::ScriptEventSourceHolder::GetSingleton()) {
				events->AddEventSink<RE::TESDeathEvent>(this);
			}
			if (auto* ui = RE::UI::GetSingleton()) {
				ui->AddEventSink<RE::MenuOpenCloseEvent>(this);
			}
			_eventsRegistered = true;
		}
	}

	void Manager::OnGameLoaded()
	{
		{
			std::scoped_lock lock(_hitMutex);
			_recentHits.clear();
			_corpseCooldowns.clear();
			_deathHandled.clear();
		}

		Settings::GetSingleton().ReloadIfModified();
		ApplyRuntimeSpellSettings();
		EnsureDFAPI();
		GrantSpellIfNeeded();
	}

	void Manager::EnsureDFAPI()
	{
		if (_dfChecked && _dfAvailable) {
			return;
		}
		_dfChecked = true;
		_dfAvailable = DismemberingFrameworkAPI::LoadAPI();
		if (_dfAvailable) {
			logger::info(
				"Connected to Dismembering Framework API (version 0x{:06X}).",
				DismemberingFrameworkAPI::g_API->GetVersion());
		} else {
			logger::info("Dismembering Framework API not detected; Heat Vision will run without DF dismemberment.");
		}
	}

	void Manager::WireVanillaAudio()
	{
		if (!Settings::GetSingleton().copyVanillaSounds || !_proj || !_mgef) {
			return;
		}
		auto* lightningStorm = RE::TESForm::LookupByID<RE::SpellItem>(kVanillaLightningStormSpel);
		if (!lightningStorm || lightningStorm->effects.empty()) {
			return;
		}
		auto* lsEffect = lightningStorm->effects.front();
		auto* lsMgef = lsEffect ? lsEffect->baseEffect : nullptr;
		if (!lsMgef) {
			return;
		}

		// Copy beam active loop sound from vanilla Lightning Storm projectile
		if (auto* lsProj = lsMgef->data.projectileBase) {
			if (!_proj->data.activeSoundLoop && lsProj->data.activeSoundLoop) {
				_proj->data.activeSoundLoop = lsProj->data.activeSoundLoop;
			}
		}

		// Copy MGEF sound entries if our effect currently has none
		if (_mgef->effectSounds.empty() && !lsMgef->effectSounds.empty()) {
			_mgef->effectSounds = lsMgef->effectSounds;
		}
		logger::info("Wired vanilla Lightning Storm audio onto Heat Vision.");
	}

	void Manager::ApplyRuntimeSpellSettings()
	{
		if (!_proj || !_mgef || !_spell) {
			return;
		}
		const auto& cfg = Settings::GetSingleton();

		_proj->data.range = cfg.range;
		_spell->data.range = cfg.range;
		_spell->data.costOverride = static_cast<std::int32_t>(std::lround(cfg.magickaCostPerSecond));
		_spell->data.flags.set(RE::SpellItem::SpellFlag::kCostOverride);

		if (!_spell->effects.empty() && _spell->effects.front()) {
			_spell->effects.front()->effectItem.magnitude = cfg.damagePerSecond;
		}
	}

	void Manager::GrantSpellIfNeeded()
	{
		if (!_spell || !Settings::GetSingleton().autoGrantOnSpawn) {
			return;
		}
		auto* player = RE::PlayerCharacter::GetSingleton();
		if (!player) {
			return;
		}
		if (!player->HasSpell(_spell)) {
			player->AddSpell(_spell);
			logger::info("Granted 'Heat Vision' spell to player on spawn.");
		}
	}

	RE::TESObjectWEAP* Manager::ResolveSlicingWeapon() const
	{
		const auto& wt = Settings::GetSingleton().weaponType;
		RE::FormID  fid = kVanillaIronSword;
		if (wt == "TwoHandSword") {
			fid = kVanillaIronGreatsword;
		} else if (wt == "OneHandAxe") {
			fid = kVanillaIronWarAxe;
		} else if (wt == "TwoHandAxe") {
			fid = kVanillaIronBattleaxe;
		} else if (wt == "Dagger") {
			fid = kVanillaIronDagger;
		}
		return RE::TESForm::LookupByID<RE::TESObjectWEAP>(fid);
	}

	void Manager::OnBeamUpdate(RE::BeamProjectile* a_projectile, float a_delta)
	{
		if (!_proj || !a_projectile) {
			return;
		}
		if (a_projectile->GetProjectileBase() != _proj) {
			return;
		}

		_elapsedTime += a_delta;
		UpdateBeamGeometry(a_projectile, a_delta);
	}

	void Manager::UpdateBeamGeometry(RE::BeamProjectile* a_projectile, float /*a_delta*/)
	{
		auto* root = a_projectile->Get3D();
		if (!root) {
			return;
		}

		const auto& cfg = Settings::GetSingleton();
		auto&       runtime = a_projectile->GetProjectileRuntimeData();

		const RE::NiPoint3 projOrigin = a_projectile->GetPosition();
		const RE::NiPoint3 projRight = NormalizeOr(GetColumn(root->world.rotate, 0), RE::NiPoint3{ 1.0f, 0.0f, 0.0f });
		const RE::NiPoint3 projFwd = NormalizeOr(GetColumn(root->world.rotate, 1), RE::NiPoint3{ 0.0f, 1.0f, 0.0f });
		const RE::NiPoint3 projUp = NormalizeOr(GetColumn(root->world.rotate, 2), RE::NiPoint3{ 0.0f, 0.0f, 1.0f });

		// Determine world-space beam termination point (impact point or BeamEnd node or max range)
		RE::NiPoint3 endWorld = projOrigin + projFwd * cfg.range;
		if (!runtime.impacts.empty() && runtime.impacts.front()) {
			endWorld = runtime.impacts.front()->desiredTargetLoc;
		} else if (auto* beamEnd = root->GetObjectByName(RE::BSFixedString("BeamEnd"))) {
			if (beamEnd->world.translate.GetDistance(projOrigin) > 1.0f) {
				endWorld = beamEnd->world.translate;
			}
		}

		// Record any actor impacts for Dismembering Framework slicing
		TrackBeamImpacts(a_projectile, projOrigin, endWorld);

		// Determine whether this cast is from the head (VRIK gesture) or from a hand
		auto* shooterRef = runtime.shooter.get().get();
		auto* player = RE::PlayerCharacter::GetSingleton();
		const bool isPlayer = (player && shooterRef == player);

		bool isHeadCast = (runtime.castingSource != RE::MagicSystem::CastingSource::kLeftHand &&
		                   runtime.castingSource != RE::MagicSystem::CastingSource::kRightHand);

		RE::NiPoint3 baseOrigin = projOrigin;
		RE::NiPoint3 basisRight = projRight;
		RE::NiPoint3 basisUp = projUp;
		RE::NiPoint3 basisFwd = NormalizeOr(endWorld - projOrigin, projFwd);

		if (isPlayer) {
			RE::NiPoint3 headPos = projOrigin;
			bool         hasHeadPos = false;

			if (auto* cam = RE::PlayerCamera::GetSingleton(); cam && cam->cameraRoot) {
				headPos = cam->cameraRoot->world.translate;
				hasHeadPos = true;
			} else if (auto* headNode = player->GetNodeByName(RE::BSFixedString("NPC Head [Head]"))) {
				headPos = headNode->world.translate;
				hasHeadPos = true;
			}

			if (hasHeadPos) {
				const float distToHead = projOrigin.GetDistance(headPos);
				const float detectRadiusUnits = cfg.headCastDetectRadiusCm * kCmToSkyrim;
				// If VRIK fires from near the head even via a hand slot, still treat it as eye-beams
				if (!isHeadCast && distToHead <= detectRadiusUnits * 0.5f) {
					isHeadCast = true;
				}
				if (isHeadCast && distToHead <= detectRadiusUnits) {
					baseOrigin = headPos;
				}
			}
		}

		// Compute twin beam world-space start points
		RE::NiPoint3 leftStartWorld{};
		RE::NiPoint3 rightStartWorld{};
		float        thickness = 1.0f;

		if (isHeadCast) {
			const float halfSpacing = (cfg.eyeSpacingCm * 0.5f) * kCmToSkyrim;
			const float vertOffset = cfg.eyeVerticalOffsetCm * kCmToSkyrim;
			const float fwdOffset = cfg.eyeForwardOffsetCm * kCmToSkyrim;
			const RE::NiPoint3 eyeCenter = baseOrigin + basisUp * vertOffset + basisFwd * fwdOffset;

			leftStartWorld = eyeCenter - basisRight * halfSpacing;
			rightStartWorld = eyeCenter + basisRight * halfSpacing;
			thickness = cfg.eyeBeamThickness;
		} else {
			const float halfSpacing = (cfg.handSpacingCm * 0.5f) * kCmToSkyrim;
			const float fwdOffset = cfg.handForwardOffsetCm * kCmToSkyrim;
			const RE::NiPoint3 handCenter = baseOrigin + basisFwd * fwdOffset;

			leftStartWorld = handCenter - basisRight * halfSpacing;
			rightStartWorld = handCenter + basisRight * halfSpacing;
			thickness = cfg.handBeamThickness;
		}

		// Convert world points into root-local space so NiSkinInstance stretches cleanly
		const float         invScale = (root->world.scale > 1e-4f) ? (1.0f / root->world.scale) : 1.0f;
		const RE::NiMatrix3 invRootRot = root->world.rotate.Transpose();
		const auto          toLocal = [&](const RE::NiPoint3& a_worldPt) -> RE::NiPoint3 {
            return (invRootRot * (a_worldPt - root->world.translate)) * invScale;
		};

		const RE::NiPoint3 leftStartLocal = toLocal(leftStartWorld);
		const RE::NiPoint3 rightStartLocal = toLocal(rightStartWorld);
		const RE::NiPoint3 endLocal = toLocal(endWorld);
		const RE::NiPoint3 localUpHint = NormalizeOr(invRootRot * basisUp, RE::NiPoint3{ 0.0f, 0.0f, 1.0f });

		const auto updateBonePair = [&](const char* a_startName, const char* a_endName, const RE::NiPoint3& a_startL) {
			auto* startNode = root->GetObjectByName(RE::BSFixedString(a_startName));
			auto* endNode = root->GetObjectByName(RE::BSFixedString(a_endName));
			if (!startNode || !endNode) {
				return;
			}
			const RE::NiPoint3  dirLocal = NormalizeOr(endLocal - a_startL, RE::NiPoint3{ 0.0f, 1.0f, 0.0f });
			const RE::NiMatrix3 rotLocal = BuildBeamBasis(dirLocal, localUpHint);

			startNode->local.translate = a_startL;
			startNode->local.rotate = rotLocal;
			startNode->local.scale = thickness;

			endNode->local.translate = endLocal;
			endNode->local.rotate = rotLocal;
			endNode->local.scale = thickness;

			RE::NiUpdateData upd{};
			startNode->Update(upd);
			endNode->Update(upd);
		};

		updateBonePair("LeftStart", "LeftEnd", leftStartLocal);
		updateBonePair("RightStart", "RightEnd", rightStartLocal);

		const float pulse = 1.0f + cfg.pulseAmount * std::sin(_elapsedTime * cfg.pulseSpeed);
		UpdateBeamVisuals(root, pulse);
	}

	void Manager::UpdateBeamVisuals(RE::NiAVObject* a_root, float a_pulseFactor)
	{
		const auto& cfg = Settings::GetSingleton();
		const float coreScale = cfg.coreIntensity * a_pulseFactor;
		const float glowScale = cfg.glowIntensity * a_pulseFactor;

		ApplyColorToShape(a_root, "LeftBeamCore", cfg.coreRed, cfg.coreGreen, cfg.coreBlue, cfg.coreAlpha, coreScale);
		ApplyColorToShape(a_root, "RightBeamCore", cfg.coreRed, cfg.coreGreen, cfg.coreBlue, cfg.coreAlpha, coreScale);
		ApplyColorToShape(a_root, "LeftBeamGlow", cfg.glowRed, cfg.glowGreen, cfg.glowBlue, cfg.glowAlpha, glowScale);
		ApplyColorToShape(a_root, "RightBeamGlow", cfg.glowRed, cfg.glowGreen, cfg.glowBlue, cfg.glowAlpha, glowScale);
	}

	void Manager::TrackBeamImpacts(
		RE::BeamProjectile* a_projectile,
		const RE::NiPoint3& a_origin,
		const RE::NiPoint3& a_end)
	{
		const auto& cfg = Settings::GetSingleton();
		if (!cfg.enableDismemberment) {
			return;
		}

		auto&       runtime = a_projectile->GetProjectileRuntimeData();
		const auto  now = std::chrono::steady_clock::now();
		const auto* player = RE::PlayerCharacter::GetSingleton();
		const auto  beamDir = NormalizeOr(a_end - a_origin, RE::NiPoint3{ 0.0f, 1.0f, 0.0f });

		for (auto* impact : runtime.impacts) {
			if (!impact) {
				continue;
			}
			auto  refPtr = impact->collidee.get();
			auto* actor = refPtr ? refPtr->As<RE::Actor>() : nullptr;
			if (!actor || actor == player) {
				continue;
			}

			const RE::NiPoint3 hitPos = impact->desiredTargetLoc;
			const RE::FormID   fid = actor->GetFormID();

			{
				std::scoped_lock lock(_hitMutex);
				_recentHits[fid] = HitRecord{ hitPos, beamDir, now };
			}

			// Optional corpse slicing when sweeping Heat Vision across an already-dead body
			if (actor->IsDead() && cfg.allowCorpseSlicing && _dfAvailable) {
				bool shouldSlice = false;
				{
					std::scoped_lock lock(_hitMutex);
					auto             it = _corpseCooldowns.find(fid);
					if (it == _corpseCooldowns.end() ||
						std::chrono::duration<float>(now - it->second).count() >= cfg.corpseSliceCooldownSec) {
						_corpseCooldowns[fid] = now;
						shouldSlice = true;
					}
				}
				if (shouldSlice) {
					TriggerDismember(actor, hitPos, beamDir, true);
				}
			}
		}
	}

	void Manager::TriggerDismember(
		RE::Actor*          a_target,
		const RE::NiPoint3& a_hitPos,
		const RE::NiPoint3& a_hitDir,
		bool                a_isCorpseSlice)
	{
		if (!a_target || !_dfAvailable || !DismemberingFrameworkAPI::g_API) {
			return;
		}

		const auto& cfg = Settings::GetSingleton();
		if (!cfg.enableDismemberment) {
			return;
		}

		auto* player = RE::PlayerCharacter::GetSingleton();
		auto* slicingWeapon = ResolveSlicingWeapon();

		RE::HitData hitData{};
		hitData.target = a_target->GetHandle();
		hitData.aggressor = player ? player->GetHandle() : RE::ActorHandle();
		hitData.weapon = slicingWeapon;
		hitData.hitPosition = a_hitPos;
		hitData.hitDirection = a_hitDir;

		const float curHP = a_target->AsActorValueOwner()
			? a_target->AsActorValueOwner()->GetActorValue(RE::ActorValue::kHealth)
			: 0.0f;
		hitData.totalDamage = std::max(cfg.damagePerSecond, curHP + 25.0f);
		if (!a_isCorpseSlice) {
			hitData.flags.set(RE::HitData::Flag::kFatal);
			hitData.flags.set(RE::HitData::Flag::kPowerAttack);
		}

		DismemberingFrameworkAPI::DismembermentParams params{};
		params.forceExecution = cfg.forceDismember;
		params.specificNode = "";  // Let DF pick the exact limb/head closest to hitPosition!
		params.ignoreArmorClass = cfg.ignoreHeavyArmor;
		params.noLimbImpulse = false;
		params.noSoundEffect = !cfg.playDismemberSound;
		params.noPlayerEffect = !cfg.playPlayerSlowMo || a_isCorpseSlice;
		params.hitData = &hitData;

		DismemberingFrameworkAPI::g_API->Dismember(
			a_target,
			RE::BSFixedString(""),
			player,
			slicingWeapon,
			&params);
	}

	RE::BSEventNotifyControl Manager::ProcessEvent(
		const RE::TESDeathEvent* a_event,
		RE::BSTEventSource<RE::TESDeathEvent>*)
	{
		if (!a_event || !a_event->actorDying) {
			return RE::BSEventNotifyControl::kContinue;
		}
		if (!Settings::GetSingleton().enableDismemberment || !_dfAvailable) {
			return RE::BSEventNotifyControl::kContinue;
		}

		auto* target = a_event->actorDying->As<RE::Actor>();
		if (!target || target->IsPlayerRef()) {
			return RE::BSEventNotifyControl::kContinue;
		}

		const RE::FormID fid = target->GetFormID();
		const auto       now = std::chrono::steady_clock::now();
		HitRecord        cached{};
		bool             found = false;

		{
			std::scoped_lock lock(_hitMutex);
			if (_deathHandled.contains(fid)) {
				if (a_event->dead) {
					_deathHandled.erase(fid);
				}
				return RE::BSEventNotifyControl::kContinue;
			}

			auto it = _recentHits.find(fid);
			if (it != _recentHits.end()) {
				const float age = std::chrono::duration<float>(now - it->second.timestamp).count();
				if (age <= Settings::GetSingleton().lethalWindowSec) {
					cached = it->second;
					found = true;
					_deathHandled.insert(fid);
				}
				_recentHits.erase(it);
			}
		}

		if (found) {
			const bool isAlreadyDead = a_event->dead;
			SKSE::GetTaskInterface()->AddTask([fid, cached, isAlreadyDead]() {
				if (auto* actor = RE::TESForm::LookupByID<RE::Actor>(fid)) {
					Manager::GetSingleton().TriggerDismember(
						actor, cached.hitPosition, cached.hitDirection, isAlreadyDead);
				}
			});
		}

		return RE::BSEventNotifyControl::kContinue;
	}

	RE::BSEventNotifyControl Manager::ProcessEvent(
		const RE::MenuOpenCloseEvent* a_event,
		RE::BSTEventSource<RE::MenuOpenCloseEvent>*)
	{
		if (a_event && !a_event->opening) {
			if (Settings::GetSingleton().ReloadIfModified()) {
				ApplyRuntimeSpellSettings();
			}
		}
		return RE::BSEventNotifyControl::kContinue;
	}
}
