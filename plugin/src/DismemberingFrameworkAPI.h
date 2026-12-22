#pragma once

// Binary-compatible client header for Seb263's Dismembering Framework (Nexus 1.x).
// Verified against Seb263/SkyrimSE_DismemberingFramework src/API.h (1.0.0 - 1.0.2+).
// The first 4 virtual methods (GetVersion, Dismember, IsDismembered, IsDismemberedNode)
// have identical vtable slots across all Nexus 1.x releases.

#include <bit>
#include <cstdint>
#include <string>

#define DF_API_TYPE_KEY static_cast<std::uint32_t>(0x46440000u)  // std::byteswap('DF')
#define DF_API_MIN_VERSION 0x00010000u

namespace DismemberingFrameworkAPI
{
	struct DismembermentParams
	{
		bool         forceExecution = false;
		std::string  specificNode = "";
		bool         ignoreArmorClass = false;
		bool         noLimbImpulse = false;
		bool         noSoundEffect = false;
		bool         noPlayerEffect = false;
		RE::HitData* hitData = nullptr;
	};

	class DismemberingFrameworkAPI
	{
	public:
		virtual std::size_t GetVersion() const;

		virtual void Dismember(
			RE::Actor*                 target,
			const RE::BSFixedString&   node,
			RE::Actor*                 aggressor = nullptr,
			RE::TESObjectWEAP*         weapon = nullptr,
			const DismembermentParams* params = nullptr) const;

		virtual bool IsDismembered(RE::Actor* actor) const;

		virtual bool IsDismemberedNode(RE::Actor* actor, const RE::BSFixedString& node) const;
	};

	inline DismemberingFrameworkAPI* g_API = nullptr;

	inline bool LoadAPI()
	{
		if (g_API != nullptr) {
			return true;
		}
		auto* messaging = SKSE::GetMessagingInterface();
		if (!messaging) {
			return false;
		}
		messaging->Dispatch(DF_API_TYPE_KEY, static_cast<void*>(&g_API), sizeof(void*), nullptr);
		if (g_API) {
			const auto ver = g_API->GetVersion();
			if (ver >= DF_API_MIN_VERSION) {
				return true;
			}
			g_API = nullptr;
		}
		return false;
	}
}
