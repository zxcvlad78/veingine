# HUD presentation (client-only)

The simulation and remote authority are unchanged. HUD geometry and visual
metadata are loaded through the existing client config AssetServer. An optional
authored `hud_presentation` block enables the adaptive layout. If absent, the
previous six-column icon layout, portrait and status strip remain in use.

```lua
hud_height = 192, map_side = 164, header_height = 44,
hud_presentation = {
  command_width_percent = 28, command_max_px = 64,
  command_columns = 8, command_label_min_px = 44,
  portrait_max_px = 134, clock_width = 138,
  population_width = 84, resource_cell_width = 104,
  help_width = 400, help_font = 16,
},
```

All lengths are logical UI pixels; percentages and bounds are validated by
`client_config_loader`. Adaptive profiles require a HUD height of at least
160 and a header height of at least 36. The panel retains the existing shared
map fit and the same camera/input field boundaries. At least six candidate
columns are allowed for dense menus, but the layout searches the actual
available actions for the largest fitting grid, bounded by the authored
maximum. Inactive actions have no hit rectangle. A label is included only when
the actual button is large enough; clicking the label still invokes the same
presented action ID. Remote HUD uses the same layout, badges and help renderer,
but exposes only data already present in its authoritative projection.

The selected actor's health bar is below the actual rendered portrait, not
painted over the face. The local physical equipment summary is a bounded
read-only visit of actual equipped resources, with an explicit overflow count;
opening its header uses the existing real inventory popup. No pooled actor
storage, invented equipment slots, duplicated authority, or hidden
multiplayer inventory is introduced. Base damage and reach display the
actual Attack component, not a prediction of damage after defenses.

Long contextual help moves to one passive, word-wrapped popup outside the
HUD bands. Labels and help remain authored, including localized text.
`ui_wrap_text_line` returns UTF-8 byte spans and consumes at least one scalar
when a single glyph is too wide, so it cannot stall on a narrow field.
Normal unhovered frames do not allocate or build help text.

Visual target: a clear RTS command grid with Warcraft III-scale icon hierarchy
and WoW-style readable labels. This changes presentation and actual keyboard/
mouse access, not final character, terrain, or decorative atlas art.
