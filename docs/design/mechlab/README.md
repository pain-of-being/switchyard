# MechLab workbench proposal

Open [the interactive prototype](index.html) in a browser. The sample bays use the Timber Wolf Prime and Victor Dragon Slayer stock mounts, weapons and armor. The hangar portraits are from Switchyard. Edits last until the page is reloaded.

## The fitting loop

**Pick a weapon → see where it fits → preview the replacement → stage the change.** Picking a mount first leads to the same preview. A leg selection or an incompatible socket should never hide a weapon that fits elsewhere on this mech.

| Area | Player question | Proposed behavior |
| --- | --- | --- |
| Chassis | Which mech am I editing? | Keep its name, model and remaining mass visible. “Switch mech” opens owned bays and preserves each draft. “Locate mounts” connects section names to the model. |
| Installed loadout | Where is my equipment? | Group named hardpoints by body section, with their current occupants. Selecting an item marks valid destinations. “Move / swap” previews both outcomes for fitted guns. |
| Catalog | What can I put on it? | Search the entire mech’s catalog. Each weapon shows its mount count, range and mass. Picking an incompatible family while a mount is selected takes the pilot to the valid destinations. |
| Draft | What did I change, and can I deploy? | Keep Undo and Review visible. Show the outgoing and incoming items, total mass and its change. Overweight drafts remain editable; applying requires a legal fit. |

**Try it.** On the stock Timber Wolf, choose Large pulse laser, then the left arm’s ER medium laser. Preview the 5-ton increase and stage it. Review shows how far over 75 tons the draft sits. Undo restores the original weapon. Then select an installed arm laser and use Move / swap to exchange the medium and large lasers without changing total mass.

## Scope for the Unreal version

1. **Build the weapon workflow first.** Use the existing loadout dry run for each destination, including occupied mounts, the current OmniPods and chassis restrictions. Keep the global compatibility filter. Pointer, keyboard and optional drag gestures should all reach the same explicit placement operation. Dropping on empty space should cancel. Use a visible Remove action.
2. **Put each kind of adjustment in its own workspace.** Armor needs numerical front/rear controls and a shared section budget. Ammo needs rounds, bin locations and the existing automatic/manual policy. Use a Systems view for engine, sinks, structure and armor material. Give OmniPods a section-specific before/after preview listing lost mounts and displaced items. Keep weapon groups tied to physical mounts.
3. **Promote the draft handling.** Key drafts by owned bay. Show proposed mass, per-section critical slots, cooling and speed using the live model. A failed validation should name the cause and link to the affected section. Keep Apply separate from Deploy. An overweight build should never silently lose armor or ammunition.

At 1280 × 720 the prototype scrolls the loadout and catalog independently and keeps the draft controls visible. On smaller screens those panels stack. The HTML exercises replacement, swaps, manual ammo, armor, overweight handling, undo and per-bay drafts. Critical-slot validation, automatic ammo, movable 3D preview, systems and OmniPods belong to the native implementation.

## Decisions from the design review

Claude flagged silent replacements and proposed showing all legal destinations and the fate of the displaced weapon. Gemini proposed a dedicated catalog, a single section inspector and accepting overweight edits while blocking Apply. The prototype keeps a list of physical mounts alongside an optional locator on the mech so a pilot can fit a gun even when the model obscures a mount. The mass breakdown leaves the choice of what to remove with the player.

For the first playtest, ask a pilot to fit a gun to the other arm, recover from an overweight edit and switch bays without losing a draft. Watch where they hesitate and whether they can predict which weapon will move before confirming.
