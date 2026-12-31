#pragma once
#ifndef ES_APP_HOME_PAGES_H
#define ES_APP_HOME_PAGES_H

#include "GuiComponent.h"
#include "home/Games.h"
#include "home/Paint.h"
#include <functional>
#include <memory>
#include <string>
#include <vector>

class VideoVlcComponent;

// What every page of the home app shares: the buttons (with "hold to go on"), the status in the corner, short messages.
class Page : public GuiComponent
{
public:
	enum Key { UP, DOWN, LEFT, RIGHT, OK, BACK, X, Y, L1, R1, L2, R2, START, SELECT, KEYS };

	Page(Window* window);
	bool opaque() const override { return true; }
	bool input(InputConfig* config, Input input) override;
	void update(int ms) override;
	void onHide() override;
	void topWindow(bool top) override;
	std::vector<HelpPrompt> getHelpPrompts() override { return std::vector<HelpPrompt>(); }

	static void say(const std::string& text, int ms = 0);
	static void song(const std::string& name); // another song plays: its name for a moment
	static void drawMessage();
	static void downloadCard(float room);      // at the bottom left of every page while a game is on its way
	static bool downloadBarOn();
	static void downloadBarOn(bool on);
	static bool animated();

protected:
	virtual void press(Key k) = 0;            // again and again while a direction is held
	virtual void release(Key k, int held) {}
	virtual void hold(Key k, int held) {}     // every frame while a button is down
	virtual void start();                     // the quick panel
	virtual void select();                    // the settings
	void close();

	static float glide(float now, float to, int ms, float speed = 13);
	static void status(float right);
	static float key(float x, float y, const std::string& name);
	static void footer(const std::vector<std::pair<std::string, std::string>>& right, bool left = true);
	static void backdrop(Games::Game* g, float strength);

	int mDown[KEYS]; // how long, -1 = up
private:
	int mAgain[KEYS];
	bool mStartAlone;
	int mIgnoreStart;
};

// A list over the page
class Sheet : public Page
{
public:
	struct Item
	{
		std::string label, right, note, picture;
		bool marked;
		std::function<void()> act;
		bool stay; // the list stays open
		Item(const std::string& l, const std::function<void()>& a, const std::string& r = "", bool m = false, const std::string& p = "") : label(l), right(r), picture(p), marked(m), act(a), stay(false) {}
	};
	Sheet(Window* w, const std::string& title, const std::vector<Item>& items, int at = 0);
	bool opaque() const override { return false; }
	void render(const Transform4x4f& t) override;
	void update(int ms) override;
	void setItems(const std::vector<Item>& items) { mItems = items; mAt = std::min(mAt, (int)items.size() - 1); }
	std::function<std::vector<Item>()> again; // asked after a choice that keeps the list open

protected:
	void press(Key k) override;
	void start() override {}
	void select() override {}

private:
	std::string mTitle;
	std::vector<Item> mItems;
	int mAt;
	float mScroll, mShown;
};

class GamePage : public Page
{
public:
	GamePage(Window* w, Games::Game* g, const std::function<void()>& another = nullptr);
	~GamePage();
	void render(const Transform4x4f& t) override;
	void update(int ms) override;
	void onHide() override;
	void topWindow(bool top) override;

protected:
	void press(Key k) override;

private:
	struct Button { std::string label; int icon; std::function<void()> act; };
	void look();
	void more();
	void collections();
	void picture();
	void versions();
	void video(bool on);

	Games::Game* mGame;
	std::string mPath;
	std::vector<Games::Save> mSaves;
	std::vector<Button> mButtons;
	std::vector<std::string> mAbout;
	std::function<void()> mAnother;
	std::unique_ptr<VideoVlcComponent> mVideo;
	std::string mVideoFile;
	int mRow, mAt, mSave, mAge;
	float mScroll, mVideoShown;
	bool mContinue, mCovered;
	unsigned mVersion;
};

class HomeView : public Page
{
public:
	HomeView(Window* w);
	~HomeView();
	static HomeView* get() { return sInstance; }

	void begin();                              // after the lists were read
	void refresh();                            // the rows changed
	void reload();                             // the games themselves changed: read them again
	static bool quiet(Window* w);              // nothing moves: the picture need not be drawn again and again
	void render(const Transform4x4f& t) override;
	void update(int ms) override;
	static void play(Window* w, Games::Game* g, const Games::Save* save = nullptr, bool fresh = false);
	static const Games::Save* place(const std::vector<Games::Save>& all, const Games::Game* g); // the save to go on from
	static void surprise(Window* w, Games::Console* only);
	static void settings(Window* w, const std::string& at = "");
	static std::string line(const Games::Game* g);   // "PlayStation · Played today"

protected:
	void press(Key k) override;
	void release(Key k, int held) override;
	void hold(Key k, int held) override;

private:
	enum Tab { HOME, LIBRARY, CONSOLES, PC, HOMELAB };
	struct Row { std::string title; Games::List games; int at; float scroll; bool big; };

	void rows();
	void fillLibrary(bool keep = false);
	void go(int tab);
	bool mOnGrid = false;                      // L2 / R2 went down in a library
	void side(int by);                         // L1 / R1
	Games::Game* current();
	void act(Games::Game* g, bool fresh);
	void search();
	void drawTabs();
	void drawHome();
	void drawGrid();
	void drawConsoles();
	void tile(Games::Game* g, float x, float y, float w, float h, bool on, float dark);
	void letter(int by);

	static HomeView* sInstance;
	int mTab;
	bool mLab;
	std::vector<Row> mRows;
	int mRow;
	float mScroll;

	Games::List mGrid;
	Games::Console* mConsole;
	std::string mSearch, mShow;
	int mSort, mCell, mChip;
	float mGridScroll, mConsoleScroll;
	int mConsoleAt;
	char mLetter;
	int mLetterFor, mLetterStep;

	Games::Game* mSettled;                     // the selection has stayed here for a moment
	Games::Game* mSoon;
	int mSettleFor;
	bool mContinue, mHeld;
	Games::Game *mBehind, *mBehindBefore;
	float mBehindShown;
	std::unique_ptr<class RowList> mLabRows;
	std::unique_ptr<class PcShelf> mPc;
	std::string mGridPath;                     // the game that was selected, to find it again
	float mTabShown = 100;
	int mMs = 16;
	unsigned mLast = 0;
};

#endif
