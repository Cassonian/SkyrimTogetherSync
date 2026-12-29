#include "Beta.h"
#include "HouseSync.h"
#include "ItemSync.h"
#include "WaitSync.h"
#include "KeySync.h"
#include "NameTags.h"
#include "NewsFeed.h"
#include "PapyrusAPI.h"
#include "PartyChest.h"
#include "Net.h"
#include "Notify.h"
#include "QuestSync.h"
#include "Serialization.h"
#include "Settings.h"
#include "State.h"
#include "WorldSync.h"
#include "WordSync.h"

#include <spdlog/sinks/basic_file_sink.h>

namespace TS
{
	void OnFrame()
	{
		static auto lastSettingsCheck = std::chrono::steady_clock::now();
		static auto lastWhoAmI = std::chrono::steady_clock::time_point{};
		const auto  now = std::chrono::steady_clock::now();
		// Pick up changes made in the Esc menu.
		if (now - lastSettingsCheck > std::chrono::seconds(2)) {
			lastSettingsCheck = now;
			Settings::Get().ReloadIfChanged();
		}
		// Learn (and keep confirming) our own name as the party sees it.
		if (State::inGame && now - lastWhoAmI > std::chrono::seconds(60)) {
			lastWhoAmI = now;
			Net::DiscoverOwnName();
		}
		// Lite: Beta::Tick drives quest sync (QuestSync::Tick). Words, houses and items are not used.
		Beta::Tick();
	}
}

namespace
{
	void SetupLog()
	{
		auto folder = SKSE::log::log_directory();
		if (!folder) {
			return;
		}
		auto path = *folder / "TogetherSync.log";
		auto sink = std::make_shared<spdlog::sinks::basic_file_sink_mt>(path.string(), true);
		auto logger = std::make_shared<spdlog::logger>("TogetherSync", std::move(sink));
		logger->set_level(spdlog::level::info);
		logger->flush_on(spdlog::level::info);
		logger->set_pattern("[%Y-%m-%d %H:%M:%S.%e] [%l] %v");
		spdlog::set_default_logger(std::move(logger));
	}

	void OnGameReady()
	{
		TS::Beta::Reset();
		TS::State::inGame = true;
		TS::WaitSync::OnGameReady();
		if (!TS::Net::TryInit()) {
			TS::Notify("TogetherSync Lite: STR Plugin Messaging API not found - sharing is off");
			return;
		}
		// Ask the rest of the party for their quest progress, and share ours.
		TS::QuestSync::SendHello();
		TS::QuestSync::BroadcastSnapshot();
	}

	void OnSKSEMessage(SKSE::MessagingInterface::Message* a_msg)
	{
		switch (a_msg->type) {
		case SKSE::MessagingInterface::kDataLoaded:
			TS::Settings::Get().Load();
			TS::Net::RegisterChannel("togethersync.me.v1", [](TS::Net::Incoming&&) {});  // see Net::DiscoverOwnName
			// TogetherSync Lite: only quest sync and waiting together.
			TS::QuestSync::Install();
			TS::Beta::Install();     // runs quest sync's timer and catch-up; its extras are forced off in Settings.cpp
			TS::NameTags::Install(); // only used as the per-frame tick; it draws nothing in Lite (see NameTags.cpp)
			TS::WaitSync::Install();
			// When another player's character appears in our world, send them our progress.
			TS::Net::OnPeerJoined([]() {
				SKSE::GetTaskInterface()->AddTask([]() {
					TS::QuestSync::BroadcastSnapshot();
				});
			});
			TS::Net::TryInit();
			break;
		case SKSE::MessagingInterface::kPreLoadGame:
			TS::State::inGame = false;
			TS::Beta::Reset();
			break;
		case SKSE::MessagingInterface::kPostLoadGame:
		case SKSE::MessagingInterface::kNewGame:
			OnGameReady();
			break;
		default:
			break;
		}
	}
}

SKSEPluginLoad(const SKSE::LoadInterface* a_skse)
{
	SetupLog();
	// A little trampoline space for shared waiting's clock hook (WaitSync.cpp).
	SKSE::Init(a_skse, { .trampoline = true, .trampolineSize = 64 });
	SKSE::log::info("TogetherSync Lite (quests + waiting only) {} loading on Skyrim {}", SKSE::PluginDeclaration::GetSingleton()->GetVersion().string("."), a_skse->RuntimeVersion().string("."));

	TS::Serialization::Register();
	TS::PapyrusAPI::Register();

	if (!SKSE::GetMessagingInterface()->RegisterListener(OnSKSEMessage)) {
		SKSE::log::critical("Could not register SKSE message listener");
		return false;
	}
	return true;
}
