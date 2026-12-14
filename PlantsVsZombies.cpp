#include <SFML/Graphics.hpp> // SFML graphics module: window, textures, sprites, shapes, text, events
#include <SFML/Audio.hpp>    // SFML audio module: sf::Music for streaming background music from disk
#include <string>            // std::string for labels, file paths, and player/level text
#include <stack>             // std::stack (LIFO) for screen navigation history
#include <vector>            // std::vector (dynamic array) for active zombies, guide text, and sorted scores
#include <queue>             // std::queue (FIFO) for upcoming zombie spawn wave per level
#include <algorithm>         // std::min, std::max for clamping scroll offsets, timers, and stats
#include <fstream>           // std::ifstream / std::ofstream for reading/writing highscores_backup.txt
#include <sstream>           // std::stringstream / std::ostringstream for parsing '|' delimited lines and formatting dates/times
#include <ctime>             // std::time, std::tm, localtime_s for system date/time stamps
#include <iomanip>           // std::put_time for formatting YYYY-MM-DD and HH:MM:SS
#include <cmath>             // std::sin, std::abs for breathing/bobbing, shambling, and hit/collision checks

using namespace std;

// ============================================================================
// DSA 1: Singly Linked List Node for Active Projectiles / Attack Effects
// ============================================================================
// - Each node stores one active projectile (green pea shot moving right) or
//   zombie attack wave/pulse (gray/purple effect moving left).
// - Why a Singly Linked List? Projectiles are created and destroyed frequently
//   mid-frame as they hit zombies or go off-screen. Removing a node only updates
//   pointers (`prev->next = curr->next` or `head = curr->next`) and frees memory,
//   avoiding shifting elements like an array/vector would.
// - Insertion at head: O(1) time. Traversal/collision check: O(N) where N is
//   the number of active projectiles on screen.
struct ProjectileNode {
	bool isPlantShot;      // true = Green plant projectile (moves right), false = Zombie attack/wave (moves left)
	int row;               // Lawn grid row index (0..4) so collisions only happen on the same lane
	float x;               // World X coordinate in pixels
	float y;               // World Y coordinate in pixels
	float speed;           // Horizontal velocity in pixels per second (+ right, - left)
	float damage;          // Damage dealt on impact (0 for visual zombie pulse)
	sf::Color color;       // Green for plants; Gray or Purple for zombies
	ProjectileNode* next;  // Pointer to next node in the singly linked list (nullptr at tail)

	// Constructor initializes all fields cleanly using a member initializer list
	ProjectileNode(bool plantShot, int r, float px, float py, float spd, float dmg, sf::Color col)
		: isPlantShot(plantShot), row(r), x(px), y(py), speed(spd), damage(dmg), color(col), next(nullptr) {}
};

// Linked List helper: Prepend (insert at front) a new projectile node in O(1) time
// Takes `head` by reference (`ProjectileNode*&`) so caller's head pointer updates directly.
void pushProjectile(ProjectileNode*& head, bool isPlantShot, int row, float x, float y, float speed, float damage, sf::Color col) {
	ProjectileNode* newNode = new ProjectileNode(isPlantShot, row, x, y, speed, damage, col);
	newNode->next = head; // Link new node to previous first node
	head = newNode;       // Update head to point to the new node
}

// Linked List helper: Traverse and delete every node to prevent heap memory leaks
// Called on cleanup/exit and whenever a level resets/rebuilds.
void clearProjectiles(ProjectileNode*& head) {
	while (head != nullptr) {
		ProjectileNode* temp = head; // Save current node address before advancing
		head = head->next;           // Move head forward
		delete temp;                 // Free dynamically allocated node
	}
}

// ============================================================================
// DSA 2: Binary Search Tree (BST) + File Backup for Player & Level History
// ============================================================================
// - Persistent storage: Records are appended to "highscores_backup.txt" using
//   pipe-separated format: Name|Level|Score|Date|Time.
// - In-memory structure: A Binary Search Tree ordered by `score` (`left` has
//   lower scores, `right` has equal or higher scores).
// - Why BST + File? File persistence keeps history across program restarts, while
//   BST insertion + reverse in-order traversal (Right -> Root -> Left) naturally
//   retrieves records from highest score to lowest score.
// - Time Complexity: O(h) per insertion (O(log N) for balanced tree, O(N) worst
//   case if scores arrive already sorted/skewed), O(N) to collect all records.
struct PlayerRecord {
	string name;
	string level; // "Easy", "Medium", or "Hard"
	int score;
	string date;  // YYYY-MM-DD
	string time;  // HH:MM:SS
};

struct ScoreNode {
	PlayerRecord data; // Stored score history entry
	ScoreNode* left;   // Pointer to subtree with lower scores
	ScoreNode* right;  // Pointer to subtree with higher/equal scores

	ScoreNode(const PlayerRecord& rec) : data(rec), left(nullptr), right(nullptr) {}
};

// Recursively inserts a PlayerRecord into the BST based on `rec.score`
void insertScoreBST(ScoreNode*& node, const PlayerRecord& rec) {
	if (node == nullptr) {
		node = new ScoreNode(rec); // Base case: empty spot found, create new leaf node
		return;
	}
	if (rec.score < node->data.score) {
		insertScoreBST(node->left, rec);  // Smaller score goes left
	}
	else {
		insertScoreBST(node->right, rec); // Higher (or equal) score goes right
	}
}

// Reverse In-Order Traversal (Right -> Root -> Left)
// Reversing it (Right -> Root -> Left) visits largest scores first for the leaderboard.
void collectScoresDescending(ScoreNode* node, vector<PlayerRecord>& out) {
	if (node == nullptr) return;
	collectScoresDescending(node->right, out); // 1. Higher scores first
	out.push_back(node->data);                 // 2. Current node
	collectScoresDescending(node->left, out);  // 3. Lower scores last
}

// Post-order style cleanup: frees left subtree, right subtree, then current node
// Must free children first so we don't lose pointers to them.
void clearScoreBST(ScoreNode*& node) {
	if (node == nullptr) return;
	clearScoreBST(node->left);
	clearScoreBST(node->right);
	delete node;
	node = nullptr; // Reset pointer to avoid dangling pointer
}

// ============================================================================
// Game Entities: Plant (in Column 0 of 2D Lawn Grid) & Active Zombie
// ============================================================================

// Represents a defensive plant slot on the far-left column (Column 0) of one row
struct PlantSlot {
	bool occupied = false;       // True if a plant is placed in this row's Column 0
	float hp = 100.f;            // Current health points
	float maxHp = 100.f;         // Maximum health points (increases when upgraded)
	int strengthLevel = 1;       // Upgrade level (1, 2, 3, ...)
	float attackDamage = 25.f;   // Damage dealt per green projectile fired
	float shootCooldown = 1.35f; // Seconds between shots (decreases slightly on upgrade)
	float shootTimer = 0.4f;     // Countdown timer until next shot is allowed
	float animPhase = 0.f;       // Phase angle passed to sin() for gentle idle bobbing
	float recoilTimer = 0.f;     // Remaining time for firing recoil or hit/upgrade flash
};

// Different zombie types used across Easy, Medium, and Hard waves
enum class ZombieArchetype {
	FRONT_WALKER,  // Gray zombie from front-page art
	FRONT_DISCO,   // Purple disco zombie from front-page art
	FRONT_BRUISER  // Tougher purple/dark zombie for higher pressure
};

// Blueprint/template pushed into the FIFO zombie queue before spawning on the lawn
struct ZombieSpawnSpec {
	ZombieArchetype type;
	float hp;
	float speed;
	float attackDamage;
	float attackInterval;
	int coinReward;
	int scoreReward;
	sf::Color tintColor;
};

// Represents a zombie currently active and moving on the lawn grid
struct ActiveZombie {
	ZombieArchetype type;
	int row;              // Grid row (0..4)
	float x;              // World X position (starts on right col 8, walks left toward col 0)
	float y;              // World Y position (centered in its grid row)
	float hp;             // Remaining health
	float maxHp;          // Starting health (used to calculate health bar ratio)
	float speed;          // Grid-aligned walk speed (pixels/sec)
	float attackDamage;   // Damage dealt to plant on each bite
	float attackInterval; // Seconds between zombie attacks while biting a plant
	float attackTimer;    // Countdown timer until next bite
	int coinReward;       // Coins awarded to player when defeated
	int scoreReward;      // Base score awarded when defeated
	sf::Color tintColor;  // Gray or Purple palette inspired by front-page art
	float walkPhase;      // Animation phase for shambling bob and tilt
	float hitFlashTimer;  // Brief white highlight timer when struck by a projectile
	bool alive;           // False once HP drops to <= 0
};

int main() {
	// Query desktop resolution and size window proportionally (90% width, 85% height)
	sf::VideoMode desktop = sf::VideoMode::getDesktopMode();
	unsigned int winWidth = static_cast<unsigned int>(desktop.width * 0.90f);
	unsigned int winHeight = static_cast<unsigned int>(desktop.height * 0.85f);

	// Fallback minimum dimensions in case desktop size is unusually small
	if (winWidth < 800 || winHeight < 500) {
		winWidth = 1200;
		winHeight = 700;
	}

	// Create main SFML render window and cap frame rate at 60 FPS for consistent simulation
	sf::RenderWindow window(
		sf::VideoMode(winWidth, winHeight),
		"Plants vs. Zombies === DSA Project"
	);
	window.setFramerateLimit(60);

	// Center the window on the desktop screen
	int posX = static_cast<int>((desktop.width - winWidth) / 2);
	int posY = static_cast<int>((desktop.height - winHeight) / 2);
	window.setPosition(sf::Vector2i(posX, posY));

	// ------------------------------------------------------------------------
	// Background Music Setup (sf::Music)
	// ------------------------------------------------------------------------
	const string MUSIC_FILE_PATH = "D:/Grasswalk.ogg";

	sf::Music bgMusic;
	bool musicLoaded = false;
	if (!MUSIC_FILE_PATH.empty()) {
		musicLoaded = bgMusic.openFromFile(MUSIC_FILE_PATH); // Attempt to open stream from D:/Grasswalk.ogg
		if (musicLoaded) {
			bgMusic.setLoop(true);   // Loop continuously across menus and gameplay
			bgMusic.setVolume(45.f); // Moderate volume so gameplay visuals/status remain clear
			bgMusic.play();          // Begin streaming playback
		}
	}

	// ------------------------------------------------------------------------
	// Textures: Front Page Background & Level Lawn Background
	// ------------------------------------------------------------------------
	sf::Texture bgTexture;
	bgTexture.loadFromFile("D:/background_frontpage.jpg");
	sf::Sprite bgSprite(bgTexture);

	// Try local path first, then D:/ fallback for the gameplay lawn background
	sf::Texture levelBgTexture;
	bool levelBgLoaded = levelBgTexture.loadFromFile("D:/level_bg.png");
	if (!levelBgLoaded) {
		levelBgLoaded = levelBgTexture.loadFromFile("D:/level_bg.png");
	}
	sf::Sprite levelBgSprite;
	if (levelBgLoaded) {
		levelBgSprite.setTexture(levelBgTexture);
	}

	// Lambda helper: scales a sprite so its full texture fits width `w` and height `h`
	auto fitSpriteToWindow = [](sf::Sprite& spr, const sf::Texture& tex, float w, float h) {
		sf::Vector2u textSize = tex.getSize();
		if (textSize.x > 0 && textSize.y > 0) {
			spr.setScale(w / static_cast<float>(textSize.x), h / static_cast<float>(textSize.y));
			spr.setPosition(0.f, 0.f);
		}
		};

	fitSpriteToWindow(bgSprite, bgTexture, static_cast<float>(winWidth), static_cast<float>(winHeight));
	if (levelBgLoaded) {
		fitSpriteToWindow(levelBgSprite, levelBgTexture, static_cast<float>(winWidth), static_cast<float>(winHeight));
	}

	// ------------------------------------------------------------------------
	// Font & Main Menu Text Buttons
	// ------------------------------------------------------------------------
	sf::Font font;
	bool fontloaded = font.loadFromFile("D:/The Macabre.ttf");

	struct MenuButton {
		sf::Text label;
	};

	const string buttonLabels[4] = {
		"Play",
		"How to Play",
		"High Scores",
		"Exit"
	};

	// Initialize style properties for each of the 4 main menu options
	MenuButton menuButtons[4];
	for (int i = 0; i < 4; ++i) {
		if (fontloaded) {
			menuButtons[i].label.setFont(font);
			menuButtons[i].label.setString(buttonLabels[i]);
			menuButtons[i].label.setFillColor(sf::Color::Yellow);
			menuButtons[i].label.setOutlineColor(sf::Color::Black);
			menuButtons[i].label.setOutlineThickness(3.f);
			menuButtons[i].label.setStyle(sf::Text::Bold);
		}
	}

	// Responsively computes button font size, origin (center), and position from window size
	auto layoutButtons = [&](float w, float h) {
		float boxX = w * 0.39f;
		float boxW = w * 0.24f;
		float startY = h * 0.36f;
		float totalHeight = h * 0.44f;
		float Gap = h * 0.03f;
		float slotH = (totalHeight - Gap * 3.f) / 4.f;

		unsigned int charSize = static_cast<unsigned int>(slotH * 0.52f);
		if (charSize < 23) {
			charSize = 23;
		}

		for (int i = 0; i < 4; ++i) {
			float slotCenterY = startY + i * (slotH + Gap) + slotH / 2.f;

			if (fontloaded) {
				menuButtons[i].label.setCharacterSize(charSize);
				sf::FloatRect textBounds = menuButtons[i].label.getLocalBounds();
				// Center origin on text bounds so setPosition places the exact center of the text
				menuButtons[i].label.setOrigin(
					textBounds.left + textBounds.width / 2.f,
					textBounds.top + textBounds.height / 2.f
				);
				menuButtons[i].label.setPosition(boxX + boxW / 2.f, slotCenterY);
			}
		}
		};

	layoutButtons(static_cast<float>(winWidth), static_cast<float>(winHeight));

	// ------------------------------------------------------------------------
	// DSA 3: Stack for Screen Navigation (3 sub-screens + Main_Menu)
	// ------------------------------------------------------------------------
	// - Navigating into a screen pushes onto `screenStack` (`push`).
	// - Pressing Escape or clicking "< Back" pops the top screen (`pop`),
	//   naturally returning to the previous screen in LIFO (Last-In, First-Out) order.
	enum class ScreenState {
		Main_Menu,
		Play_Screen,
		How_to_Play_screen,
		High_Scores
	};

	stack<ScreenState> screenStack;
	screenStack.push(ScreenState::Main_Menu); // Start at Main Menu

	// Shared "< Back" button rendered on sub-screens
	sf::Text backButton;
	if (fontloaded) {
		backButton.setFont(font);
		backButton.setString("< Back");
		backButton.setCharacterSize(26);
		backButton.setFillColor(sf::Color::Yellow);
		backButton.setOutlineColor(sf::Color::Black);
		backButton.setOutlineThickness(2.5f);
		backButton.setStyle(sf::Text::Bold);
		backButton.setPosition(24.f, 18.f);
	}

	// ------------------------------------------------------------------------
	// How to Play Screen (Scrollable Structured Vector)
	// ------------------------------------------------------------------------
	struct GuideLine {
		string text;
		int indentLevel; // 0 = main title/section, 1 = sub-item, 2 = bullet detail
		bool isHeading;
	};

	// Static structured instructions stored in a std::vector for easy scrolling & rendering
	const vector<GuideLine> guideLines = {
		{ "HOW TO PLAY - PLANTS VS. ZOMBIES", 0, true },
		{ "1. OBJECTIVE & CORE GAMEPLAY", 0, true },
		{ "Stop zombies from marching across the lawn grid.", 1, false },
		{ "Plants sit strictly on the left end (Column 0) of each row.", 2, false },
		{ "Zombies enter from the right in rows that have a plant in front.", 2, false },
		{ "2. COINS, PLANTS & UPGRADES", 0, true },
		{ "Defeat zombies to earn Coins and Score.", 1, false },
		{ "Buy Plant (50 Coins): Add a plant to an empty row end.", 2, false },
		{ "Upgrade Plant (75 Coins): Boost plant strength & projectile power.", 2, false },
		{ "3. LEVELS & PROGRESSION", 0, true },
		{ "Easy -> Medium -> Hard progression.", 1, false },
		{ "Easy: Fewer zombies, slower pace, longer spawn intervals.", 2, false },
		{ "Medium: More zombies, faster pace, shorter intervals.", 2, false },
		{ "Hard: Largest waves, fastest pace, tightest intervals.", 2, false },
		{ "Lose a level? Replay that same level until you clear it.", 1, false },
		{ "4. CONTROLS", 0, true },
		{ "Click [Buy Plant] or [Upgrade Plant] in the top bar.", 1, false },
		{ "Click Column 0 tiles to place/select; Mouse Wheel / Arrows to scroll.", 1, false },
		{ "Press Esc or click < Back to return to menu.", 1, false }
	};

	// Parallel vector of sf::Text objects matching each GuideLine entry
	vector<sf::Text> guideTexts(guideLines.size());
	for (size_t i = 0; i < guideLines.size(); ++i) {
		if (fontloaded) {
			guideTexts[i].setFont(font);
			string prefix = (guideLines[i].indentLevel == 2) ? "- " : "";
			guideTexts[i].setString(prefix + guideLines[i].text);

			// Color-code hierarchy: Cyan for top headings, Yellow for sub-headings, White for body
			if (guideLines[i].indentLevel == 0) {
				guideTexts[i].setFillColor(sf::Color::Cyan);
				guideTexts[i].setStyle(sf::Text::Bold);
			}
			else if (guideLines[i].indentLevel == 1 && guideLines[i].isHeading) {
				guideTexts[i].setFillColor(sf::Color::Yellow);
				guideTexts[i].setStyle(sf::Text::Bold);
			}
			else {
				guideTexts[i].setFillColor(sf::Color::White);
			}

			guideTexts[i].setOutlineColor(sf::Color::Black);
			guideTexts[i].setOutlineThickness(2.5f);
		}
	}

	// Semi-transparent dark overlay to improve text readability over background images
	sf::RectangleShape guideOverlay;
	guideOverlay.setFillColor(sf::Color(0, 0, 0, 175));

	// Scroll state variables for How to Play screen
	float guideScrollOffset = 0.f;
	float guideMaxScroll = 0.f;
	float guideViewTop = 0.f;
	float guideViewBottom = 0.f;
	float guideLeftX = 0.f;
	float guideLineStep = 0.f;

	// Recalculates font sizes, line spacing, and maximum scroll range on resize
	auto layoutHowToPlay = [&](float w, float h) {
		guideOverlay.setSize(sf::Vector2f(w, h));
		guideOverlay.setPosition(0.f, 0.f);
		if (!fontloaded) return;

		guideLeftX = w * 0.14f;
		guideViewTop = h * 0.12f;
		guideViewBottom = h * 0.92f;

		unsigned int baseSize = static_cast<unsigned int>(h * 0.024f);
		if (baseSize < 15) baseSize = 15;
		if (baseSize > 25) baseSize = 25;
		guideLineStep = static_cast<float>(baseSize) * 1.45f;

		for (size_t i = 0; i < guideTexts.size(); ++i) {
			unsigned int sz = baseSize;
			if (i == 0) sz = static_cast<unsigned int>(baseSize * 1.32f);
			else if (guideLines[i].indentLevel == 0) sz = static_cast<unsigned int>(baseSize * 1.14f);
			guideTexts[i].setCharacterSize(sz);
		}

		float totalContentHeight = static_cast<float>(guideLines.size()) * guideLineStep;
		float visibleHeight = guideViewBottom - guideViewTop;
		guideMaxScroll = (totalContentHeight > visibleHeight) ? (totalContentHeight - visibleHeight) : 0.f;
		guideScrollOffset = max(0.f, min(guideScrollOffset, guideMaxScroll));
		};

	// Applies current `guideScrollOffset` and `indentLevel` to each text line's Y/X coordinates
	auto updateGuidePositions = [&]() {
		if (!fontloaded) return;
		float currentY = guideViewTop - guideScrollOffset;
		for (size_t i = 0; i < guideTexts.size(); ++i) {
			float indentX = guideLeftX + guideLines[i].indentLevel * 28.f;
			guideTexts[i].setPosition(indentX, currentY);
			currentY += guideLineStep;
		}
		};

	layoutHowToPlay(static_cast<float>(winWidth), static_cast<float>(winHeight));
	updateGuidePositions();

	// ------------------------------------------------------------------------
	// Backup File & BST Manager (Includes Game Level in Every Record)
	// ------------------------------------------------------------------------
	const string BACKUP_FILE = "highscores_backup.txt";
	ScoreNode* scoreRoot = nullptr;     // Root pointer of the in-memory score BST
	vector<PlayerRecord> sortedRecords; // Flattened descending list populated via reverse in-order traversal

	// Returns formatted current local date ("YYYY-MM-DD") and time ("HH:MM:SS")
	auto getCurrentDateTime = []() -> pair<string, string> {
		time_t now = time(nullptr);
		tm localTm{};
		localtime_s(&localTm, &now); // Thread-safe MSVC local time conversion

		ostringstream dateStream, timeStream;
		dateStream << put_time(&localTm, "%Y-%m-%d");
		timeStream << put_time(&localTm, "%H:%M:%S");
		return { dateStream.str(), timeStream.str() };
		};

	// Reads `highscores_backup.txt`, rebuilds the BST from scratch, and extracts sorted records
	auto loadBackupRecords = [&]() {
		clearScoreBST(scoreRoot);
		sortedRecords.clear();

		ifstream inFile(BACKUP_FILE);
		if (!inFile.is_open()) return;

		string line;
		while (getline(inFile, line)) {
			if (line.empty()) continue;
			stringstream ss(line);
			string name, levelStr, scoreStr, dateStr, timeStr;

			// Parse 5 pipe-delimited fields per line
			if (getline(ss, name, '|') &&
				getline(ss, levelStr, '|') &&
				getline(ss, scoreStr, '|') &&
				getline(ss, dateStr, '|') &&
				getline(ss, timeStr)) {
				PlayerRecord rec;
				rec.name = name;
				rec.level = levelStr;
				rec.score = stoi(scoreStr);
				rec.date = dateStr;
				rec.time = timeStr;
				insertScoreBST(scoreRoot, rec);
			}
		}
		inFile.close();
		collectScoresDescending(scoreRoot, sortedRecords);
		};

	// Appends one level result to the backup file and refreshes the BST + sorted vector
	auto saveLevelRecordToHistory = [&](const string& playerName, const string& levelName, int levelScore) {
		auto dt = getCurrentDateTime();
		ofstream outFile(BACKUP_FILE, ios::app); // Open in append mode so past records are preserved
		if (outFile.is_open()) {
			outFile << playerName << "|" << levelName << "|" << levelScore << "|" << dt.first << "|" << dt.second << "\n";
			outFile.close();
		}
		loadBackupRecords();
		};

	// Seed default sample entries only if the backup file does not exist yet
	{
		ifstream checkFile(BACKUP_FILE);
		bool exists = checkFile.good();
		checkFile.close();

		if (!exists) {
			saveLevelRecordToHistory("Ammara", "Easy", 300);
			saveLevelRecordToHistory("Guest_Player", "Medium", 520);
		}
		else {
			loadBackupRecords();
		}
	}

	// Scroll bounds for the High Scores table
	float hsScrollOffset = 0.f;
	float hsMaxScroll = 0.f;
	float hsViewTop = static_cast<float>(winHeight) * 0.25f;
	float hsViewBottom = static_cast<float>(winHeight) * 0.90f;

	// ------------------------------------------------------------------------
	// DSA 4: 2D Array Lawn Grid (5 Rows x 9 Columns) + Zombie Queue
	// ------------------------------------------------------------------------
	// - The lawn is modeled as a fixed 5x9 2D array (`lawnGrid[row][col]`) of
	//   sf::FloatRect bounding boxes, giving O(1) direct indexing for any tile.
	// - Column 0 is the defensive line where plants are placed/upgraded.
	// - Columns 0..8 define the horizontal lanes along which zombies march left.
	const int GRID_ROWS = 5;
	const int GRID_COLS = 9;

	sf::FloatRect lawnGrid[GRID_ROWS][GRID_COLS];
	float gridStartX = 0.f;
	float gridStartY = 0.f;
	float cellW = 0.f;
	float cellH = 0.f;

	// Computes tile rectangles proportionally inside the lawn area of `level_bg.jpg`
	auto layoutLawnGrid = [&](float w, float h) {
		gridStartX = w * 0.255f;
		gridStartY = h * 0.235f;
		float gridTotalW = w * 0.485f;
		float gridTotalH = h * 0.655f;

		cellW = gridTotalW / static_cast<float>(GRID_COLS);
		cellH = gridTotalH / static_cast<float>(GRID_ROWS);

		for (int r = 0; r < GRID_ROWS; ++r) {
			for (int c = 0; c < GRID_COLS; ++c) {
				lawnGrid[r][c] = sf::FloatRect(
					gridStartX + c * cellW,
					gridStartY + r * cellH,
					cellW,
					cellH
				);
			}
		}
		};

	layoutLawnGrid(static_cast<float>(winWidth), static_cast<float>(winHeight));

	// One PlantSlot per row (placed in Column 0)
	PlantSlot rowPlants[GRID_ROWS];
	int selectedPlantRow = 0; // Currently selected/highlighted row in Column 0
	const int PLANT_BUY_COST = 50;
	const int PLANT_UPGRADE_COST = 75;

	// Difficulty settings for each progression stage (Easy -> Medium -> Hard)
	struct LevelConfig {
		string name;           // "Easy", "Medium", or "Hard"
		int totalZombies;      // Total zombies enqueued for this level
		float spawnInterval;   // Seconds between zombie spawns from the queue
		float zombieSpeed;     // Base walk speed across grid columns (px/sec)
		float zombieHp;        // Base zombie health
		float zombieAttackDmg; // Damage dealt to plant per bite
		int coinPerKill;       // Coins earned per zombie killed
		int scorePerKill;      // Base score earned per zombie killed
		int startCoins;        // Starting coins for this level
	};

	const LevelConfig levelConfigs[3] = {
		// EASY: 5 zombies, slower movement, longer gap between spawns
		{ "Easy",   5,  3.6f, 24.f, 75.f,  10.f, 25, 100, 100 },
		// MEDIUM: 9 zombies, moderately faster movement, shorter gap
		{ "Medium", 9,  2.3f, 34.f, 105.f, 15.f, 30, 150, 110 },
		// HARD: 14 zombies, fastest movement, tightest gap
		{ "Hard",   14, 1.45f, 46.f, 140.f, 22.f, 35, 220, 125 }
	};

	// Tracks current state of the active level
	enum class LevelOutcome {
		PLAYING,
		WON_LEVEL,
		LOST_LEVEL,
		ALL_CLEARED
	};

	int currentLevelIdx = 0;          // 0 = Easy, 1 = Medium, 2 = Hard
	int playerCoins = 100;
	int levelScore = 0;
	int zombiesKilledInLevel = 0;
	bool levelRecordSavedThisRun = false; // Prevents duplicate score saves for the same level attempt
	LevelOutcome levelOutcome = LevelOutcome::PLAYING;

	// VIVA EXPLANATION:
	// - `zombieQueue` is a FIFO (First-In, First-Out) queue holding zombies waiting
	//   to enter the lawn wave. Each spawn dequeues from the front (`front()` + `pop()`).
	// - `activeZombies` stores zombies currently on the field so we can iterate over all
	//   of them each frame for movement, biting, and projectile collision.
	queue<ZombieSpawnSpec> zombieQueue;
	vector<ActiveZombie> activeZombies;
	ProjectileNode* projectileHead = nullptr; // Head of linked list of active projectiles/effects
	float spawnTimer = 1.5f;
	float globalAnimTime = 0.f;
	string statusBannerText = "";
	float statusBannerTimer = 0.f;

	// Displays a temporary feedback message along the bottom of the play screen
	auto setStatusBanner = [&](const string& msg, float duration = 2.2f) {
		statusBannerText = msg;
		statusBannerTimer = duration;
		};

	// Clears previous wave/projectiles and enqueues zombies tailored to `lvlIdx`
	auto buildZombieQueueForLevel = [&](int lvlIdx) {
		while (!zombieQueue.empty()) {
			zombieQueue.pop();
		}
		activeZombies.clear();
		clearProjectiles(projectileHead);

		const LevelConfig& cfg = levelConfigs[lvlIdx];
		for (int i = 0; i < cfg.totalZombies; ++i) {
			ZombieSpawnSpec spec;
			if (lvlIdx == 0) {
				// Easy: mostly gray front-page walkers, occasional purple disco zombie
				if (i % 4 == 3) {
					spec = { ZombieArchetype::FRONT_DISCO, cfg.zombieHp * 1.15f, cfg.zombieSpeed * 1.05f,
							 cfg.zombieAttackDmg, 1.25f, cfg.coinPerKill + 5, cfg.scorePerKill + 40,
							 sf::Color(155, 80, 210) };
				}
				else {
					spec = { ZombieArchetype::FRONT_WALKER, cfg.zombieHp, cfg.zombieSpeed,
							 cfg.zombieAttackDmg, 1.35f, cfg.coinPerKill, cfg.scorePerKill,
							 sf::Color(145, 155, 150) };
				}
			}
			else if (lvlIdx == 1) {
				// Medium: alternating gray walkers and purple disco zombies
				if (i % 2 == 1) {
					spec = { ZombieArchetype::FRONT_DISCO, cfg.zombieHp * 1.2f, cfg.zombieSpeed * 1.12f,
							 cfg.zombieAttackDmg * 1.1f, 1.1f, cfg.coinPerKill + 10, cfg.scorePerKill + 60,
							 sf::Color(150, 70, 215) };
				}
				else {
					spec = { ZombieArchetype::FRONT_WALKER, cfg.zombieHp, cfg.zombieSpeed,
							 cfg.zombieAttackDmg, 1.2f, cfg.coinPerKill, cfg.scorePerKill,
							 sf::Color(135, 145, 145) };
				}
			}
			else {
				// Hard: dense mix of gray walkers, purple disco zombies, and tough purple bruisers
				if (i % 3 == 2) {
					spec = { ZombieArchetype::FRONT_BRUISER, cfg.zombieHp * 1.55f, cfg.zombieSpeed * 0.92f,
							 cfg.zombieAttackDmg * 1.35f, 0.95f, cfg.coinPerKill + 20, cfg.scorePerKill + 110,
							 sf::Color(115, 45, 175) };
				}
				else if (i % 2 == 1) {
					spec = { ZombieArchetype::FRONT_DISCO, cfg.zombieHp * 1.2f, cfg.zombieSpeed * 1.18f,
							 cfg.zombieAttackDmg * 1.15f, 1.0f, cfg.coinPerKill + 10, cfg.scorePerKill + 75,
							 sf::Color(160, 75, 220) };
				}
				else {
					spec = { ZombieArchetype::FRONT_WALKER, cfg.zombieHp, cfg.zombieSpeed,
							 cfg.zombieAttackDmg, 1.05f, cfg.coinPerKill, cfg.scorePerKill,
							 sf::Color(130, 140, 140) };
				}
			}
			zombieQueue.push(spec); // Enqueue at rear of FIFO queue
		}
		};

	// Initializes a level either fresh (`preserveExistingPlants = false`) or as a replay (`true`)
	auto initLevel = [&](int lvlIdx, bool preserveExistingPlants = false) {
		currentLevelIdx = lvlIdx;
		const LevelConfig& cfg = levelConfigs[lvlIdx];
		playerCoins = cfg.startCoins;
		levelScore = 0;
		zombiesKilledInLevel = 0;
		levelRecordSavedThisRun = false;
		levelOutcome = LevelOutcome::PLAYING;
		spawnTimer = 1.4f;

		if (!preserveExistingPlants) {
			for (int r = 0; r < GRID_ROWS; ++r) {
				rowPlants[r] = PlantSlot{};
			}
			// Place a starter plant in middle row (Row 2, Col 0) so action starts right away
			rowPlants[2].occupied = true;
			rowPlants[2].hp = 120.f;
			rowPlants[2].maxHp = 120.f;
			rowPlants[2].strengthLevel = 1;
			rowPlants[2].attackDamage = 28.f;
			rowPlants[2].shootCooldown = 1.25f;
			rowPlants[2].shootTimer = 0.5f;
			selectedPlantRow = 2;
		}
		else {
			// On replay of a lost level, heal existing plants back to full HP
			for (int r = 0; r < GRID_ROWS; ++r) {
				if (rowPlants[r].occupied) {
					rowPlants[r].hp = rowPlants[r].maxHp;
					rowPlants[r].shootTimer = 0.5f;
					rowPlants[r].recoilTimer = 0.f;
				}
			}
		}

		buildZombieQueueForLevel(lvlIdx);
		setStatusBanner("Level: " + cfg.name + " - Defend Column 0!", 2.4f);
		};

	// Guarded helper so a single level run is recorded to history at most once
	auto recordCurrentLevelScoreIfNeeded = [&]() {
		if (!levelRecordSavedThisRun) {
			saveLevelRecordToHistory("Player", levelConfigs[currentLevelIdx].name, levelScore);
			levelRecordSavedThisRun = true;
		}
		};

	// Top Bar Action Buttons on Play Screen
	sf::RectangleShape buyPlantBtn;
	sf::RectangleShape upgradePlantBtn;
	sf::RectangleShape nextOrReplayBtn;
	buyPlantBtn.setFillColor(sf::Color(25, 95, 35, 230));
	buyPlantBtn.setOutlineThickness(2.f);
	buyPlantBtn.setOutlineColor(sf::Color::Yellow);

	upgradePlantBtn.setFillColor(sf::Color(30, 65, 120, 230));
	upgradePlantBtn.setOutlineThickness(2.f);
	upgradePlantBtn.setOutlineColor(sf::Color::Cyan);

	nextOrReplayBtn.setFillColor(sf::Color(110, 45, 20, 235));
	nextOrReplayBtn.setOutlineThickness(2.f);
	nextOrReplayBtn.setOutlineColor(sf::Color::Yellow);

	// Attempts to purchase a new plant in `targetRow` (Column 0) if unoccupied and affordable
	auto tryBuyPlant = [&](int targetRow) {
		if (targetRow < 0 || targetRow >= GRID_ROWS) return;
		if (rowPlants[targetRow].occupied) {
			setStatusBanner("Row " + to_string(targetRow + 1) + " already has a plant! Select Upgrade.", 2.0f);
			return;
		}
		if (playerCoins < PLANT_BUY_COST) {
			setStatusBanner("Not enough coins! Need " + to_string(PLANT_BUY_COST) + " coins to buy plant.", 2.2f);
			return;
		}
		playerCoins -= PLANT_BUY_COST;
		rowPlants[targetRow].occupied = true;
		rowPlants[targetRow].maxHp = 120.f;
		rowPlants[targetRow].hp = 120.f;
		rowPlants[targetRow].strengthLevel = 1;
		rowPlants[targetRow].attackDamage = 28.f;
		rowPlants[targetRow].shootCooldown = 1.25f;
		rowPlants[targetRow].shootTimer = 0.4f;
		selectedPlantRow = targetRow;
		setStatusBanner("Bought plant in Row " + to_string(targetRow + 1) + " (-50 Coins)", 2.0f);
		};

	// Attempts to upgrade the selected row's plant (or first occupied plant if selected row is empty)
	auto tryUpgradePlant = [&]() {
		int idx = selectedPlantRow;
		if (!rowPlants[idx].occupied) {
			for (int r = 0; r < GRID_ROWS; ++r) {
				if (rowPlants[r].occupied) {
					idx = r;
					selectedPlantRow = r;
					break;
				}
			}
		}
		if (!rowPlants[idx].occupied) {
			setStatusBanner("Buy a plant in Column 0 first before upgrading!", 2.0f);
			return;
		}
		if (playerCoins < PLANT_UPGRADE_COST) {
			setStatusBanner("Not enough coins! Need " + to_string(PLANT_UPGRADE_COST) + " coins to upgrade.", 2.2f);
			return;
		}
		playerCoins -= PLANT_UPGRADE_COST;
		rowPlants[idx].strengthLevel += 1;
		rowPlants[idx].attackDamage += 18.f;
		rowPlants[idx].maxHp += 35.f;
		rowPlants[idx].hp = rowPlants[idx].maxHp;
		// Clamp minimum cooldown at 0.55s so rapid upgrades can't make fire rate infinitely fast
		rowPlants[idx].shootCooldown = max(0.55f, rowPlants[idx].shootCooldown - 0.12f);
		rowPlants[idx].recoilTimer = 0.35f;
		setStatusBanner("Upgraded Row " + to_string(idx + 1) + " Plant to Lv." + to_string(rowPlants[idx].strengthLevel) + "!", 2.2f);
		};

	// Pops the next zombie from `zombieQueue` (FIFO) and spawns it at the right end (col 8)
	// of a row that has a plant defending Column 0.
	auto trySpawnZombieFromQueue = [&]() {
		if (zombieQueue.empty()) return;

		vector<int> rowsWithFrontPlant;
		for (int r = 0; r < GRID_ROWS; ++r) {
			if (rowPlants[r].occupied) {
				rowsWithFrontPlant.push_back(r);
			}
		}

		// Wait 1.0s if no plants are currently placed on the field
		if (rowsWithFrontPlant.empty()) {
			spawnTimer = 1.0f;
			return;
		}

		int chosenRow = rowsWithFrontPlant[rand() % static_cast<int>(rowsWithFrontPlant.size())];
		ZombieSpawnSpec spec = zombieQueue.front(); // Peek front of queue
		zombieQueue.pop();                         // Remove from front of queue

		sf::FloatRect targetCell = lawnGrid[chosenRow][GRID_COLS - 1];
		ActiveZombie z;
		z.type = spec.type;
		z.row = chosenRow;
		z.x = targetCell.left + targetCell.width * 0.5f;
		z.y = targetCell.top + targetCell.height * 0.5f;
		z.hp = spec.hp;
		z.maxHp = spec.hp;
		z.speed = spec.speed;
		z.attackDamage = spec.attackDamage;
		z.attackInterval = spec.attackInterval;
		z.attackTimer = 0.3f;
		z.coinReward = spec.coinReward;
		z.scoreReward = spec.scoreReward;
		z.tintColor = spec.tintColor;
		z.walkPhase = static_cast<float>(rand() % 100) * 0.1f;
		z.hitFlashTimer = 0.f;
		z.alive = true;

		activeZombies.push_back(z);
		};

	sf::Clock frameClock; // Measures elapsed frame time (`dt`) for frame-rate-independent motion

	// ========================================================================
	// Main Game Loop: Input/Events -> Simulation Update -> Render Frame
	// ========================================================================
	// - Every iteration of `while (window.isOpen())` processes user events,
	//   advances simulation timers/positions by `dt` (delta time), and draws one
	//   frame via `window.display()`. Capping at 60 FPS keeps motion consistent
	//   across different PC speeds.
	while (window.isOpen()) {
		// Delta time (`dt`) in seconds; clamped to 0.05s to prevent huge jumps if window stalls
		float dt = frameClock.restart().asSeconds();
		if (dt > 0.05f) dt = 0.05f;
		globalAnimTime += dt;
		if (statusBannerTimer > 0.f) {
			statusBannerTimer = max(0.f, statusBannerTimer - dt);
		}

		// --------------------------------------------------------------------
		// 1. Event Polling (Window close, Escape, Scrolling, Clicks, Resize)
		// --------------------------------------------------------------------
		sf::Event event;
		while (window.pollEvent(event)) {
			if (event.type == sf::Event::Closed) {
				if (screenStack.top() == ScreenState::Play_Screen) {
					recordCurrentLevelScoreIfNeeded();
				}
				if (musicLoaded) {
					bgMusic.stop(); // Stop background music cleanly before closing window
				}
				clearProjectiles(projectileHead);
				clearScoreBST(scoreRoot);
				window.close();
			}

			// Escape pops current screen off the navigation stack back to the previous screen
			if (event.type == sf::Event::KeyPressed && event.key.code == sf::Keyboard::Escape) {
				if (screenStack.top() == ScreenState::Play_Screen) {
					recordCurrentLevelScoreIfNeeded();
				}
				if (screenStack.size() > 1) {
					screenStack.pop();
				}
			}

			// Scroll How to Play screen via mouse wheel or Up/Down arrow keys
			if (screenStack.top() == ScreenState::How_to_Play_screen) {
				if (event.type == sf::Event::MouseWheelScrolled &&
					event.mouseWheelScroll.wheel == sf::Mouse::VerticalWheel) {
					guideScrollOffset -= event.mouseWheelScroll.delta * 45.f;
					guideScrollOffset = max(0.f, min(guideScrollOffset, guideMaxScroll));
					updateGuidePositions();
				}
				if (event.type == sf::Event::KeyPressed) {
					if (event.key.code == sf::Keyboard::Down) {
						guideScrollOffset = min(guideMaxScroll, guideScrollOffset + 45.f);
						updateGuidePositions();
					}
					else if (event.key.code == sf::Keyboard::Up) {
						guideScrollOffset = max(0.f, guideScrollOffset - 45.f);
						updateGuidePositions();
					}
				}
			}

			// Scroll High Scores table via mouse wheel or Up/Down arrow keys
			if (screenStack.top() == ScreenState::High_Scores) {
				if (event.type == sf::Event::MouseWheelScrolled &&
					event.mouseWheelScroll.wheel == sf::Mouse::VerticalWheel) {
					hsScrollOffset -= event.mouseWheelScroll.delta * 45.f;
					hsScrollOffset = max(0.f, min(hsScrollOffset, hsMaxScroll));
				}
				if (event.type == sf::Event::KeyPressed) {
					if (event.key.code == sf::Keyboard::Down) {
						hsScrollOffset = min(hsMaxScroll, hsScrollOffset + 45.f);
					}
					else if (event.key.code == sf::Keyboard::Up) {
						hsScrollOffset = max(0.f, hsScrollOffset - 45.f);
					}
				}
			}

			// Left mouse button click handling per active screen
			if (event.type == sf::Event::MouseButtonPressed &&
				event.mouseButton.button == sf::Mouse::Left) {
				sf::Vector2f mousePos(
					static_cast<float>(event.mouseButton.x),
					static_cast<float>(event.mouseButton.y)
				);

				ScreenState currentScreen = screenStack.top();

				if (currentScreen == ScreenState::Main_Menu) {
					for (int i = 0; i < 4; ++i) {
						if (fontloaded && menuButtons[i].label.getGlobalBounds().contains(mousePos)) {
							if (i == 0) {
								// Start Play flow at Easy level and push Play_Screen onto stack
								initLevel(0, false);
								screenStack.push(ScreenState::Play_Screen);
							}
							else if (i == 1) {
								screenStack.push(ScreenState::How_to_Play_screen);
							}
							else if (i == 2) {
								loadBackupRecords();
								hsScrollOffset = 0.f;
								screenStack.push(ScreenState::High_Scores);
							}
							else if (i == 3) {
								if (musicLoaded) {
									bgMusic.stop(); // Stop background music cleanly on Exit
								}
								clearProjectiles(projectileHead);
								clearScoreBST(scoreRoot);
								window.close();
							}
						}
					}
				}
				else {
					if (currentScreen == ScreenState::Play_Screen) {
						// Top HUD button: Buy Plant (50 coins)
						if (buyPlantBtn.getGlobalBounds().contains(mousePos) && levelOutcome == LevelOutcome::PLAYING) {
							tryBuyPlant(selectedPlantRow);
						}
						// Top HUD button: Upgrade Plant (75 coins)
						else if (upgradePlantBtn.getGlobalBounds().contains(mousePos) && levelOutcome == LevelOutcome::PLAYING) {
							tryUpgradePlant();
						}
						// Level outcome button: Advance to next level on Win, or Replay current level on Loss
						else if (nextOrReplayBtn.getGlobalBounds().contains(mousePos)) {
							if (levelOutcome == LevelOutcome::WON_LEVEL && currentLevelIdx < 2) {
								initLevel(currentLevelIdx + 1, false);
							}
							else if (levelOutcome == LevelOutcome::LOST_LEVEL) {
								initLevel(currentLevelIdx, true);
							}
						}
						else if (levelOutcome == LevelOutcome::PLAYING) {
							// Clicking Column 0 selects that row; if empty, attempts to buy a plant there
							for (int r = 0; r < GRID_ROWS; ++r) {
								if (lawnGrid[r][0].contains(mousePos)) {
									selectedPlantRow = r;
									if (!rowPlants[r].occupied) {
										tryBuyPlant(r);
									}
									break;
								}
							}
						}
					}

					// Clicking "< Back" pops back to previous screen on the stack
					if (fontloaded && backButton.getGlobalBounds().contains(mousePos)) {
						if (screenStack.size() > 1) {
							if (currentScreen == ScreenState::Play_Screen) {
								recordCurrentLevelScoreIfNeeded();
							}
							screenStack.pop();
						}
					}
				}
			}

			// Recompute view, backgrounds, buttons, guides, and lawn grid when window resizes
			if (event.type == sf::Event::Resized) {
				float newW = static_cast<float>(event.size.width);
				float newH = static_cast<float>(event.size.height);

				sf::FloatRect visibleArea(0.f, 0.f, newW, newH);
				window.setView(sf::View(visibleArea));

				fitSpriteToWindow(bgSprite, bgTexture, newW, newH);
				if (levelBgLoaded) {
					fitSpriteToWindow(levelBgSprite, levelBgTexture, newW, newH);
				}
				layoutButtons(newW, newH);
				layoutHowToPlay(newW, newH);
				updateGuidePositions();
				layoutLawnGrid(newW, newH);
				hsViewTop = newH * 0.25f;
				hsViewBottom = newH * 0.90f;
			}
		}

		// ====================================================================
		// 2. Simulation & Animation Update for Active Play Screen
		// ====================================================================
		ScreenState currentScreen = screenStack.top();
		float winW = static_cast<float>(window.getSize().x);
		float winH = static_cast<float>(window.getSize().y);

		// Update HUD & overlay button rectangles dynamically for current window size
		buyPlantBtn.setSize(sf::Vector2f(winW * 0.14f, winH * 0.055f));
		buyPlantBtn.setPosition(winW * 0.56f, winH * 0.025f);

		upgradePlantBtn.setSize(sf::Vector2f(winW * 0.15f, winH * 0.055f));
		upgradePlantBtn.setPosition(winW * 0.71f, winH * 0.025f);

		nextOrReplayBtn.setSize(sf::Vector2f(winW * 0.24f, winH * 0.065f));
		nextOrReplayBtn.setPosition(winW * 0.38f, winH * 0.58f);

		if (currentScreen == ScreenState::Play_Screen && levelOutcome == LevelOutcome::PLAYING) {
			const LevelConfig& cfg = levelConfigs[currentLevelIdx];

			// Step A: Dequeue zombies from FIFO queue at the level's spawn interval
			spawnTimer -= dt;
			if (spawnTimer <= 0.f && !zombieQueue.empty()) {
				trySpawnZombieFromQueue();
				spawnTimer = cfg.spawnInterval;
			}

			// Step B: Update plants in Column 0 (bobbing/recoil animation & firing green peas)
			for (int r = 0; r < GRID_ROWS; ++r) {
				if (!rowPlants[r].occupied) continue;

				rowPlants[r].animPhase += dt * 4.5f;
				if (rowPlants[r].recoilTimer > 0.f) {
					rowPlants[r].recoilTimer = max(0.f, rowPlants[r].recoilTimer - dt);
				}

				// Only fire when at least one alive zombie is in the same row
				bool zombieInRow = false;
				for (const auto& z : activeZombies) {
					if (z.alive && z.row == r) {
						zombieInRow = true;
						break;
					}
				}

				rowPlants[r].shootTimer -= dt;
				if (zombieInRow && rowPlants[r].shootTimer <= 0.f) {
					sf::FloatRect col0Cell = lawnGrid[r][0];
					float shotX = col0Cell.left + col0Cell.width * 0.85f;
					float shotY = col0Cell.top + col0Cell.height * 0.5f;

					// Insert green projectile into singly linked list (moves right at +330 px/sec)
					pushProjectile(
						projectileHead,
						true,
						r,
						shotX,
						shotY,
						330.f,
						rowPlants[r].attackDamage,
						sf::Color(50, 235, 70)
					);
					rowPlants[r].recoilTimer = 0.18f;
					rowPlants[r].shootTimer = rowPlants[r].shootCooldown;
				}
			}

			// Step C: Move zombies left along grid rows, bite plants in front, or check breach
			float col0LeftEdge = lawnGrid[0][0].left;
			for (auto& z : activeZombies) {
				if (!z.alive) continue;
				z.walkPhase += dt * (z.speed * 0.16f);
				if (z.hitFlashTimer > 0.f) {
					z.hitFlashTimer = max(0.f, z.hitFlashTimer - dt);
				}

				PlantSlot& frontPlant = rowPlants[z.row];
				sf::FloatRect frontCell = lawnGrid[z.row][0];
				float plantFrontX = frontCell.left + frontCell.width * 0.72f;

				if (frontPlant.occupied && z.x <= plantFrontX) {
					// Zombie reached the plant in Column 0: stop walking and attack periodically
					z.attackTimer -= dt;
					if (z.attackTimer <= 0.f) {
						frontPlant.hp -= z.attackDamage;
						frontPlant.recoilTimer = 0.22f;
						z.attackTimer = z.attackInterval;

						// Spawn a short-lived visual attack wave moving left in the linked list
						pushProjectile(
							projectileHead,
							false,
							z.row,
							z.x - 14.f,
							z.y,
							-120.f,
							0.f,
							z.tintColor
						);

						if (frontPlant.hp <= 0.f) {
							frontPlant.occupied = false;
							frontPlant.hp = 0.f;
							setStatusBanner("Plant in Row " + to_string(z.row + 1) + " was eaten!", 1.8f);
						}
					}
				}
				else {
					// Advance left across the lawn grid
					z.x -= z.speed * dt;
				}

				// Breach condition: zombie passes beyond the left edge of Column 0
				if (z.alive && z.x < col0LeftEdge - cellW * 0.25f) {
					levelOutcome = LevelOutcome::LOST_LEVEL;
					recordCurrentLevelScoreIfNeeded();
					setStatusBanner("Zombies breached " + cfg.name + " Level! Replay this level.", 3.0f);
					break;
				}
			}

			// Step D: Move Linked List projectiles, detect collisions, and delete consumed/out-of-bounds nodes
			ProjectileNode* prev = nullptr;
			ProjectileNode* curr = projectileHead;
			while (curr != nullptr) {
				curr->x += curr->speed * dt;
				bool removeNode = false;

				if (curr->isPlantShot) {
					for (auto& z : activeZombies) {
						if (z.alive && z.row == curr->row && abs(z.x - curr->x) < cellW * 0.35f) {
							z.hp -= curr->damage;
							z.hitFlashTimer = 0.12f;
							removeNode = true; // Projectile is consumed on hit

							if (z.hp <= 0.f) {
								z.alive = false;
								zombiesKilledInLevel += 1;
								playerCoins += z.coinReward;
								int bonus = rowPlants[z.row].occupied ? (rowPlants[z.row].strengthLevel * 15) : 0;
								levelScore += (z.scoreReward + bonus);
							}
							break;
						}
					}
				}

				// Remove projectiles that exit the left or right edges of the window
				if (curr->x > winW + 40.f || curr->x < -40.f) {
					removeNode = true;
				}

				// Unlink and delete node safely while keeping `prev` and `curr` valid
				if (removeNode) {
					ProjectileNode* toDelete = curr;
					if (prev == nullptr) {
						projectileHead = curr->next;
						curr = projectileHead;
					}
					else {
						prev->next = curr->next;
						curr = curr->next;
					}
					delete toDelete;
				}
				else {
					prev = curr;
					curr = curr->next;
				}
			}

			// Step E: Win check — queue is empty AND no living zombies remain on the field
			if (levelOutcome == LevelOutcome::PLAYING && zombieQueue.empty()) {
				bool anyAlive = false;
				for (const auto& z : activeZombies) {
					if (z.alive) {
						anyAlive = true;
						break;
					}
				}
				if (!anyAlive) {
					// Award level clear bonus + remaining coins bonus
					levelScore += (currentLevelIdx + 1) * 100 + playerCoins * 2;
					recordCurrentLevelScoreIfNeeded();

					if (currentLevelIdx < 2) {
						levelOutcome = LevelOutcome::WON_LEVEL;
					}
					else {
						levelOutcome = LevelOutcome::ALL_CLEARED;
					}
				}
			}
		}

		// ====================================================================
		// 3. Rendering Pass (Draws current top screen from `screenStack`)
		// ====================================================================
		sf::Vector2i pixelPos = sf::Mouse::getPosition(window);
		sf::Vector2f mousePos(static_cast<float>(pixelPos.x), static_cast<float>(pixelPos.y));

		window.clear(sf::Color::Black);

		if (currentScreen == ScreenState::Main_Menu) {
			// Highlight menu button on mouse hover by inverting fill/outline colors
			for (int i = 0; i < 4; ++i) {
				if (fontloaded) {
					bool hovered = menuButtons[i].label.getGlobalBounds().contains(mousePos);
					menuButtons[i].label.setFillColor(hovered ? sf::Color::Black : sf::Color::Yellow);
					menuButtons[i].label.setOutlineColor(hovered ? sf::Color::Yellow : sf::Color::Black);
				}
			}

			window.draw(bgSprite);
			for (int i = 0; i < 4; ++i) {
				if (fontloaded) {
					window.draw(menuButtons[i].label);
				}
			}
		}
		else {
			if (currentScreen == ScreenState::How_to_Play_screen) {
				window.draw(bgSprite);
				window.draw(guideOverlay);

				// Draw only lines currently inside the visible scroll viewport
				if (fontloaded) {
					for (size_t i = 0; i < guideTexts.size(); ++i) {
						sf::FloatRect b = guideTexts[i].getGlobalBounds();
						if (b.top + b.height >= guideViewTop && b.top <= guideViewBottom) {
							window.draw(guideTexts[i]);
						}
					}
				}
			}
			else if (currentScreen == ScreenState::High_Scores) {
				window.draw(bgSprite);
				window.draw(guideOverlay);

				if (fontloaded) {
					sf::Text titleText("PLAYER & LEVEL SCORE HISTORY", font, static_cast<unsigned int>(winH * 0.040f));
					titleText.setFillColor(sf::Color::Cyan);
					titleText.setOutlineColor(sf::Color::Black);
					titleText.setOutlineThickness(3.f);
					titleText.setStyle(sf::Text::Bold);
					sf::FloatRect tb = titleText.getLocalBounds();
					titleText.setOrigin(tb.left + tb.width / 2.f, tb.top);
					titleText.setPosition(winW * 0.50f, winH * 0.065f);
					window.draw(titleText);

					unsigned int headerSize = static_cast<unsigned int>(winH * 0.024f);
					if (headerSize < 15) headerSize = 15;

					// Table column X coordinates
					float colRank = winW * 0.08f;
					float colName = winW * 0.18f;
					float colLevel = winW * 0.38f;
					float colScore = winW * 0.52f;
					float colDate = winW * 0.66f;
					float colTime = winW * 0.81f;
					float headerY = winH * 0.16f;

					auto drawCell = [&](const string& str, float x, float y, unsigned int sz, sf::Color color) {
						sf::Text t(str, font, sz);
						t.setFillColor(color);
						t.setOutlineColor(sf::Color::Black);
						t.setOutlineThickness(2.f);
						t.setPosition(x, y);
						window.draw(t);
						};

					drawCell("RANK", colRank, headerY, headerSize, sf::Color::Yellow);
					drawCell("PLAYER", colName, headerY, headerSize, sf::Color::Yellow);
					drawCell("GAME LEVEL", colLevel, headerY, headerSize, sf::Color::Yellow);
					drawCell("SCORE", colScore, headerY, headerSize, sf::Color::Yellow);
					drawCell("DATE", colDate, headerY, headerSize, sf::Color::Yellow);
					drawCell("TIME", colTime, headerY, headerSize, sf::Color::Yellow);

					unsigned int rowSize = static_cast<unsigned int>(winH * 0.022f);
					if (rowSize < 14) rowSize = 14;
					float rowStep = static_cast<float>(rowSize) * 1.55f;

					float totalH = static_cast<float>(sortedRecords.size()) * rowStep;
					float visibleH = hsViewBottom - hsViewTop;
					hsMaxScroll = (totalH > visibleH) ? (totalH - visibleH) : 0.f;
					hsScrollOffset = max(0.f, min(hsScrollOffset, hsMaxScroll));

					if (sortedRecords.empty()) {
						drawCell("No game history saved yet.", colName, hsViewTop, rowSize, sf::Color::White);
					}
					else {
						// Render visible rows from `sortedRecords` (already sorted highest -> lowest score)
						for (size_t i = 0; i < sortedRecords.size(); ++i) {
							float rowY = hsViewTop + i * rowStep - hsScrollOffset;
							if (rowY + rowStep >= hsViewTop && rowY <= hsViewBottom) {
								sf::Color rowColor = (i == 0) ? sf::Color::Green : sf::Color::White; // #1 highlighted in green
								drawCell("#" + to_string(i + 1), colRank, rowY, rowSize, rowColor);
								drawCell(sortedRecords[i].name, colName, rowY, rowSize, rowColor);
								drawCell(sortedRecords[i].level, colLevel, rowY, rowSize, sf::Color::Cyan);
								drawCell(to_string(sortedRecords[i].score), colScore, rowY, rowSize, rowColor);
								drawCell(sortedRecords[i].date, colDate, rowY, rowSize, rowColor);
								drawCell(sortedRecords[i].time, colTime, rowY, rowSize, rowColor);
							}
						}
					}
				}
			}
			else if (currentScreen == ScreenState::Play_Screen) {
				// 1. Draw Lawn Background
				if (levelBgLoaded) {
					window.draw(levelBgSprite);
				}
				else {
					window.draw(bgSprite);
				}

				// 2. Draw 5x9 Lawn Grid tiles (highlighting Column 0 plant slots and selected row)
				for (int r = 0; r < GRID_ROWS; ++r) {
					for (int c = 0; c < GRID_COLS; ++c) {
						sf::RectangleShape tile(sf::Vector2f(lawnGrid[r][c].width - 2.f, lawnGrid[r][c].height - 2.f));
						tile.setPosition(lawnGrid[r][c].left + 1.f, lawnGrid[r][c].top + 1.f);

						if (c == 0 && r == selectedPlantRow) {
							tile.setFillColor(sf::Color(255, 255, 80, 65));
							tile.setOutlineColor(sf::Color::Yellow);
							tile.setOutlineThickness(2.f);
						}
						else if (c == 0) {
							tile.setFillColor(sf::Color(80, 220, 100, 35));
							tile.setOutlineColor(sf::Color(180, 255, 180, 90));
							tile.setOutlineThickness(1.f);
						}
						else {
							tile.setFillColor(sf::Color::Transparent);
							tile.setOutlineColor(sf::Color(255, 255, 255, 45));
							tile.setOutlineThickness(1.f);
						}
						window.draw(tile);
					}
				}

				// 3. Draw Plants in Column 0 with bobbing idle motion, firing recoil, and level tag
				for (int r = 0; r < GRID_ROWS; ++r) {
					if (!rowPlants[r].occupied) continue;

					sf::FloatRect cell = lawnGrid[r][0];
					float bobY = sin(rowPlants[r].animPhase) * (cell.height * 0.04f);
					float recoilX = rowPlants[r].recoilTimer * 26.f;
					float radius = min(cell.width, cell.height) * 0.28f;

					sf::CircleShape plantBody(radius);
					plantBody.setOrigin(radius, radius);
					plantBody.setPosition(
						cell.left + cell.width * 0.46f + recoilX,
						cell.top + cell.height * 0.54f + bobY
					);
					plantBody.setFillColor(rowPlants[r].recoilTimer > 0.1f ? sf::Color(150, 255, 120) : sf::Color(35, 185, 55));
					plantBody.setOutlineColor(sf::Color::Black);
					plantBody.setOutlineThickness(3.f);
					window.draw(plantBody);

					// Peashooter barrel/snout facing right toward incoming zombies
					sf::RectangleShape snout(sf::Vector2f(radius * 0.85f, radius * 0.55f));
					snout.setOrigin(0.f, radius * 0.275f);
					snout.setPosition(plantBody.getPosition().x + radius * 0.5f, plantBody.getPosition().y - radius * 0.15f);
					snout.setFillColor(sf::Color(25, 145, 45));
					snout.setOutlineColor(sf::Color::Black);
					snout.setOutlineThickness(2.f);
					window.draw(snout);

					// Plant strength level badge
					if (fontloaded) {
						sf::Text lvTag("Lv." + to_string(rowPlants[r].strengthLevel), font, 14);
						lvTag.setFillColor(sf::Color::Yellow);
						lvTag.setOutlineColor(sf::Color::Black);
						lvTag.setOutlineThickness(2.f);
						lvTag.setPosition(cell.left + 6.f, cell.top + 4.f);
						window.draw(lvTag);
					}
				}

				// 4. Draw Active Zombies with shambling bob, sway tilt, hit flash, and HP bar
				for (const auto& z : activeZombies) {
					if (!z.alive) continue;

					float shambleY = abs(sin(z.walkPhase)) * (cellH * 0.07f);
					float tiltAngle = sin(z.walkPhase * 0.5f) * 6.f;
					float zRadius = min(cellW, cellH) * 0.27f;

					sf::Color bodyCol = (z.hitFlashTimer > 0.f) ? sf::Color::White : z.tintColor;

					sf::CircleShape zHead(zRadius * 0.82f);
					zHead.setOrigin(zRadius * 0.82f, zRadius * 0.82f);
					zHead.setPosition(z.x, z.y - zRadius * 0.65f - shambleY);
					zHead.setRotation(tiltAngle);
					zHead.setFillColor(bodyCol);
					zHead.setOutlineColor(sf::Color::Black);
					zHead.setOutlineThickness(2.5f);
					window.draw(zHead);

					sf::RectangleShape zTorso(sf::Vector2f(zRadius * 1.15f, zRadius * 1.25f));
					zTorso.setOrigin(zRadius * 0.575f, 0.f);
					zTorso.setPosition(z.x, z.y - zRadius * 0.1f - shambleY);
					zTorso.setRotation(-tiltAngle * 0.6f);
					zTorso.setFillColor(bodyCol);
					zTorso.setOutlineColor(sf::Color::Black);
					zTorso.setOutlineThickness(2.5f);
					window.draw(zTorso);

					// Health bar rendered above each zombie
					float hpRatio = max(0.f, z.hp / z.maxHp);
					sf::RectangleShape hpBg(sf::Vector2f(cellW * 0.55f, 5.f));
					hpBg.setPosition(z.x - cellW * 0.275f, z.y - zRadius * 1.75f - shambleY);
					hpBg.setFillColor(sf::Color(40, 40, 40));
					window.draw(hpBg);

					sf::RectangleShape hpFg(sf::Vector2f(cellW * 0.55f * hpRatio, 5.f));
					hpFg.setPosition(hpBg.getPosition());
					hpFg.setFillColor(sf::Color(210, 50, 75));
					window.draw(hpFg);
				}

				// 5. Traverse Linked List and draw active plant projectiles or zombie attack pulses
				ProjectileNode* pCurr = projectileHead;
				while (pCurr != nullptr) {
					if (pCurr->isPlantShot) {
						sf::CircleShape pea(min(cellW, cellH) * 0.12f);
						pea.setOrigin(pea.getRadius(), pea.getRadius());
						pea.setPosition(pCurr->x, pCurr->y);
						pea.setFillColor(pCurr->color); // Green
						pea.setOutlineColor(sf::Color::Black);
						pea.setOutlineThickness(2.f);
						window.draw(pea);
					}
					else {
						// Semi-transparent gray or purple zombie bite wave
						sf::CircleShape zWave(min(cellW, cellH) * 0.18f);
						zWave.setOrigin(zWave.getRadius(), zWave.getRadius());
						zWave.setPosition(pCurr->x, pCurr->y);
						zWave.setFillColor(sf::Color(pCurr->color.r, pCurr->color.g, pCurr->color.b, 165));
						zWave.setOutlineColor(sf::Color::Black);
						zWave.setOutlineThickness(2.f);
						window.draw(zWave);
					}
					pCurr = pCurr->next; // Advance to next node in list
				}

				// 6. Top HUD Bar: Level, Selected Plant Strength, Coins, Score, Queue Count, Actions
				sf::RectangleShape topHudBox(sf::Vector2f(winW * 0.86f, winH * 0.095f));
				topHudBox.setPosition(winW * 0.11f, winH * 0.012f);
				topHudBox.setFillColor(sf::Color(15, 22, 18, 225));
				topHudBox.setOutlineColor(sf::Color::Yellow);
				topHudBox.setOutlineThickness(2.5f);
				window.draw(topHudBox);

				if (fontloaded) {
					const LevelConfig& activeCfg = levelConfigs[currentLevelIdx];
					const PlantSlot& selPlant = rowPlants[selectedPlantRow];

					unsigned int hudFontSz = static_cast<unsigned int>(winH * 0.021f);
					if (hudFontSz < 14) hudFontSz = 14;

					sf::Text lvlText("LEVEL: " + activeCfg.name, font, hudFontSz);
					lvlText.setFillColor(sf::Color::Cyan);
					lvlText.setStyle(sf::Text::Bold);
					lvlText.setPosition(winW * 0.125f, winH * 0.022f);
					window.draw(lvlText);

					string plantInfo = "PLANT: Pea Defender | Row " + to_string(selectedPlantRow + 1) +
						" Str: " + (selPlant.occupied ? ("Lv." + to_string(selPlant.strengthLevel) + " (" + to_string(static_cast<int>(selPlant.attackDamage)) + " DMG)") : "Empty");
					sf::Text plantText(plantInfo, font, hudFontSz);
					plantText.setFillColor(sf::Color::Green);
					plantText.setPosition(winW * 0.125f, winH * 0.062f);
					window.draw(plantText);

					sf::Text coinScoreText(
						"COINS: " + to_string(playerCoins) + "   |   SCORE: " + to_string(levelScore) +
						"   |   QUEUE: " + to_string(zombieQueue.size()),
						font, hudFontSz
					);
					coinScoreText.setFillColor(sf::Color::Yellow);
					coinScoreText.setPosition(winW * 0.30f, winH * 0.022f);
					window.draw(coinScoreText);

					// Buy Plant button
					bool buyHover = buyPlantBtn.getGlobalBounds().contains(mousePos);
					buyPlantBtn.setFillColor(buyHover ? sf::Color(45, 145, 55, 245) : sf::Color(25, 95, 35, 230));
					window.draw(buyPlantBtn);

					sf::Text buyLabel("Buy Plant (" + to_string(PLANT_BUY_COST) + ")", font, hudFontSz);
					buyLabel.setFillColor(playerCoins >= PLANT_BUY_COST ? sf::Color::White : sf::Color(180, 180, 180));
					buyLabel.setPosition(buyPlantBtn.getPosition().x + 10.f, buyPlantBtn.getPosition().y + 8.f);
					window.draw(buyLabel);

					// Upgrade Plant button
					bool upgHover = upgradePlantBtn.getGlobalBounds().contains(mousePos);
					upgradePlantBtn.setFillColor(upgHover ? sf::Color(50, 105, 185, 245) : sf::Color(30, 65, 120, 230));
					window.draw(upgradePlantBtn);

					sf::Text upgLabel("Upgrade (" + to_string(PLANT_UPGRADE_COST) + ")", font, hudFontSz);
					upgLabel.setFillColor(playerCoins >= PLANT_UPGRADE_COST ? sf::Color::White : sf::Color(180, 180, 180));
					upgLabel.setPosition(upgradePlantBtn.getPosition().x + 10.f, upgradePlantBtn.getPosition().y + 8.f);
					window.draw(upgLabel);

					// Timed status banner at bottom
					if (statusBannerTimer > 0.f && !statusBannerText.empty()) {
						sf::Text banner(statusBannerText, font, static_cast<unsigned int>(winH * 0.024f));
						banner.setFillColor(sf::Color::Yellow);
						banner.setOutlineColor(sf::Color::Black);
						banner.setOutlineThickness(2.5f);
						banner.setStyle(sf::Text::Bold);
						sf::FloatRect bb = banner.getLocalBounds();
						banner.setOrigin(bb.left + bb.width / 2.f, bb.top);
						banner.setPosition(winW * 0.50f, winH * 0.925f);
						window.draw(banner);
					}

					// End-of-level modal overlay for Win, Loss, or All Levels Cleared
					if (levelOutcome != LevelOutcome::PLAYING) {
						window.draw(guideOverlay);

						string heading = "";
						string sub = "";
						string btnText = "";
						sf::Color headCol = sf::Color::Yellow;

						if (levelOutcome == LevelOutcome::WON_LEVEL) {
							heading = activeCfg.name + " LEVEL CLEARED!";
							sub = "Score: " + to_string(levelScore) + " (Saved to History) - Ready for " + levelConfigs[currentLevelIdx + 1].name;
							btnText = "Start " + levelConfigs[currentLevelIdx + 1].name + " Level";
							headCol = sf::Color::Green;
						}
						else if (levelOutcome == LevelOutcome::LOST_LEVEL) {
							heading = "YOU LOST " + activeCfg.name + " LEVEL!";
							sub = "Score Saved: " + to_string(levelScore) + " - Replay " + activeCfg.name + " to advance.";
							btnText = "Replay " + activeCfg.name + " Level";
							headCol = sf::Color(255, 85, 85);
						}
						else if (levelOutcome == LevelOutcome::ALL_CLEARED) {
							heading = "VICTORY! ALL LEVELS COMPLETED!";
							sub = "Easy -> Medium -> Hard Cleared! Final Hard Score: " + to_string(levelScore);
							btnText = "";
							headCol = sf::Color::Cyan;
						}

						sf::Text hText(heading, font, static_cast<unsigned int>(winH * 0.045f));
						hText.setFillColor(headCol);
						hText.setOutlineColor(sf::Color::Black);
						hText.setOutlineThickness(3.f);
						hText.setStyle(sf::Text::Bold);
						sf::FloatRect hb = hText.getLocalBounds();
						hText.setOrigin(hb.left + hb.width / 2.f, hb.top);
						hText.setPosition(winW * 0.50f, winH * 0.34f);
						window.draw(hText);

						sf::Text sText(sub, font, static_cast<unsigned int>(winH * 0.025f));
						sText.setFillColor(sf::Color::White);
						sText.setOutlineColor(sf::Color::Black);
						sText.setOutlineThickness(2.f);
						sf::FloatRect sb = sText.getLocalBounds();
						sText.setOrigin(sb.left + sb.width / 2.f, sb.top);
						sText.setPosition(winW * 0.50f, winH * 0.45f);
						window.draw(sText);

						if (!btnText.empty()) {
							bool btnHover = nextOrReplayBtn.getGlobalBounds().contains(mousePos);
							nextOrReplayBtn.setFillColor(btnHover ? sf::Color(155, 65, 25, 245) : sf::Color(110, 45, 20, 235));
							window.draw(nextOrReplayBtn);

							sf::Text actionTxt(btnText, font, static_cast<unsigned int>(winH * 0.024f));
							actionTxt.setFillColor(sf::Color::Yellow);
							actionTxt.setStyle(sf::Text::Bold);
							sf::FloatRect ab = actionTxt.getLocalBounds();
							actionTxt.setOrigin(ab.left + ab.width / 2.f, ab.top);
							actionTxt.setPosition(
								nextOrReplayBtn.getPosition().x + nextOrReplayBtn.getSize().x * 0.5f,
								nextOrReplayBtn.getPosition().y + nextOrReplayBtn.getSize().y * 0.22f
							);
							window.draw(actionTxt);
						}
					}
				}
			}
			// Draw "< Back" button on all non-Main_Menu screens
			if (fontloaded) {
				bool backHovered = backButton.getGlobalBounds().contains(mousePos);
				backButton.setFillColor(backHovered ? sf::Color::Black : sf::Color::Yellow);
				backButton.setOutlineColor(backHovered ? sf::Color::Yellow : sf::Color::Black);
				window.draw(backButton);
			}
		}
		// Present the completed frame to the screen
		window.display();
	}
	return 0;
}
