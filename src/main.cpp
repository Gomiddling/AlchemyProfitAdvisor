#include "AlchemyHook.h"
#include "Blacklist.h"
#include "Config.h"
#include "PotionValue.h"

#include <Windows.h>

namespace
{
	std::filesystem::path GetPluginDir()
	{
		return std::filesystem::path("Data") / "SKSE" / "Plugins";
	}

	void InitializeLog()
	{
		auto path = logger::log_directory();
		if (!path) {
			return;
		}
		*path /= "AlchemyProfitAdvisor.log"sv;
		auto sink = std::make_shared<spdlog::sinks::basic_file_sink_mt>(path->string(), true);
		auto log = std::make_shared<spdlog::logger>("global log"s, std::move(sink));
		log->set_level(spdlog::level::info);
		log->flush_on(spdlog::level::warn);
		spdlog::set_default_logger(std::move(log));
	}

	void OnMessage(SKSE::MessagingInterface::Message* a_msg)
	{
		if (!a_msg) {
			return;
		}
		if (a_msg->type == SKSE::MessagingInterface::kPreLoadGame ||
            a_msg->type == SKSE::MessagingInterface::kNewGame) AlchemyHook::ResetSession();
        if (a_msg->type == SKSE::MessagingInterface::kDataLoaded) {
			const auto dir = GetPluginDir();
			Config::Load(dir / "AlchemyProfitAdvisor.ini");
			if (Config::Get().debugLogging) {
                spdlog::set_level(spdlog::level::debug);
                spdlog::default_logger()->flush_on(spdlog::level::debug);
            }
            Blacklist::Load(dir / "AlchemyProfitAdvisor_Blacklist.txt");
			AlchemyHook::Install();
			logger::info("AlchemyProfitAdvisor initialized (hotkey scanCode=0x{:X}, blacklist={})",
				Config::Get().blacklistHotkeyScanCode, Blacklist::Size());
            spdlog::default_logger()->flush();
		}
	}
}

SKSEPluginLoad(const SKSE::LoadInterface* a_skse)
{
	InitializeLog();
	logger::info("AlchemyProfitAdvisor loading on runtime {}", a_skse->RuntimeVersion().string());

	SKSE::Init(a_skse);

	if (auto* messaging = SKSE::GetMessagingInterface()) {
		messaging->RegisterListener(OnMessage);
	}
	return true;
}
