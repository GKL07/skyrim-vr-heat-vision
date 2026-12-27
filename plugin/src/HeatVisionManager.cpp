#include "HeatVisionManager.h"

#include "BeamCombat.h"
#include "DismemberingFrameworkAPI.h"
#include "Settings.h"

namespace HeatVision
{
	namespace
	{
		// Skyrim world scale: ~70 units per meter => 0.70 units per centimeter
		constexpr float kCmToSkyrim = 0.70f;
		constexpr float kRibbonLength = 1024.0f;  // Matches the rigid mesh in nifgen.

		struct PlayerUpdateHook
		{
			static void thunk(RE::PlayerCharacter* a_player, float a_delta)
			{
				func(a_player, a_delta);
				Manager::GetSingleton().QueueBeamUpdate(a_delta);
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
			float           a_scale,
			float           a_scroll = 0.0f)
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
				if (a_scroll != 0.0f) {
					for (auto& offset : mat->texCoordOffset) {
						offset.y = std::fmod(a_scroll, 1.0f);
					}
				}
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
		PlayerUpdateHook::Install();
	}

	void Manager::OnDataLoaded()
	{
		auto* dh = RE::TESDataHandler::GetSingleton();
		if (!dh) {
			logger::error("TESDataHandler unavailable at kDataLoaded.");
			return;
		}

		const auto resolve = [&](RE::FormID toggle, RE::FormID pulse, RE::FormID projectile) {
			return Variant{ dh->LookupForm<RE::SpellItem>(toggle, kPluginName),
				dh->LookupForm<RE::SpellItem>(pulse, kPluginName),
				dh->LookupForm<RE::BGSProjectile>(projectile, kPluginName) };
		};
		_normal = resolve(0x802, 0x806, 0x800);
		_strong = resolve(0x803, 0x809, 0x807);
		const auto valid = [](const Variant& v) {
			return v.toggle && v.pulse && v.projectile &&
			       !v.toggle->effects.empty() && v.toggle->effects.front() && v.toggle->effects.front()->baseEffect &&
			       !v.pulse->effects.empty() && v.pulse->effects.front() && v.pulse->effects.front()->baseEffect &&
			       v.pulse->effects.front()->baseEffect->data.projectileBase == v.projectile;
		};
		if (!valid(_normal) || !valid(_strong)) {
			_normal = _strong = {};
			logger::error("Missing Heat Vision toggle or pulse forms. Install the matching ESP and DLL.");
			return;
		}

		if (auto* storm = RE::TESForm::LookupByID<RE::SpellItem>(kVanillaLightningStormSpel)) {
			for (const auto* effect : storm->effects) {
				auto* base = effect ? effect->baseEffect : nullptr;
				auto* proj = base ? base->data.projectileBase : nullptr;
				if (!proj || !proj->IsBeam()) {
					continue;
				}
				if (std::isfinite(proj->data.force) && proj->data.force > 0.0f) {
					_stormForce = proj->data.force;
				} else {
					logger::warn("Lightning Storm has no positive force. Using reference force 8.");
				}
				_loopSound = proj->data.activeSoundLoop;
				for (const auto& entry : base->effectSounds) {
					if (!_loopSound && entry.id == RE::MagicSystem::SoundID::kCastLoop) {
						_loopSound = entry.sound;
					}
				}
				break;
			}
		}
		ApplyRuntimeSpellSettings();

		if (!_eventsRegistered) {
			if (auto* events = RE::ScriptEventSourceHolder::GetSingleton()) {
				events->AddEventSink<RE::TESDeathEvent>(this);
				events->AddEventSink<RE::TESSpellCastEvent>(this);
				events->AddEventSink<RE::TESMagicEffectApplyEvent>(this);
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
		++_generation;
		StopBeam();
		_channel = {};
		_lastStagger.clear();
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

	void Manager::ApplyRuntimeSpellSettings()
	{
		if (!_normal.toggle || !_strong.toggle) {
			return;
		}
		const auto& cfg = Settings::GetSingleton();
		const auto tune = [&](const Variant& variant, float dps, float force) {
			variant.projectile->data.range = cfg.range;
			variant.projectile->data.force = force;
			variant.pulse->data.range = cfg.range;
			variant.pulse->effects.front()->effectItem.magnitude = dps * BeamChannel::interval;
		};
		tune(_normal, cfg.damagePerSecond, cfg.impactForce);
		tune(_strong, cfg.strongDamagePerSecond, _stormForce * cfg.strongForceFraction);
		logger::info("Heat Vision / Overdrive projectile forces: {} / {} (Storm reference {}).",
			_normal.projectile->data.force, _strong.projectile->data.force, _stormForce);
	}

	void Manager::GrantSpellIfNeeded()
	{
		auto* player = RE::PlayerCharacter::GetSingleton();
		if (!player || !Settings::GetSingleton().autoGrantOnSpawn) {
			return;
		}
		for (auto* spell : { _normal.toggle, _strong.toggle }) {
			if (spell && !player->HasSpell(spell)) {
				player->AddSpell(spell);
				logger::info("Granted {}.", spell->GetName());
			}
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

	void Manager::QueueToggle(Mode a_mode)
	{
		const auto now = BeamChannel::Clock::now();
		SKSE::GetTaskInterface()->AddTask([this, a_mode, now, generation = _generation.load()] {
			if (generation != _generation || !_channel.Toggle(a_mode, now)) {
				return;
			}
			if (_channel.mode == Mode::off) {
				StopBeam();
				return;
			}
			_impact.reset();
			_loggedTrace = false;
			_loggedDamage = false;
			_beamActive = true;
			logger::info("Heat Vision toggled on: {}.", a_mode == Mode::strong ? "Overdrive" : "normal");
		});
	}

	void Manager::StopBeam()
	{
		if (_beamActive.exchange(false)) {
			logger::info("Heat Vision off.");
		}
		_channel.mode = Mode::off;
		if (_beamVisuals) {
			_beamVisuals->SetAppCulled(true);
		}
		if (_sound.soundID != RE::BSSoundHandle::kInvalidID) {
			_sound.Stop();
			_sound = RE::BSSoundHandle{};
		}
	}

	void Manager::QueueBeamUpdate(float a_delta)
	{
		if (!_beamActive || _beamTaskQueued.exchange(true)) {
			return;
		}
		SKSE::GetTaskInterface()->AddTask([this, a_delta, generation = _generation.load()] {
			_beamTaskQueued = false;
			if (generation == _generation && _beamActive) {
				if (auto* player = RE::PlayerCharacter::GetSingleton()) {
					UpdateCameraBeam(*player, a_delta);
				} else {
					StopBeam();
				}
			}
		});
	}

	void Manager::UpdateCameraBeam(RE::PlayerCharacter& a_player, float a_delta)
	{
		auto* values = a_player.AsActorValueOwner();
		if (!values || a_player.IsDead() || !a_player.GetParentCell()) {
			StopBeam();
			return;
		}
		if (auto* ui = RE::UI::GetSingleton(); ui && ui->GameIsPaused()) {
			return;
		}

		const auto* vrNodes = a_player.GetVRNodeData();
		const auto* hmd = vrNodes ? vrNodes->HmdNode.get() : nullptr;
		auto* camera = RE::PlayerCamera::GetSingleton();
		auto* cameraRoot = camera ? camera->cameraRoot.get() : nullptr;
		RE::NiTransform pose;
		if (hmd) {
			pose = hmd->world;
		} else if (cameraRoot) {
			pose = cameraRoot->world;
		} else {
			StopBeam();
			return;
		}
		pose.scale = 1.0f;
		const auto forward = GetColumn(pose.rotate, 1);
		if (!std::isfinite(pose.translate.SqrLength()) || !std::isfinite(forward.SqrLength()) ||
			forward.SqrLength() < 1e-4f) {
			StopBeam();
			return;
		}

		const auto& cfg = Settings::GetSingleton();
		const bool strong = _channel.mode == Mode::strong;
		const auto& variant = strong ? _strong : _normal;
		// TGM can change while the beam is running. Use the same rate for
		// affordability and spending, including the regeneration delay.
		const float rate = BeamChannel::StaminaRate(
			strong ? cfg.strongStaminaPerSecond : cfg.staminaPerSecond, RE::PlayerCharacter::IsGodMode());
		constexpr auto stamina = RE::ActorValue::kStamina;
		const bool fire = _channel.Advance(a_delta, rate > 0.0f ? values->GetActorValue(stamina) : 0.0f, rate);
		if (_channel.mode == Mode::off) {
			logger::info("Heat Vision ran out of stamina.");
			StopBeam();
			return;
		}
		if (fire) {
			auto* world = a_player.GetParentCell()->GetbhkWorld();
			if (!world) {
				logger::warn("No physics world for Heat Vision pulse.");
				StopBeam();
				return;
			}
			if (rate > 0.0f) {
				values->ModActorValue(RE::ACTOR_VALUE_MODIFIER::kDamage, stamina, -rate * BeamChannel::interval);
				a_player.UpdateRegenDelay(stamina, std::max(0.5f, a_player.GetRegenDelay(stamina)));
			}

			FirePulse(a_player, *world, pose.translate, forward / forward.Length(), variant);

			if (cfg.copyVanillaSounds && _loopSound && _sound.soundID == RE::BSSoundHandle::kInvalidID) {
				if (auto* audio = RE::BSAudioManager::GetSingleton(); audio && audio->GetSoundHandle(_sound, _loopSound)) {
					_sound.SetPosition(pose.translate);
					if (auto* root = a_player.Get3D()) {
						_sound.SetObjectToFollow(root);
					}
					_sound.Play();
				}
			}
		}

		const auto hit = BeamChannel::Clock::now() - _impactTime < std::chrono::milliseconds(130) ?
			_impact : std::nullopt;
		const auto* spellOrigin = vrNodes ? vrNodes->SpellOrigin.get() : nullptr;
		auto* spellParent = spellOrigin ? spellOrigin->parent : nullptr;
		const auto* cell = a_player.GetParentCell();
		const auto* cellData = cell ? cell->GetRuntimeData().loadedData : nullptr;
		auto* scene = spellParent ? spellParent : (cellData ? cellData->cell3D.get() : nullptr);
		if (!scene) {
			scene = RE::Main::WorldRootNode();
		}
		if (!scene || scene->world.scale <= 1e-4f) {
			if (_beamVisuals) {
				_beamVisuals->SetAppCulled(true);
			}
			return;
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
				hmd ? "player HMD" : "camera fallback", branch);
			_loggedBeamPose = true;
		}

		// Keep the mesh in the rendered world, with its entire root following the casting pose.
		_beamModel->local = scene->world.Invert() * pose;
		UpdateBeamGeometry(*_beamVisuals, pose, hit);
		RE::NiUpdateData update{};
		_beamModel->Update(update);
	}

	void Manager::UpdateBeamGeometry(
		RE::NiAVObject& a_visuals,
		const RE::NiTransform& a_pose,
		std::optional<RE::NiPoint3> a_hit)
	{
		const auto& cfg = Settings::GetSingleton();
		const float halfSpacing = cfg.eyeSpacingCm * kCmToSkyrim * 0.5f;
		const float forwardOffset = cfg.eyeForwardOffsetCm * kCmToSkyrim;
		const float verticalOffset = cfg.eyeVerticalOffsetCm * kCmToSkyrim;
		const float thickness = cfg.eyeBeamThickness * (_channel.mode == Mode::strong ? cfg.strongThickness : 1.0f);
		const RE::NiPoint3 center{ 0.0f, forwardOffset, verticalOffset };
		const RE::NiPoint3 separation{ halfSpacing, 0.0f, 0.0f };
		const RE::NiPoint3 up{ 0.0f, 0.0f, 1.0f };

		const RE::NiPoint3 forwardEnd{ 0.0f, cfg.range, verticalOffset };
		const auto toLocal = a_pose.Invert();
		const auto hit = a_hit ? toLocal * *a_hit : forwardEnd;
		// Discard the previous pulse's impact when the headset turns away.
		const bool hitAhead = a_hit && hit.y > center.y && std::hypot(hit.x, hit.z) < 0.03f * hit.y + 2.0f;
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

		const float pulse = 1.0f + cfg.pulseAmount * std::sin(_channel.elapsed * cfg.pulseSpeed);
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
		const bool mist = _channel.mode == Mode::strong && cfg.mistAlpha > 0.0f;
		for (const auto* name : { "LeftBeamMist", "RightBeamMist" }) {
			if (auto* layer = a_root->GetObjectByName(RE::BSFixedString(name))) {
				layer->SetAppCulled(!mist);
				if (mist) {
					const float speed = name[0] == 'L' ? 0.34f : 0.41f;
					ApplyColorToShape(a_root, name, 1.0f, 0.095f, 0.055f, cfg.mistAlpha,
						1.4f * a_pulseFactor, -_channel.elapsed * speed);
				}
			}
		}
	}

	void Manager::FirePulse(RE::Actor& a_player, RE::bhkWorld& a_world, const RE::NiPoint3& a_origin,
		const RE::NiPoint3& a_direction, const Variant& a_variant)
	{
		const auto result = Combat::Trace(a_player, a_world, a_origin, a_direction, a_variant.projectile->data.range);
		_impact.reset();
		if (!_loggedTrace) {
			logger::info("Heat Vision headset trace: {}.", result ? "collision" : "clear");
			_loggedTrace = true;
		}
		if (!result) {
			return;
		}

		const auto now = BeamChannel::Clock::now();
		_impact = result->point;
		_impactTime = now;
		RE::NiPointer<RE::Actor> actor{ result->actor };
		if (!actor || actor.get() == &a_player || actor->IsInKillMove() || actor->IsGhost()) {
			return;
		}
		const bool corpse = actor->IsDead();
		if (!corpse) {
			// The universal build's static Actor layout places MagicTarget at
			// 0x90. Skyrim VR uses 0x98. Resolve the base before virtual dispatch.
			auto* target = actor->AsMagicTarget();
			if (!target || target->IsInvulnerable()) {
				return;
			}
		}

		const float damage = a_variant.pulse->effects.front()->effectItem.magnitude;
		const float force = a_variant.projectile->data.force;
		const auto fid = actor->GetFormID();
		const auto last = _lastStagger.find(fid);
		const bool stagger = !corpse && force > 0.0f && (last == _lastStagger.end() ||
			now - last->second >= std::chrono::milliseconds(900));
		if (stagger) {
			_lastStagger[fid] = now;
		}
		Combat::Push(a_player, *result, a_direction, force, stagger);
		if (!corpse && damage <= 0.0f) {
			return;
		}
		// DoDamage can synchronously send TESDeathEvent. Cache the exact hit
		// first, and never hold _hitMutex while calling into the damage system.
		TrackHit(*actor, HitRecord{ result->point, a_direction, _channel.mode == Mode::strong, now }, corpse);
		if (!corpse) {
			auto* values = actor->AsActorValueOwner();
			const float before = !_loggedDamage ? values->GetActorValue(RE::ActorValue::kHealth) : 0.0f;
			actor->DoDamage(damage, &a_player, false);
			if (!_loggedDamage) {
				logger::info("Heat Vision actor {:08X}: pulse {}, health {} -> {}, force {}.",
					fid, damage, before, values->GetActorValue(RE::ActorValue::kHealth), force);
				_loggedDamage = true;
			}
		}
	}

	void Manager::TrackHit(RE::Actor& a_target, const HitRecord& record, bool corpse)
	{
		const auto& cfg = Settings::GetSingleton();
		if (!_dfAvailable || !cfg.enableDismemberment) {
			return;
		}
		const auto fid = a_target.GetFormID();
		const auto now = record.timestamp;
		std::scoped_lock lock(_hitMutex);
		if (!corpse) {
			_recentHits[fid] = record;
		} else if (cfg.allowCorpseSlicing &&
			std::chrono::duration<float>(now - _corpseCooldowns[fid]).count() >= cfg.corpseSliceCooldownSec) {
			_corpseCooldowns[fid] = now;
			SKSE::GetTaskInterface()->AddTask([this, fid, record, generation = _generation.load()] {
				if (generation == _generation) {
					if (auto* target = RE::TESForm::LookupByID<RE::Actor>(fid); target && target->IsDead()) {
						TriggerDismember(target, record, true);
					}
				}
			});
		}
	}

	void Manager::TriggerDismember(RE::Actor* a_target, const HitRecord& a_hit, bool a_isCorpseSlice)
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
		hitData.hitPosition = a_hit.hitPosition;
		hitData.hitDirection = a_hit.hitDirection;

		// Move a surface hit closer to its nearest joint. DF still selects the
		// supported cut and applies the user's weapon/actor rules.
		float closest = cfg.sliceAssistRadius;
		if (closest > 0.0f) {
			if (auto* root = a_target->Get3D()) {
				for (const char* name : { "NPC Head [Head]", "NPC Neck [Neck]",
						"NPC L UpperArm [LUar]", "NPC R UpperArm [RUar]",
						"NPC L Forearm [LLar]", "NPC R Forearm [RLar]",
						"NPC L Hand [LHnd]", "NPC R Hand [RHnd]",
						"NPC L Thigh [LThg]", "NPC R Thigh [RThg]",
						"NPC L Calf [LClf]", "NPC R Calf [RClf]",
						"NPC L Foot [Lft ]", "NPC R Foot [Rft ]" }) {
					if (auto* node = root->GetObjectByName(RE::BSFixedString(name))) {
						const float distance = a_hit.hitPosition.GetDistance(node->world.translate);
						if (distance < closest) {
							closest = distance;
							hitData.hitPosition = node->world.translate;
						}
					}
				}
			}
		}

		const float curHP = a_target->AsActorValueOwner()
			? a_target->AsActorValueOwner()->GetActorValue(RE::ActorValue::kHealth)
			: 0.0f;
		hitData.totalDamage = std::max(a_hit.strong ? cfg.strongDamagePerSecond : cfg.damagePerSecond, curHP + 25.0f);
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
		auto* target = a_event->actorDying->As<RE::Actor>();
		if (target && target->IsPlayerRef()) {
			StopBeam();
			return RE::BSEventNotifyControl::kContinue;
		}
		if (!Settings::GetSingleton().enableDismemberment || !_dfAvailable) {
			return RE::BSEventNotifyControl::kContinue;
		}

		if (!target || (a_event->actorKiller && !a_event->actorKiller->IsPlayerRef())) {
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
					_corpseCooldowns[fid] = now;
					if (!a_event->dead) {
						_deathHandled.insert(fid);
					}
				}
				_recentHits.erase(it);
			}
		}

		if (found) {
			SKSE::GetTaskInterface()->AddTask([this, fid, cached, generation = _generation.load()] {
				if (generation == _generation) {
					if (auto* actor = RE::TESForm::LookupByID<RE::Actor>(fid)) {
						TriggerDismember(actor, cached, false);
					}
				}
			});
		}

		return RE::BSEventNotifyControl::kContinue;
	}

	RE::BSEventNotifyControl Manager::ProcessEvent(
		const RE::TESSpellCastEvent* a_event,
		RE::BSTEventSource<RE::TESSpellCastEvent>*)
	{
		if (_normal.toggle && a_event && a_event->object.get() == RE::PlayerCharacter::GetSingleton()) {
			if (a_event->spell == _normal.toggle->GetFormID()) {
				QueueToggle(Mode::normal);
			} else if (a_event->spell == _strong.toggle->GetFormID()) {
				QueueToggle(Mode::strong);
			}
		}
		return RE::BSEventNotifyControl::kContinue;
	}

	RE::BSEventNotifyControl Manager::ProcessEvent(
		const RE::TESMagicEffectApplyEvent* a_event,
		RE::BSTEventSource<RE::TESMagicEffectApplyEvent>*)
	{
		// Instant casts from gesture mods can skip the ordinary casting event.
		auto* player = RE::PlayerCharacter::GetSingleton();
		if (_normal.toggle && player && a_event && a_event->target.get() == player && a_event->caster.get() == player) {
			if (a_event->magicEffect == _normal.toggle->effects.front()->baseEffect->GetFormID()) {
				QueueToggle(Mode::normal);
			} else if (a_event->magicEffect == _strong.toggle->effects.front()->baseEffect->GetFormID()) {
				QueueToggle(Mode::strong);
			}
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
