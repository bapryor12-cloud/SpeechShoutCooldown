# Speech Shout Cooldown

An SKSE plugin for Skyrim SE/AE. Your Speech skill decides how many shouts you can chain together.

## How it works

- **Each shout keeps its own normal cooldown,** so you can't spam the same shout. That includes the Amulet of Talos and anything else that shortens cooldowns.
- **All your active cooldowns share a pool.** Its threshold is set by Speech: by default 1 second per point, so Speech 50 gives a 50-second pool. Fortify Speech gear and potions raise it.
- **Below the threshold,** while the total of all active cooldowns is under it, you can use any shout that's off its own cooldown.
- **At or over the threshold,** every shout is locked until the cooldowns tick back down below it. The game's shout meter shows that wait, as in vanilla.

**Example.** At Speech 40 (a 40-second pool):
1. Unrelenting Force (45 s) pushes the total over the threshold, so you're locked.
2. All cooldowns tick down together. Once the total is under 40, which takes 5 seconds here, you can use another shout, but not Unrelenting Force again until its own 45 seconds are up.
3. At Speech 100, you could fire off several different shouts back to back before hitting the limit.

The shout meter always shows what applies to the shout you have equipped: its own remaining cooldown, or the wait for the pool, whichever is longer.

## On screen

- **Compass shout meter:** it works as in vanilla, showing how long until you can use the shout you have equipped. It turns **red while the pool is at or over the threshold,** and back to blue once it drops below.
- **Cooldown rings:** a row of rings sits just under the compass, one for every shout cooling down. Each ring empties as that shout's own cooldown runs out and shows the shout's initials and seconds left. The rings turn red while the pool is locked. They're drawn with ImGui and hidden in menus.

## Settings

`SKSE/Plugins/SpeechShoutCooldown.ini`:
- `fSecondsPerSpeechPoint`: threshold size per Speech point (default 1.0)
- `bIncludeFortifySpeech`: whether Fortify Speech counts (default 1)
- `bTintCompassMeter`, `bShowOverlay`: turn the red tint and the rings on or off
- `fOverlayX`, `fOverlayY`, `fOverlayScale`: where the rings sit and how big they are

## Requirements

- SKSE64 for your game version
- Address Library for SKSE Plugins ("All in one (Anniversary Edition)" for AE)

## Install

Install the build zip with your mod manager. It's only a DLL and an INI, so there's no plugin to enable.

## Log

`Documents/My Games/Skyrim Special Edition/SKSE/SpeechShoutCooldown.log` records each shout and its own cooldown.
