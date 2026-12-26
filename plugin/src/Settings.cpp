#include "Settings.h"

namespace HeatVision
{
	Settings& Settings::GetSingleton()
	{
		static Settings instance;
		return instance;
	}

	bool Settings::Load()
	{
		std::error_code ec;
		if (!std::filesystem::exists(kIniPath, ec)) {
			logger::warn("HeatVisionVR.ini not found at Data/SKSE/Plugins/HeatVisionVR.ini; using built-in defaults.");
			return false;
		}

		CSimpleIniA ini;
		ini.SetUnicode();
		if (ini.LoadFile(kIniPath) < 0) {
			logger::warn("Failed to parse HeatVisionVR.ini; using previous/default values.");
			return false;
		}

		auto getBool = [&](const char* sec, const char* key, bool def) {
			return ini.GetBoolValue(sec, key, def);
		};
		auto getFloat = [&](const char* sec, const char* key, float def) {
			const auto value = static_cast<float>(ini.GetDoubleValue(sec, key, static_cast<double>(def)));
			return std::isfinite(value) ? value : def;
		};
		auto getString = [&](const char* sec, const char* key, const char* def) {
			return std::string(ini.GetValue(sec, key, def));
		};

		// [Spell]
		autoGrantOnSpawn = getBool("Spell", "bAutoGrantOnSpawn", autoGrantOnSpawn);
		damagePerSecond = std::max(0.0f, getFloat("Spell", "fDamagePerSecond", damagePerSecond));
		staminaPerSecond = std::clamp(getFloat("Spell", "fStaminaPerSecond", staminaPerSecond), 0.1f, 1000.0f);
		impactForce = std::clamp(getFloat("Spell", "fImpactForce", impactForce), 0.0f, 1000.0f);
		strongDamagePerSecond = std::max(0.0f, getFloat("Strong", "fDamagePerSecond", strongDamagePerSecond));
		strongStaminaPerSecond = std::clamp(getFloat("Strong", "fStaminaPerSecond", strongStaminaPerSecond), 0.1f, 1000.0f);
		strongForceFraction = std::clamp(getFloat("Strong", "fLightningStormForceFraction", strongForceFraction), 0.0f, 10.0f);
		strongThickness = std::clamp(getFloat("Strong", "fThicknessMultiplier", strongThickness), 1.0f, 6.0f);
		mistAlpha = std::clamp(getFloat("Strong", "fMistAlpha", mistAlpha), 0.0f, 1.0f);
		range = std::clamp(getFloat("Spell", "fRange", range), 128.0f, 32768.0f);
		copyVanillaSounds = getBool("Spell", "bCopyVanillaSounds", copyVanillaSounds);

		// [VREyeAlignment]
		eyeSpacingCm = std::clamp(getFloat("VREyeAlignment", "fEyeSpacingCm", eyeSpacingCm), 0.0f, 30.0f);
		eyeVerticalOffsetCm = std::clamp(getFloat("VREyeAlignment", "fEyeVerticalOffsetCm", eyeVerticalOffsetCm), -40.0f, 40.0f);
		eyeForwardOffsetCm = std::clamp(getFloat("VREyeAlignment", "fEyeForwardOffsetCm", eyeForwardOffsetCm), -20.0f, 50.0f);
		eyeBeamThickness = std::clamp(getFloat("VREyeAlignment", "fEyeBeamThickness", eyeBeamThickness), 0.05f, 10.0f);

		// [Visuals]
		coreRed = std::clamp(getFloat("Visuals", "fCoreRed", coreRed), 0.0f, 1.0f);
		coreGreen = std::clamp(getFloat("Visuals", "fCoreGreen", coreGreen), 0.0f, 1.0f);
		coreBlue = std::clamp(getFloat("Visuals", "fCoreBlue", coreBlue), 0.0f, 1.0f);
		coreAlpha = std::clamp(getFloat("Visuals", "fCoreAlpha", coreAlpha), 0.0f, 1.0f);
		coreIntensity = std::clamp(getFloat("Visuals", "fCoreIntensity", coreIntensity), 0.0f, 20.0f);

		glowRed = std::clamp(getFloat("Visuals", "fGlowRed", glowRed), 0.0f, 1.0f);
		glowGreen = std::clamp(getFloat("Visuals", "fGlowGreen", glowGreen), 0.0f, 1.0f);
		glowBlue = std::clamp(getFloat("Visuals", "fGlowBlue", glowBlue), 0.0f, 1.0f);
		glowAlpha = std::clamp(getFloat("Visuals", "fGlowAlpha", glowAlpha), 0.0f, 1.0f);
		glowIntensity = std::clamp(getFloat("Visuals", "fGlowIntensity", glowIntensity), 0.0f, 20.0f);

		pulseSpeed = std::clamp(getFloat("Visuals", "fPulseSpeed", pulseSpeed), 0.0f, 100.0f);
		pulseAmount = std::clamp(getFloat("Visuals", "fPulseAmount", pulseAmount), 0.0f, 0.9f);

		// [Dismemberment]
		enableDismemberment = getBool("Dismemberment", "bEnableDismemberment", enableDismemberment);
		forceDismember = getBool("Dismemberment", "bForceDismember", forceDismember);
		ignoreHeavyArmor = getBool("Dismemberment", "bIgnoreHeavyArmor", ignoreHeavyArmor);
		playDismemberSound = getBool("Dismemberment", "bPlayDismemberSound", playDismemberSound);
		playPlayerSlowMo = getBool("Dismemberment", "bPlayPlayerSlowMo", playPlayerSlowMo);
		allowCorpseSlicing = getBool("Dismemberment", "bAllowCorpseSlicing", allowCorpseSlicing);
		corpseSliceCooldownSec = std::clamp(getFloat("Dismemberment", "fCorpseSliceCooldownSec", corpseSliceCooldownSec), 0.05f, 10.0f);
		lethalWindowSec = std::clamp(getFloat("Dismemberment", "fLethalWindowSec", lethalWindowSec), 0.05f, 5.0f);
		sliceAssistRadius = std::clamp(getFloat("Dismemberment", "fSliceAssistRadius", sliceAssistRadius), 0.0f, 60.0f);
		weaponType = getString("Dismemberment", "sWeaponType", weaponType.c_str());

		auto lwt = std::filesystem::last_write_time(kIniPath, ec);
		if (!ec) {
			_lastWriteTime = lwt;
			_hasWriteTime = true;
		}

		logger::info(
			"Loaded HeatVisionVR.ini (DPS={:.1f}, Strong DPS={:.1f}, EyeIPD={:.1f}cm, EyeZ={:.1f}cm, DF={})",
			damagePerSecond, strongDamagePerSecond, eyeSpacingCm, eyeVerticalOffsetCm, enableDismemberment);
		return true;
	}

	bool Settings::ReloadIfModified()
	{
		std::error_code ec;
		if (!std::filesystem::exists(kIniPath, ec)) {
			return false;
		}
		auto lwt = std::filesystem::last_write_time(kIniPath, ec);
		if (ec) {
			return false;
		}
		if (!_hasWriteTime || lwt != _lastWriteTime) {
			logger::info("Detected modification to HeatVisionVR.ini; hot-reloading settings.");
			return Load();
		}
		return false;
	}
}
