# UI prefabs

An interface is a prefab (`Assets/Ui/Pause.swimprefab`): entities with the components of the category "Interface"
(`Engine/Components/UiElements.h`). A person arranges it in the editor; the game's code opens it by its path and says what is in
it, by the names of the elements. The code has no positions, colours or sizes.

| Component | What it is |
|---|---|
| UI Screen | The canvas, on the top entity: on the screen or in the world, the size it was drawn for (`Reference`), its order |
| UI Element | A box: anchors or a place in a row or column, size, margins, background, border, opacity |
| UI Text | Text in it. `Font`: empty, `Bold`, `Mono`, or one the game registered |
| UI Picture | A picture file, or one the game's code paints (`Made`). Nine-slice, tiles, scrolling tiles |
| UI Button | Button, checkbox (child `Mark`), slider (children `Track`, `Fill`, `Thumb`) or bar (child `Fill`). `Command`: a console line it runs |
| UI Looks | Colours while it, or the button it lies in, is pointed at, focused or pressed. Clear colours change nothing |
| UI Enter, UI Exit | Where it comes from when the interface is shown, and goes when it is hidden. `Stagger`: those beside it one by one |
| UI Cue | A movement the game asks for by name: a number that jumps, a panel that shakes |
| UI Loop | A movement all the time |

A box that is as large as its content (`Width` and `Height`: Content) counts only children that are placed In Line. Anchored ones lie
over it and do not make it larger.

## In the editor

- Assets, New asset, **UI Prefab** makes one and opens it. A double click on any UI prefab opens it by itself; `<` goes back.
- **Create, UI ...** (or the menu of an entity) adds a screen, panel, text, picture, button or bar to what is selected. A picture
  dropped from the Assets panel becomes a UI Picture.
- Click selects, dragging moves, the eight handles size, the arrows nudge by 1 (Shift: 10), Alt+click selects what it lies in.
  Everything is an undo step.
- **Screen** shows it on screens of other shapes: 16:9, 21:9, 16:10, 4:3, 9:16.
- **Motion** plays how it comes and goes, and each cue. **Animate** runs the loops.
- In a scene, View, Interfaces shows or hides them while editing.
- Saving a prefab changes it in the running game at once, and in every prefab that has it in it.

## In a game

```cpp
#include "Engine/Runtime/UiPage.h"

hud = std::make_unique<Engine::UiPage>(scene, "Assets/Ui/Hud.swimprefab"); // Not longer than the scene.
(*hud)->SetText("Lap", "2 / 3");
(*hud)->SetValue("Boost", 0.4f);                    // A bar.
(*hud)->SetVisible("Finish", false);
(*hud)->OnClick("Resume", [this] { Resume(); });
(*hud)->Play("Hit");                                // Every UI Cue with that name.
(*hud)->Hide([this] { closing = true; });           // The movements out, then this.
hud->Update(dt);                                    // Every frame.
```

- Names: `"Lap"`, or with what it lies in, `"Standings/Lap"`. A name that is not there does nothing: somebody may have taken the element
  out. What the game said is kept when the prefab changes.
- Lists: `Repeat("Row", n)` makes the element a pattern and puts `n` of it in its place; `GetRow("Row", i)` is a view of one, in which
  `""` is the row itself. Without the element in the prefab it is a row that nobody sees.
- A UI prefab placed in a scene shows by itself: `Engine::GetSceneUi(scene, entity)` is its view.
- Loading cards: `LoadingCard::UsePrefab` in `Build`, `GetView()` afterwards.
- Fonts and painted pictures, in `SWIM_GAME`: `types.Font("Race Display", maker)`, `types.Picture("Race Hazard", maker)`.
- An export takes every UI prefab along, with its pictures.
- Below it is the retained document (docs/TextAndUi.md): `UiPage::GetDocument()` with `view.Find(name)` for what this does not have.
