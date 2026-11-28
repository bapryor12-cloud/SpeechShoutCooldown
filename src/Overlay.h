#pragma once

// An ImGui overlay showing each shout that's cooling down: a ring that empties
// as its own cooldown runs out, with the shout's initials and seconds left.
// Drawn from a hook on the game's swap chain Present.
namespace Overlay
{
	struct Item
	{
		std::string name;
		float       left;  // seconds left on the shout's own cooldown
		float       full;  // its full cooldown
	};

	struct Layout
	{
		float x = 0.5f;    // centre of the row, as a fraction of screen width
		float y = 0.115f;  // top of the row, as a fraction of screen height (just under the compass)
		float scale = 1.0f;
	};

	void Install(const Layout& a_layout);

	// Called from the main thread with the current cooldowns.
	void Publish(std::vector<Item> a_items, bool a_poolLocked, bool a_visible);
}
