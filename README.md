# Speech Shout Cooldown

An SKSE plugin for Skyrim SE/AE. A silver tongue makes for a quicker Thu'um: every shout's cooldown is cut by **half your Speech skill, as a percentage**.

| Speech | Cooldown |
|---|---|
| 20 | 10% shorter |
| 50 | 25% shorter |
| 100 | 50% shorter |

- **It works on top of everything else that shortens shouts,** like the Amulet of Talos, the Blessing of Talos and other cooldown effects, because it scales the cooldown the game has already worked out.
- **It uses your base Speech skill,** so Fortify Speech potions and gear don't count.

## Requirements

- SKSE64 for your game version
- Address Library for SKSE Plugins ("All in one (Anniversary Edition)" for AE)

## Install

Install the build zip with your mod manager. It's only a DLL, so there's no plugin to enable.

## Log

`Documents/My Games/Skyrim Special Edition/SKSE/SpeechShoutCooldown.log` records each shortened cooldown.
