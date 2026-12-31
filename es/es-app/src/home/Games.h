#pragma once
#ifndef ES_APP_HOME_GAMES_H
#define ES_APP_HOME_GAMES_H

#include "home/Paint.h"
#include <map>
#include <string>
#include <vector>

class FileData;
class SystemData;

// What the home app knows about the games. The lists, names and play counts are the menu's own (gamelist.xml).
namespace Games
{
	struct Console;

	struct Game
	{
		FileData* file = nullptr;         // what starts
		std::vector<FileData*> versions;  // every version and disc of it, "file" too
		Console* console = nullptr;
		std::string title, sort;
		std::string played;               // when it was last played, 20261224T001500, or empty
		int count = 0;
		bool favourite = false, hidden = false;

		std::string path() const;
		char letter() const;              // A-Z, or # for the rest
	};
	typedef std::vector<Game*> List;

	struct Console
	{
		SystemData* system = nullptr;
		std::string id, name;
		List games;
	};

	struct Save
	{
		enum { CHOSEN = 1000 };            // as a slot: picked by hand, no need to ask
		std::string file, picture, when;
		int slot = 0;                     // -1 = the one RetroArch makes when a game is closed
		long long time = 0;
	};

	enum Sort { BY_NAME, BY_PLAYED, BY_COUNT };

	void read();                          // (again) from the menu's lists
	unsigned version();                   // goes up each time; every Game* from before is gone then
	void played(Game* g);                 // it was just started: take over the new date and count
	const std::vector<Console*>& consoles();
	const List& all();
	Game* find(const std::string& path);
	List recent(unsigned most);
	List favourites();
	List neverPlayed(unsigned most);
	List longAgo(unsigned most);          // not touched in a month
	List shortOnes(unsigned most);        // usually played for less than 15 minutes
	List search(const std::string& text);
	void sort(List& l, Sort by);
	bool matches(const Game* g, const std::string& text);

	// your own groups, in the menu's own files, so that the classic menu shows them too
	std::vector<std::string> collections();
	List inCollection(const std::string& name);
	bool isIn(const std::string& name, const Game* g);
	void put(const std::string& name, const Game* g, bool in);
	bool make(std::string& name);         // gives back the name as it was written
	void removeCollection(const std::string& name);

	void set(Game* g, const std::string& what, bool on); // favorite, hidden

	bool retroarch(const Game* g);
	std::string saveFolder(const Game* g, const std::string& kind); // kind: "savestate" or "savefile"
	std::vector<Save> saves(const Game* g);
	bool savesByItself(const Game* g);    // RetroArch saves a state when a game is closed and goes on from it
	long long savedLater(const Game* g, long long time); // the game's own save is newer: from when, else 0
	void rememberOwn(const Game* g);                      // before and after playing
	std::string ago(const std::string& when);
	std::string ago(long long time);
	std::string about(Game* g);
	std::string video(Game* g);

	// pictures, in the size they are drawn
	Paint::Picture* cover(Game* g, float w, float h);
	Paint::Picture* wide(Game* g, float w, float h);     // screenshot with the logo on it
	Paint::Picture* logo(Game* g, float w, float h);
	Paint::Picture* shot(Game* g, float w, float h);
	Paint::Picture* behind(Game* g);                     // very soft, for the background
	Paint::Picture* banner(Console* c, float w, float h);
	Paint::Picture* file(const std::string& path, float w, float h, float corner);
	std::vector<std::pair<std::string, std::string>> choices(Game* g); // name, how to make it ("crop:..", or a file)
	void choose(Game* g, const std::string& picture);    // "" = automatic
}

// the app's own settings, ~/.config/homelab-home/conf
namespace Conf
{
	std::string folder();
	std::string get(const std::string& key, const std::string& otherwise = "");
	bool on(const std::string& key, bool otherwise);
	void set(const std::string& key, const std::string& value);
}

#endif
