#include "HeatVisionManager.h"

#include "DismemberingFrameworkAPI.h"
#include "Settings.h"

namespace HeatVision
{
	namespace
	{
		// Skyrim world scale: ~70 units per meter => 0.70 units per centimeter
		constexpr float kCmToSkyrim = 0.70f;
		constexpr auto kCastVisualHold = std::chrono::milliseconds(225);
		constexpr auto kCastMatchWindow = std::chrono::seconds(1);
		constexpr float kRibbonLength = 1024.0f;  // Matches the rigid mesh in nifgen.

		struct BeamUpdateHook
		{
			static void thunk(RE::BeamProjectile* a_projectile, float a_delta)
			{
				func(a_projectile, a_delta);
				if (a_projectile) {
					Manager::GetSingleton().OnBeamUpdate(a_projectile);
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

		struct PlayerUpdateHook
		{
			static void thunk(RE::PlayerCharacter* a_player, float a_delta)
			{
				func(a_player, a_delta);
				Manager::GetSingleton().QueueBeamUpdate();
			}

			static inline REL::Relocation<decltype(thunk)> func;

			static void Install()
			{
				REL::Relocation<std::uintptr_t> vtbl{ RE::PlayerCharacter::VTABLE[0] };
				func = vtbl.write_vfunc(REL::Relocate(0xAD, 0xAD, 0xAF), thunk);
				logger::info("Hooked RE::PlayerCharacter::Update (VR/SE/AE)");
			}
		};

		RE::NiPoint3 NormalizeOr(const RE::NiPoint3& a_v, const RE::NiPoint3& a_fallback)
		{
			const float len = a_v.Length();
			if (std::isfinite(len) && len > 1e-4f) {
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
			auto& effectProp = geom->GetGeometryRuntimeData().shaderProperty;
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
		PlayerUpdateHook::Install();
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
				events->AddEventSink<RE::TESSpellCastEvent>(this);
			}
			if (auto* ui = RE::UI::GetSingleton()) {
				ui->AddEventSink<RE::MenuOpenCloseEvent>(this);
			}
			_eventsRegistered = true;
		}
	}

	void Manager::OnGameLoaded()
	{
		OnGameUnloading();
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

	void Manager::OnGameUnloading()
	{
		{
			std::scoped_lock lock(_beamMutex);
			_beamFrame.reset();
			_lastPlayerCast = {};
			_beamActive = false;
		}
		if (_beamModel && _beamModel->parent) {
			_beamModel->parent->DetachChild(_beamModel.get());
		}
		_beamVisuals = nullptr;
		_beamModel.reset();
		_beamModelUnavailable = false;
		_loggedBeamPose = false;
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

	void Manager::OnBeamUpdate(RE::BeamProjectile* a_projectile)
	{
		if (!_proj || a_projectile->GetProjectileBase() != _proj) {
			return;
		}

		auto& runtime = a_projectile->GetProjectileRuntimeData();
		const auto shooter = runtime.shooter.get();
		auto* player = RE::PlayerCharacter::GetSingleton();
		if (!player || (shooter && shooter.get() != player)) {
			return;
		}

		std::optional<RE::NiPoint3> hit;
		for (const auto* impact : runtime.impacts) {
			if (impact && std::isfinite(impact->desiredTargetLoc.Length())) {
				hit = impact->desiredTargetLoc;
				break;
			}
		}

		const auto origin = a_projectile->GetPosition();
		const auto now = std::chrono::steady_clock::now();
		{
			std::scoped_lock lock(_beamMutex);
			// An instant cast may have already dropped its shooter handle by this update.
			if (!shooter && now - _lastPlayerCast > kCastMatchWindow) {
				return;
			}
			RE::NiTransform aim;
			if (auto* root = a_projectile->Get3D()) {
				aim.rotate = root->world.rotate;
			}
			if (runtime.linearVelocity.SqrLength() > 1e-4f) {
				aim.rotate = BuildBeamBasis(runtime.linearVelocity, GetColumn(aim.rotate, 2));
			}
			aim.translate = origin;
			_beamFrame = BeamFrame{ aim, hit, runtime.castingSource, runtime.livingTime, now };
			_beamActive = true;
		}

		TrackBeamImpacts(a_projectile, origin, hit.value_or(origin + runtime.linearVelocity));
		QueueBeamUpdate();
	}

	void Manager::QueueBeamUpdate()
	{
		if (!_beamActive || _beamTaskQueued.exchange(true)) {
			return;
		}
		SKSE::GetTaskInterface()->AddTask([] {
			auto& manager = Manager::GetSingleton();
			if (auto* player = RE::PlayerCharacter::GetSingleton()) {
				manager.UpdateCameraBeam(*player);
			}
			manager._beamTaskQueued = false;
		});
	}

	void Manager::UpdateCameraBeam(RE::PlayerCharacter& a_player)
	{
		std::optional<BeamFrame> frame;
		{
			std::scoped_lock lock(_beamMutex);
			const auto now = std::chrono::steady_clock::now();
			if (_beamFrame && now - _beamFrame->updated <= kCastVisualHold) {
				frame = _beamFrame;
			} else if (now - _lastPlayerCast <= kCastVisualHold) {
				frame.emplace();
				frame->source = RE::MagicSystem::CastingSource::kInstant;
				frame->updated = _lastPlayerCast;
			} else {
				_beamFrame.reset();
				_beamActive = false;
			}
		}

		const auto* vrNodes = a_player.GetVRNodeData();
		const auto* spellOrigin = vrNodes ? vrNodes->SpellOrigin.get() : nullptr;
		auto* spellParent = spellOrigin ? spellOrigin->parent : nullptr;
		const auto* cell = a_player.GetParentCell();
		const auto* cellData = cell ? cell->GetRuntimeData().loadedData : nullptr;
		auto* scene = spellParent ? spellParent : (cellData ? cellData->cell3D.get() : nullptr);
		if (!scene) {
			scene = RE::Main::WorldRootNode();
		}
		if (!frame || !scene || scene->world.scale <= 1e-4f) {
			if (_beamVisuals) {
				_beamVisuals->SetAppCulled(true);
			}
			return;
		}

		const bool isVR = REL::Module::IsVR();
		const auto* hmd = vrNodes ? vrNodes->HmdNode.get() : nullptr;
		auto* camera = RE::PlayerCamera::GetSingleton();
		const auto* cameraRoot = camera ? camera->cameraRoot.get() : nullptr;
		RE::NiTransform pose = frame->aim;
		if (isVR || frame->source == RE::MagicSystem::CastingSource::kInstant) {
			if (hmd) {
				pose = hmd->world;
			} else if (cameraRoot) {
				pose = cameraRoot->world;
			} else {
				RE::NiPoint3 forward;
				static_cast<RE::Actor&>(a_player).GetEyeVector(pose.translate, forward, true);
				pose.rotate = BuildBeamBasis(forward, RE::NiPoint3{ 0.0f, 0.0f, 1.0f });
			}
		}
		pose.scale = 1.0f;
		bool eyeCast = isVR || (frame->source != RE::MagicSystem::CastingSource::kLeftHand &&
		                       frame->source != RE::MagicSystem::CastingSource::kRightHand);
		if (!isVR && cameraRoot) {
			const auto distance = pose.translate.GetDistance(cameraRoot->world.translate);
			const auto radius = Settings::GetSingleton().headCastDetectRadiusCm * kCmToSkyrim;
			eyeCast = eyeCast || distance <= radius * 0.5f;
			if (eyeCast && distance <= radius) {
				pose.translate = cameraRoot->world.translate;
			}
		}

		if (!_beamModel) {
			if (_beamModelUnavailable) {
				return;
			}
			constexpr auto mesh = "Magic\\HeatVisionVR\\HeatVisionBeam.nif";
			RE::NiPointer<RE::NiNode> model;
			const auto result = RE::BSModelDB::Demand(mesh, model, {});
			if (result == RE::BSResource::ErrorCode::kBusy) {
				return;
			}
			if (result != RE::BSResource::ErrorCode::kNone || !model) {
				logger::error("Could not load camera beam mesh {} (code {}).", mesh, static_cast<int>(result));
				_beamModelUnavailable = true;
				return;
			}
			if (auto* clone = model->Clone()) {
				RE::NiPointer<RE::NiObject> keepAlive{ clone };
				if (auto* node = netimmerse_cast<RE::NiNode*>(clone)) {
					_beamModel.reset(node);
					_beamVisuals = node->GetObjectByName(RE::BSFixedString("HeatVisionVisuals"));
				}
			}
			if (!_beamVisuals || !_beamVisuals->GetObjectByName(RE::BSFixedString("LeftBeam")) ||
				!_beamVisuals->GetObjectByName(RE::BSFixedString("RightBeam"))) {
				logger::error("Camera beam mesh {} is missing the left or right ribbon pivot.", mesh);
				_beamVisuals = nullptr;
				_beamModel.reset();
				_beamModelUnavailable = true;
				return;
			}
		}

		if (_beamModel->parent != scene) {
			if (_beamModel->parent) {
				_beamModel->parent->DetachChild(_beamModel.get());
			}
			scene->AttachChild(_beamModel.get(), true);
		}
		if (!_loggedBeamPose) {
			const auto* branch = spellParent ? "VR spell" : (cellData ? "loaded cell" : "world");
			logger::info("Rendering Heat Vision using the {} pose in the {} scene.",
				hmd ? "player HMD" : (isVR ? "VR camera fallback" : "player cast"), branch);
			_loggedBeamPose = true;
		}

		// Keep the mesh in the rendered world, with its entire root following the casting pose.
		_beamModel->local = scene->world.Invert() * pose;
		UpdateBeamGeometry(*_beamVisuals, pose, *frame, eyeCast);
		RE::NiUpdateData update{};
		_beamModel->Update(update);
	}

	void Manager::UpdateBeamGeometry(
		RE::NiAVObject& a_visuals,
		const RE::NiTransform& a_pose,
		const BeamFrame& a_frame,
		bool a_eyeCast)
	{
		const auto& cfg = Settings::GetSingleton();
		const float halfSpacing = (a_eyeCast ? cfg.eyeSpacingCm : cfg.handSpacingCm) * kCmToSkyrim * 0.5f;
		const float forwardOffset = (a_eyeCast ? cfg.eyeForwardOffsetCm : cfg.handForwardOffsetCm) * kCmToSkyrim;
		const float verticalOffset = a_eyeCast ? cfg.eyeVerticalOffsetCm * kCmToSkyrim : 0.0f;
		const float thickness = a_eyeCast ? cfg.eyeBeamThickness : cfg.handBeamThickness;
		const RE::NiPoint3 center{ 0.0f, forwardOffset, verticalOffset };
		const RE::NiPoint3 separation{ halfSpacing, 0.0f, 0.0f };
		const RE::NiPoint3 up{ 0.0f, 0.0f, 1.0f };

		const RE::NiPoint3 forwardEnd{ 0.0f, cfg.range, verticalOffset };
		const auto toLocal = a_pose.Invert();
		const auto hit = a_frame.hit ? toLocal * *a_frame.hit : forwardEnd;
		const bool hitAhead = a_frame.hit && hit.y > center.y;
		const auto end = hitAhead ? hit : forwardEnd;

		const auto placeBeam = [&](const char* name, const RE::NiPoint3& start, const RE::NiPoint3& finish) {
			auto* beam = a_visuals.GetObjectByName(RE::BSFixedString(name));
			if (!beam) {
				return;
			}
			const auto offset = finish - start;
			auto rotation = BuildBeamBasis(offset, up);
			const float stretch = offset.Length() / kRibbonLength;
			// Stretch only along the ribbon axis so distance does not change the eye-beam width.
			for (auto& row : rotation.entry) {
				row[0] *= thickness;
				row[1] *= stretch;
				row[2] *= thickness;
			}
			beam->local.translate = start;
			beam->local.rotate = rotation;
		};

		placeBeam("LeftBeam", center - separation, hitAhead ? end : end - separation);
		placeBeam("RightBeam", center + separation, hitAhead ? end : end + separation);

		const float pulse = 1.0f + cfg.pulseAmount * std::sin(a_frame.pulseTime * cfg.pulseSpeed);
		UpdateBeamVisuals(&a_visuals, pulse);
		a_visuals.SetAppCulled(false);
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
		const RE::TESSpellCastEvent* a_event,
		RE::BSTEventSource<RE::TESSpellCastEvent>*)
	{
		if (_spell && a_event && a_event->spell == _spell->GetFormID() &&
			a_event->object.get() == RE::PlayerCharacter::GetSingleton()) {
			{
				std::scoped_lock lock(_beamMutex);
				_lastPlayerCast = std::chrono::steady_clock::now();
				_beamActive = true;
			}
			QueueBeamUpdate();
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
