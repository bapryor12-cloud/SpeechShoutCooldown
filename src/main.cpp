// Speech Shout Cooldown
//
// Two layers of shout cooldown:
//  - Each shout keeps its own normal cooldown (whatever the game works out,
//    including the Amulet of Talos and similar effects), so the same shout
//    can't be spammed.
//  - All active cooldowns together share a pool. Its size is set by Speech
//    (by default 1 second per point, Fortify Speech included). While the
//    total of all active cooldowns is below it, any shout that's off its own
//    cooldown can be used. Once the total reaches it, every shout is locked
//    until the cooldowns tick back down below the threshold.
//
// The game has a single shout timer (the one the HUD's shout meter shows).
// This plugin tracks each shout's cooldown itself and keeps that timer set to
// whatever applies to the equipped shout right now: its own remaining
// cooldown, or the wait until the pool drops below the threshold, whichever is
// longer. When the game raises the timer on its own, a shout was just used,
// and the new value is that shout's full cooldown.
//
// On screen:
//  - The vanilla shout meter on the compass keeps showing that timer, tinted
//    red while the pool is at or over the threshold and blue below it.
//  - An ImGui overlay under the compass shows a ring for every shout on its
//    own cooldown (see Overlay.cpp).

#include "Overlay.h"

namespace
{
	constexpr std::string_view kIniPath = "Data/SKSE/Plugins/SpeechShoutCooldown.ini";
	constexpr auto             kInterval = std::chrono::milliseconds(100);
	constexpr float            kNewShoutJump = 0.25f;  // seconds; the game raising the timer by more than this is a shout

	struct Settings
	{
		float secondsPerSpeechPoint = 1.0f;
		bool  includeFortify = true;
		bool  overlay = true;
		bool  tintMeter = true;
		Overlay::Layout layout;
	};
	Settings g_settings;

	// Main-thread state.
	struct Cooldown
	{
		float left;  // seconds left on the shout's own cooldown
		float full;  // its full cooldown
	};
	std::unordered_map<RE::FormID, Cooldown> g_cooldowns;
	std::optional<bool>                      g_meterRed;  // the tint last applied to the compass meter
	float                                   g_lastWritten = 0.0f;
	std::chrono::steady_clock::time_point   g_lastTick{};
	std::atomic<bool>                       g_resync = true;  // after a load, adopt the timer as it is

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

	std::string Trim(std::string_view a_str)
	{
		const auto begin = a_str.find_first_not_of(" \t\r\n");
		if (begin == std::string_view::npos) {
			return {};
		}
		const auto end = a_str.find_last_not_of(" \t\r\n");
		return std::string(a_str.substr(begin, end - begin + 1));
	}

	void LoadSettings()
	{
		std::ifstream file{ std::string(kIniPath) };
		if (!file) {
			spdlog::warn("{} not found; using defaults", kIniPath);
			return;
		}
		float includeFortify = 1.0f;
		float overlay = 1.0f;
		float tintMeter = 1.0f;
		const std::map<std::string, float*> keys{
			{ "fSecondsPerSpeechPoint", &g_settings.secondsPerSpeechPoint },
			{ "bIncludeFortifySpeech", &includeFortify },
			{ "bShowOverlay", &overlay },
			{ "bTintCompassMeter", &tintMeter },
			{ "fOverlayX", &g_settings.layout.x },
			{ "fOverlayY", &g_settings.layout.y },
			{ "fOverlayScale", &g_settings.layout.scale },
		};
		std::string line;
		while (std::getline(file, line)) {
			if (const auto comment = line.find_first_of(";#"); comment != std::string::npos) {
				line.erase(comment);
			}
			const auto eq = line.find('=');
			if (eq == std::string::npos) {
				continue;
			}
			if (const auto it = keys.find(Trim(std::string_view(line).substr(0, eq))); it != keys.end()) {
				try {
					*it->second = std::stof(Trim(std::string_view(line).substr(eq + 1)));
				} catch (...) {
					spdlog::warn("Ignoring unreadable line '{}'", line);
				}
			}
		}
		g_settings.secondsPerSpeechPoint = std::max(g_settings.secondsPerSpeechPoint, 0.0f);
		g_settings.includeFortify = includeFortify != 0.0f;
		g_settings.overlay = overlay != 0.0f;
		g_settings.tintMeter = tintMeter != 0.0f;
		g_settings.layout.scale = std::clamp(g_settings.layout.scale, 0.25f, 4.0f);
		spdlog::info("Threshold: {} s per Speech point ({})", g_settings.secondsPerSpeechPoint,
			g_settings.includeFortify ? "Fortify Speech counts" : "base skill only");
	}

	float* VoiceTimer(RE::PlayerCharacter* a_player)
	{
		auto process = a_player->GetActorRuntimeData().currentProcess;
		return process && process->high ? &process->high->voiceRecoveryTime : nullptr;
	}

	RE::FormID EquippedShout(RE::PlayerCharacter* a_player)
	{
		auto power = a_player->GetActorRuntimeData().selectedPower;
		return power && power->Is(RE::FormType::Shout) ? power->GetFormID() : 0;
	}

	float Threshold(RE::PlayerCharacter* a_player)
	{
		auto        av = a_player->AsActorValueOwner();
		const float speech = g_settings.includeFortify ? av->GetActorValue(RE::ActorValue::kSpeech) : av->GetBaseActorValue(RE::ActorValue::kSpeech);
		return std::max(speech, 0.0f) * g_settings.secondsPerSpeechPoint;
	}

	// How long until the total of all cooldowns drops below the threshold.
	// Every active cooldown ticks down at once, so the total falls faster while
	// more shouts are cooling down.
	float TimeUntilBelow(float a_threshold)
	{
		std::vector<float> left;
		float              total = 0.0f;
		for (const auto& [shout, cooldown] : g_cooldowns) {
			left.push_back(cooldown.left);
			total += cooldown.left;
		}
		if (total < a_threshold) {
			return 0.0f;
		}
		std::ranges::sort(left);
		float elapsed = 0.0f;
		for (std::size_t i = 0; i < left.size(); ++i) {
			const auto active = static_cast<float>(left.size() - i);
			// Over the next stretch (until the shortest remaining cooldown ends), the total falls at `active` per second.
			const float stretch = left[i] - elapsed;
			const float totalAtEnd = total - stretch * active;
			if (totalAtEnd < a_threshold) {
				return elapsed + (total - a_threshold) / active + 0.05f;  // just past the threshold
			}
			total = totalAtEnd;
			elapsed = left[i];
		}
		return elapsed;
	}

	// Tints the vanilla shout meter on the compass red (pool over the threshold) or back to normal.
	void TintMeter(bool a_red)
	{
		if (g_meterRed == a_red) {
			return;
		}
		g_meterRed = a_red;
		SKSE::GetTaskInterface()->AddUITask([a_red]() {
			auto hud = RE::UI::GetSingleton()->GetMenu(RE::HUDMenu::MENU_NAME);
			if (!hud || !hud->uiMovie) {
				return;
			}
			RE::GFxValue meter;
			if (!hud->uiMovie->GetVariable(&meter, "_root.HUDMovieBaseInstance.CompassShoutMeterHolder.ShoutMeterInstance")) {
				return;
			}
			RE::GRenderer::Cxform cx;
			cx.SetIdentity();
			if (a_red) {
				using C = RE::GRenderer::Cxform;
				cx.matrix[C::kR][C::kMult] = 1.0f;
				cx.matrix[C::kG][C::kMult] = 0.25f;
				cx.matrix[C::kB][C::kMult] = 0.2f;
				cx.matrix[C::kR][C::kAdd] = 70.0f;
			}
			meter.SetCxform(cx);
		});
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

		const auto now = std::chrono::steady_clock::now();
		float      dt = g_lastTick.time_since_epoch().count() ? std::chrono::duration<float>(now - g_lastTick).count() : 0.0f;
		g_lastTick = now;
		if (RE::UI::GetSingleton()->GameIsPaused()) {
			dt = 0.0f;  // cooldowns don't run in menus
		}

		const auto equipped = EquippedShout(player);
		if (g_resync.exchange(false)) {
			g_cooldowns.clear();
			if (equipped && *timer > 0.0f) {
				g_cooldowns[equipped] = { *timer, *timer };
			}
			g_lastWritten = *timer;
			return;
		}

		// The game raised the timer itself: the equipped shout was just used.
		if (*timer > g_lastWritten + kNewShoutJump && equipped) {
			g_cooldowns[equipped] = { *timer, *timer };
			spdlog::info("Shouted {:08X}: own cooldown {:.1f}s", equipped, *timer);
		}

		for (auto it = g_cooldowns.begin(); it != g_cooldowns.end();) {
			it->second.left -= dt;
			it = it->second.left <= 0.0f ? g_cooldowns.erase(it) : std::next(it);
		}

		float own = 0.0f;
		if (auto it = g_cooldowns.find(equipped); it != g_cooldowns.end()) {
			own = it->second.left;
		}
		const float poolWait = TimeUntilBelow(Threshold(player));
		*timer = std::max(own, poolWait);
		g_lastWritten = *timer;

		if (g_settings.tintMeter) {
			TintMeter(poolWait > 0.0f);
		}
		if (g_settings.overlay) {
			std::vector<Overlay::Item> items;
			for (const auto& [shout, cooldown] : g_cooldowns) {
				auto form = RE::TESForm::LookupByID(shout);
				items.push_back({ form ? form->GetName() : "?", cooldown.left, cooldown.full });
			}
			std::ranges::sort(items, {}, &Overlay::Item::name);
			Overlay::Publish(std::move(items), poolWait > 0.0f, !RE::UI::GetSingleton()->GameIsPaused());
		}
	}

	void OnMessage(SKSE::MessagingInterface::Message* a_msg)
	{
		if (a_msg->type == SKSE::MessagingInterface::kPostLoadGame || a_msg->type == SKSE::MessagingInterface::kNewGame) {
			g_resync = true;
			g_meterRed.reset();  // a new HUD movie starts untinted
		}
		if (a_msg->type != SKSE::MessagingInterface::kDataLoaded) {
			return;
		}
		LoadSettings();
		if (g_settings.overlay) {
			Overlay::Install(g_settings.layout);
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
