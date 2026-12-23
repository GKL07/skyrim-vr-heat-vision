#include "HeatVisionManager.h"
#include "Settings.h"

#include <spdlog/sinks/basic_file_sink.h>

namespace
{
	void SetupLog()
	{
		auto logsFolder = SKSE::log::log_directory();
		if (!logsFolder) {
			return;
		}
		auto logPath = *logsFolder / "HeatVisionVR.log";
		auto sink = std::make_shared<spdlog::sinks::basic_file_sink_mt>(logPath.string(), true);
		auto log = std::make_shared<spdlog::logger>("global log", std::move(sink));
		log->set_level(spdlog::level::info);
		log->flush_on(spdlog::level::info);
		spdlog::set_default_logger(std::move(log));
		spdlog::set_pattern("[%Y-%m-%d %H:%M:%S.%e] [%l] %v");
	}

	void OnSKSEMessage(SKSE::MessagingInterface::Message* a_msg)
	{
		if (!a_msg) {
			return;
		}
		switch (a_msg->type) {
		case SKSE::MessagingInterface::kDataLoaded:
			HeatVision::Manager::GetSingleton().OnDataLoaded();
			break;
		case SKSE::MessagingInterface::kPreLoadGame:
			HeatVision::Manager::GetSingleton().OnGameUnloading();
			break;
		case SKSE::MessagingInterface::kNewGame:
		case SKSE::MessagingInterface::kPostLoadGame:
			HeatVision::Manager::GetSingleton().OnGameLoaded();
			break;
		default:
			break;
		}
	}
}

SKSEPluginLoad(const SKSE::LoadInterface* a_skse)
{
	SKSE::Init(a_skse);
	SetupLog();

	const auto* plugin = SKSE::PluginDeclaration::GetSingleton();
	logger::info(
		"{} v{} loaded (runtime: {})",
		plugin ? plugin->GetName() : "HeatVisionVR"sv,
		plugin ? plugin->GetVersion().string(".") : "0.1.0"s,
		REL::Module::get().version().string("."));

	HeatVision::Settings::GetSingleton().Load();
	HeatVision::Manager::GetSingleton().InstallHooks();

	if (auto* messaging = SKSE::GetMessagingInterface()) {
		messaging->RegisterListener(OnSKSEMessage);
	} else {
		logger::error("Failed to acquire SKSE MessagingInterface.");
		return false;
	}

	return true;
}
