# Plants vs. Zombies — C++ & SFML DSA Project

A 2D **Plants vs. Zombies** defense game built in **C++** and **SFML** as a Data Structures and Algorithms (DSA) coursework project. The game combines real-time grid simulation, level progression, coin-based plant buying and upgrading, streaming background music, and persistent score history backed by a Binary Search Tree.

> **Project Scope Note:** Built as an academic DSA course project with a focused feature set—including a 5x9 lawn grid, Column 0 plant defense and upgrades, three progression levels (**Easy**, **Medium**, **Hard**), background music playback, and score tracking—rather than a full commercial release.

---

## Gameplay Features

* **Multi-Screen Interface with Stack Navigation:** Move between the **Main Menu** (`Play`, `How to Play`, `High Scores`, `Exit`), **Play Screen**, scrollable **How to Play** guide, and scrollable **High Scores** history screen using `Esc` or the `< Back` button.
* **Three Progressive Difficulty Levels (`Easy` -> `Medium` -> `Hard`):**
  * **Easy:** 5 zombies, slower movement (`24.0` px/s base), longer spawn intervals (`3.6s`), and `100` starting coins.
  * **Medium:** 9 zombies, faster movement (`34.0` px/s base), shorter spawn intervals (`2.3s`), and `110` starting coins.
  * **Hard:** 14 zombies, fastest movement (`46.0` px/s base), tightest spawn intervals (`1.45s`), and `125` starting coins.
  * Losing a level lets you replay that same level to clear it and advance.
* **Plant Placement & Upgrades on Column 0:**
  * Starts with a defensive plant on Row 3 (index `2`), Column `0`.
  * **Buy Plant (`50` Coins):** Click a Column `0` tile or use the top HUD **Buy Plant** button to place a new plant (`120` HP, `28` damage, `1.25s` cooldown).
  * **Upgrade Plant (`75` Coins):** Increase a plant's strength level (`Lv.1`, `Lv.2`, ...), attack damage (`+18`), max HP (`+35`), and firing speed (clamped at a minimum `0.55s` cooldown).
* **Zombie Archetypes & Combat:**
  * Includes **Walker** (`FRONT_WALKER`), **Disco** (`FRONT_DISCO`), and **Bruiser** (`FRONT_BRUISER`) zombies with distinct stats, colors, shambling animations, hit flashes, and health bars.
  * Zombies march left along rows defended by plants, bite plants in Column `0`, award coins and score on defeat, and trigger a level loss if they breach past Column `0`.
* **Streaming Background Music (`sf::Music`):** Streams background audio continuously from disk with looping and clean shutdown when exiting.
* **Persistent High Scores & Level History:** Appends completed/exited level results (`Name|Level|Score|Date|Time`) to `highscores_backup.txt` and displays them ranked from highest to lowest score.

---

## Data Structures & Algorithms Implemented

1. **Singly Linked List (`ProjectileNode`, `pushProjectile`, `clearProjectiles`)**
   * **Role:** Tracks active green plant projectiles moving right and zombie bite-wave effects moving left.
   * **Why chosen:** Projectiles spawn and disappear frequently due to collisions or leaving screen bounds; pointer unlinking and `delete` avoid shifting elements in contiguous arrays, with $O(1)$ head insertion and $O(N)$ per-frame traversal/collision checks.

2. **Binary Search Tree + File Persistence (`ScoreNode`, `PlayerRecord`, `insertScoreBST`, `collectScoresDescending`, `clearScoreBST`)**
   * **Role:** Loads score history from `highscores_backup.txt`, inserts records into a BST ordered by `score` (`left` for lower scores, `right` for higher/equal scores), and traverses **Right -> Root -> Left** (reverse in-order) to produce a descending leaderboard.
   * **Why chosen:** Combines disk persistence across sessions with structured tree ordering; insertion takes $O(h)$ ($O(\log N)$ balanced, $O(N)$ skewed) and collection takes $O(N)$.

3. **Stack (`std::stack<ScreenState>`)**
   * **Role:** Manages screen transitions across `Main_Menu`, `Play_Screen`, `How_to_Play_screen`, and `High_Scores`.
   * **Why chosen:** Last-In, First-Out (LIFO) behavior naturally returns the player to the previous screen when pressing `Esc` or clicking `< Back`.

4. **2D Array (`lawnGrid[5][9]`) + FIFO Queue (`std::queue<ZombieSpawnSpec>`)**
   * **Role:** `lawnGrid[5][9]` stores `sf::FloatRect` tile bounds for a 5-row by 9-column lawn with $O(1)$ row/column indexing, while `zombieQueue` holds upcoming zombie spawn specs in First-In, First-Out wave order.
   * **Why chosen:** Direct 2D indexing fits a fixed grid layout cleanly, and a FIFO queue preserves deterministic wave ordering per difficulty level.

---

## Controls

| Action | Control |
| :--- | :--- |
| Select / Buy plant in Column 0 | **Left-Click** on a Column `0` grid tile (or use **Buy Plant (50)** in top HUD) |
| Upgrade selected row's plant | **Left-Click** **Upgrade (75)** in the top HUD bar |
| Scroll How to Play / High Scores | **Mouse Wheel** or **Up / Down Arrow** keys |
| Go back to previous screen | **Esc** key or **Left-Click** `< Back` |
| Next level / Replay level | **Left-Click** the outcome button shown at level end |

---

## Project Structure & Required Assets

* `PlantsVsZombies.cpp` — Complete C++ / SFML source code containing data structures, game loop, HUD, and rendering.
* `highscores_backup.txt` — Auto-generated/appended pipe-delimited score history file (`Name|Level|Score|Date|Time`).

### File Paths Expected in `PlantsVsZombies.cpp`
Update these paths in `main()` to match your local machine before compiling:

* **Background Music (`MUSIC_FILE_PATH`):** `"D:/Grasswalk.ogg"` (used with `sf::Music`)
* **Front Page Background:** `"D:/background_frontpage.jpg"`
* **Lawn Background:** Checks `"level_bg.jpg"` first, then falls back to `"D:/level_bg.jpg"` (adjust extension/path if using `.png` or another folder)
* **Font:** `"D:/The Macabre.ttf"`

---

## Building & Running (C++ & SFML)

1. Install **SFML** (Graphics, Window, and Audio modules) and configure include/library paths in your C++ IDE (such as Visual Studio on Windows).
2. Link the SFML libraries for your build configuration:
   * **Debug:** `sfml-graphics-d.lib`, `sfml-window-d.lib`, `sfml-audio-d.lib`, `sfml-system-d.lib`
   * **Release:** `sfml-graphics.lib`, `sfml-window.lib`, `sfml-audio.lib`, `sfml-system.lib`
3. Ensure required SFML runtime `.dll` files (including audio/OpenAL DLLs if needed by your SFML setup) are accessible next to your compiled executable, and place your font, image, and `.ogg` music files at the configured paths.
4. Build and run the project.

---

## License

This project is licensed under the **MIT License** — see the `LICENSE` file for details.
