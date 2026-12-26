# Veinbash

Dark-fantasy 3D RTS example built on Veingine. The intended gameplay combines
deep production, individual units and large strategy battles. This is a
playable development build, **not** a finished game or final artwork.

- [Design](DESIGN.md) and [graphics standard](GRAPHICS_STYLE.md) describe the target.
- [Roadmap](ROADMAP.md) and [progress](PROGRESS.md) distinguish current work
  from verified features.
- [Game documentation](docs/README.md) covers implementation, server and content.

## Build and play

From the engine repository root:

```sh
cmake --preset dev
cmake --build --preset veinbash
./out/presets/dev/examples/veinbash/veinbash_client
```

The build verifies runtime asset hashes. Keep executable and copied asset
root from the same build. Existing `build/` is not overwritten by presets.
Choose a map/mod profile in the main menu. For local gameplay, found your HQ
at a valid site, select workers and assign actual resource gathering,
construction, production and hauling. Available actions depend on selected
entities, tools and real stock. Physical inventory profiles are opt-in where
documented; not all legacy content uses the physical model yet.

## Controls

Authored in `assets/client.lua`; HUD tooltips/context actions are authoritative
for the active profile.

| Input | Action |
|---|---|
| Left-click / drag | Select actors, resources or buildings |
| Right-click | Context order to ground or applicable target |
| Arrow keys / screen edges | Move camera |
| Wheel | Zoom |
| W / A / S / D | Move / Attack / Stop / Gather |
| Shift + order | Queue supported orders |
| B / R / T | Build / recipe / production |
| N / M / C | Training choice / start / cancel |
| H / F | Site / selected focus |
| I | Inventory |
| Esc | Cancel current target or choice |
| Backtick | Console |

Select a current command, then a valid target; the interface shows the active
order. Workers need physically available tools and deliver actual cargo.
The minimap is derived from world state. Day/night and weather, fog of war,
recorded spatial audio and animated assets exist; the art and UX are not final.

## Multiplayer

Use the separate [dedicated server](server/README.md) and [remote client](remote/README.md).
The simulation owns authoritative state and validated commands. Local TLS and
replication tests exist; public WAN, full N-player load/prediction and all
security claims require further testing.

## Development

[Architecture](docs/ARCHITECTURE.md) · [Inventory](docs/PHYSICAL_INVENTORY.md) ·
[Anatomy](docs/ANATOMY.md) · [Mod schemas](docs/MOD_SCHEMAS.md) ·
[Save formats](docs/SAVES.md) · [HUD](docs/HUD_PRESENTATION.md).

The original detailed control and diagnostic command notes are preserved in
[documentation history](../../docs/history.md). Tests and fixture scenarios
are not production balance. Owner GPU testing is supervised with foreground
60 FPS/background 20 FPS limits; see [validation](../../docs/validation.md).
