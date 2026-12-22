#pragma once

#include <filesystem>
#include <string>

namespace HeatVision
{
	struct Settings
	{
		// [Spell]
		bool  autoGrantOnSpawn{ true };
		float damagePerSecond{ 75.0f };
		float magickaCostPerSecond{ 138.0f };
		float range{ 4096.0f };
		bool  copyVanillaSounds{ true };

		// [VREyeAlignment]
		float eyeSpacingCm{ 6.4f };
		float eyeVerticalOffsetCm{ -2.0f };
		float eyeForwardOffsetCm{ 7.0f };
		float eyeBeamThickness{ 1.0f };
		float headCastDetectRadiusCm{ 42.0f };

		// [HandBeam]
		float handSpacingCm{ 2.6f };
		float handForwardOffsetCm{ 4.0f };
		float handBeamThickness{ 0.55f };

		// [Visuals]
		float coreRed{ 1.0f };
		float coreGreen{ 0.35f };
		float coreBlue{ 0.25f };
		float coreAlpha{ 1.0f };
		float coreIntensity{ 3.8f };

		float glowRed{ 1.0f };
		float glowGreen{ 0.03f };
		float glowBlue{ 0.01f };
		float glowAlpha{ 0.70f };
		float glowIntensity{ 2.4f };

		float pulseSpeed{ 18.0f };
		float pulseAmount{ 0.12f };

		// [Dismemberment]
		bool        enableDismemberment{ true };
		bool        forceDismember{ false };
		bool        ignoreHeavyArmor{ true };
		bool        playDismemberSound{ true };
		bool        playPlayerSlowMo{ true };
		bool        allowCorpseSlicing{ true };
		float       corpseSliceCooldownSec{ 0.45f };
		float       lethalWindowSec{ 0.60f };
		std::string weaponType{ "OneHandSword" };

		static Settings& GetSingleton();

		bool Load();
		bool ReloadIfModified();

	private:
		static constexpr const wchar_t* kIniPath = L"Data/SKSE/Plugins/HeatVisionVR.ini";
		std::filesystem::file_time_type _lastWriteTime{};
		bool                            _hasWriteTime{ false };
	};
}
