#include "Overlay.h"

#include <imgui.h>
#include <imgui_impl_dx11.h>

namespace Overlay
{
	namespace
	{
		using Present_t = REX::W32::HRESULT (*)(REX::W32::IDXGISwapChain*, std::uint32_t, std::uint32_t);

		Present_t               g_originalPresent = nullptr;
		REX::W32::ID3D11Device*        g_device = nullptr;
		REX::W32::ID3D11DeviceContext* g_context = nullptr;
		Layout                  g_layout;
		bool                    g_ready = false;

		std::mutex        g_lock;
		std::vector<Item> g_items;
		bool              g_poolLocked = false;
		bool              g_visible = false;
		auto              g_lastFrame = std::chrono::steady_clock::now();

		constexpr ImU32 kBlue = IM_COL32(120, 190, 255, 255);
		constexpr ImU32 kRed = IM_COL32(235, 70, 60, 255);
		constexpr ImU32 kBack = IM_COL32(10, 10, 14, 170);
		constexpr ImU32 kText = IM_COL32(235, 235, 235, 255);

		// "Unrelenting Force" -> "UF", "Dragonrend" -> "DR"
		std::string Initials(const std::string& a_name)
		{
			std::string out;
			bool        start = true;
			for (char c : a_name) {
				if (c == ' ') {
					start = true;
				} else if (start) {
					out += static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
					start = false;
				}
			}
			if (out.size() == 1 && a_name.size() > 1) {
				out += static_cast<char>(std::toupper(static_cast<unsigned char>(a_name[1])));
			}
			return out.substr(0, 3);
		}

		void Draw(const std::vector<Item>& a_items, bool a_poolLocked)
		{
			const auto& io = ImGui::GetIO();
			const float radius = 22.0f * g_layout.scale;
			const float gap = 14.0f * g_layout.scale;
			const float width = a_items.size() * (radius * 2) + (a_items.size() - 1) * gap;
			float       x = io.DisplaySize.x * g_layout.x - width / 2 + radius;
			const float y = io.DisplaySize.y * g_layout.y + radius;
			auto*       draw = ImGui::GetForegroundDrawList();

			for (const auto& item : a_items) {
				const ImVec2 centre{ x, y };
				const float  fraction = item.full > 0 ? std::clamp(item.left / item.full, 0.0f, 1.0f) : 0.0f;
				const ImU32  colour = a_poolLocked ? kRed : kBlue;

				draw->AddCircleFilled(centre, radius, kBack, 32);
				// The ring empties clockwise from the top as the cooldown runs out.
				constexpr float pi = std::numbers::pi_v<float>;
				constexpr float top = -pi / 2;
				draw->PathArcTo(centre, radius - 3 * g_layout.scale, top, top + 2 * pi * fraction, 32);
				draw->PathStroke(colour, 0, 4 * g_layout.scale);

				const auto   label = Initials(item.name);
				const ImVec2 labelSize = ImGui::CalcTextSize(label.c_str());
				draw->AddText({ centre.x - labelSize.x / 2, centre.y - labelSize.y / 2 }, kText, label.c_str());

				const auto   seconds = std::format("{:.0f}", std::ceil(item.left));
				const ImVec2 secondsSize = ImGui::CalcTextSize(seconds.c_str());
				draw->AddText({ centre.x - secondsSize.x / 2, centre.y + radius + 2 }, kText, seconds.c_str());

				x += radius * 2 + gap;
			}
		}

		REX::W32::HRESULT Present(REX::W32::IDXGISwapChain* a_swapChain, std::uint32_t a_sync, std::uint32_t a_flags)
		{
			std::vector<Item> items;
			bool              poolLocked = false;
			bool              visible = false;
			{
				std::scoped_lock lock{ g_lock };
				items = g_items;
				poolLocked = g_poolLocked;
				visible = g_visible;
			}

			if (g_ready && visible && !items.empty()) {
				REX::W32::DXGI_SWAP_CHAIN_DESC desc{};
				a_swapChain->GetDesc(&desc);

				auto&      io = ImGui::GetIO();
				const auto now = std::chrono::steady_clock::now();
				io.DeltaTime = std::max(std::chrono::duration<float>(now - g_lastFrame).count(), 1e-4f);
				g_lastFrame = now;
				io.DisplaySize = { static_cast<float>(desc.bufferDesc.width), static_cast<float>(desc.bufferDesc.height) };
				io.FontGlobalScale = g_layout.scale * (io.DisplaySize.y / 1080.0f);

				ImGui_ImplDX11_NewFrame();
				ImGui::NewFrame();
				Draw(items, poolLocked);
				ImGui::Render();

				REX::W32::ID3D11Texture2D* backBuffer = nullptr;
				if (a_swapChain->GetBuffer(0, REX::W32::IID_ID3D11Texture2D, reinterpret_cast<void**>(&backBuffer)) >= 0 && backBuffer) {
					REX::W32::ID3D11RenderTargetView* target = nullptr;
					if (g_device->CreateRenderTargetView(backBuffer, nullptr, &target) >= 0 && target) {
						g_context->OMSetRenderTargets(1, &target, nullptr);
						ImGui_ImplDX11_RenderDrawData(ImGui::GetDrawData());
						target->Release();
					}
					backBuffer->Release();
				}
			}
			return g_originalPresent(a_swapChain, a_sync, a_flags);
		}
	}

	void Install(const Layout& a_layout)
	{
		g_layout = a_layout;
		auto renderer = RE::BSGraphics::Renderer::GetRendererDataSingleton();
		auto window = RE::BSGraphics::Renderer::GetCurrentRenderWindow();
		if (!renderer || !window || !window->swapChain) {
			spdlog::error("Renderer not found; the cooldown overlay is disabled");
			return;
		}
		g_device = renderer->forwarder;
		g_context = renderer->context;

		IMGUI_CHECKVERSION();
		ImGui::CreateContext();
		auto& io = ImGui::GetIO();
		io.IniFilename = nullptr;
		io.ConfigFlags |= ImGuiConfigFlags_NoMouseCursorChange;
		if (!ImGui_ImplDX11_Init(reinterpret_cast<ID3D11Device*>(g_device), reinterpret_cast<ID3D11DeviceContext*>(g_context))) {
			spdlog::error("ImGui DX11 init failed; the cooldown overlay is disabled");
			return;
		}

		// Swap in our Present (slot 8 of IDXGISwapChain's vtable), keeping the original to call.
		auto vtable = *reinterpret_cast<std::uintptr_t**>(window->swapChain);
		g_originalPresent = reinterpret_cast<Present_t>(vtable[8]);
		const auto hook = reinterpret_cast<std::uintptr_t>(&Present);
		REL::safe_write(reinterpret_cast<std::uintptr_t>(&vtable[8]), &hook, sizeof(hook));
		g_ready = true;
		spdlog::info("Cooldown overlay installed");
	}

	void Publish(std::vector<Item> a_items, bool a_poolLocked, bool a_visible)
	{
		std::scoped_lock lock{ g_lock };
		g_items = std::move(a_items);
		g_poolLocked = a_poolLocked;
		g_visible = a_visible;
	}
}
