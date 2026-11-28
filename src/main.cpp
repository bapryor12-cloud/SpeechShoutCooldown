// Speech Shout Cooldown
//
// Every shout's cooldown is cut by half the player's Speech skill, as a
// percentage: Speech 40 -> 20% shorter, Speech 100 -> 50% shorter. It applies
// on top of everything else that shortens shouts (Amulet of Talos, the
// Blessing of Talos, Ethereal Shout perks), because it scales the cooldown the
// game has already worked out.
//
// The game keeps the time left until the player can shout again in the
// player's process data. When that timer jumps up, a shout has just been used,
// so the new value is scaled down once.

namespace
{
	constexpr auto  kInterval = std::chrono::milliseconds(100);
	constexpr float kNewShoutJump = 0.5f;  // seconds; a rise bigger than this is a new shout

	float             g_lastTimer = 0.0f;
	std::atomic<bool> g_resync = true;  // after a load, take the timer as it is (it was already shortened)

	void SetupLog()
	{
		auto dir = SKSE::log::log_directory();
		if (!dir) {
			return;
		}
		auto sink = std::make_shared<spdlog::sinks::basic_file_sink_mt>((*dir / "SpeechShoutCooldown.log").string(), true);
		auto logger = std::make_shared<spdlog::logger>("log", std::move(sink));
		logger->set_level(spdlog::level::info);
		logger->flush_on(spdlog::level::info);
		spdlog::set_default_logger(std::move(logger));
		spdlog::set_pattern("[%H:%M:%S] %v");
	}

	float* VoiceTimer(RE::PlayerCharacter* a_player)
	{
		auto process = a_player->GetActorRuntimeData().currentProcess;
		return process && process->high ? &process->high->voiceRecoveryTime : nullptr;
	}

	void Tick()
	{
		auto player = RE::PlayerCharacter::GetSingleton();
		if (!player || !player->Is3DLoaded()) {
			return;
		}
		auto timer = VoiceTimer(player);
		if (!timer) {
			return;
		}
		if (g_resync.exchange(false)) {
			g_lastTimer = *timer;
			return;
		}
		if (*timer > g_lastTimer + kNewShoutJump) {
			const float speech = std::clamp(player->AsActorValueOwner()->GetBaseActorValue(RE::ActorValue::kSpeech), 0.0f, 100.0f);
			const float scale = 1.0f - speech / 200.0f;
			spdlog::info("Shout cooldown {:.1f}s -> {:.1f}s (Speech {:.0f})", *timer, *timer * scale, speech);
			*timer *= scale;
		}
		g_lastTimer = *timer;
	}

	void OnMessage(SKSE::MessagingInterface::Message* a_msg)
	{
		if (a_msg->type == SKSE::MessagingInterface::kPostLoadGame || a_msg->type == SKSE::MessagingInterface::kNewGame) {
			g_resync = true;
		}
		if (a_msg->type != SKSE::MessagingInterface::kDataLoaded) {
			return;
		}
		std::thread([]() {
			for (;;) {
				std::this_thread::sleep_for(kInterval);
				SKSE::GetTaskInterface()->AddTask(Tick);
			}
		}).detach();
	}
}

SKSEPluginLoad(const SKSE::LoadInterface* a_skse)
{
	SetupLog();
	SKSE::Init(a_skse);
	spdlog::info("Speech Shout Cooldown loaded");
	if (!SKSE::GetMessagingInterface()->RegisterListener(OnMessage)) {
		spdlog::error("Failed to register message listener");
		return false;
	}
	return true;
}
