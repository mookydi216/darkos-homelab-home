#pragma once
#ifndef ES_APP_HOME_PC_H
#define ES_APP_HOME_PC_H

#include "home/Pages.h"

// The PC's Steam library and the games the Homelab downloaded. The Homelab says what there is, through the quick panel's
// Homelab page (plugins/_homelab/run); this keeps the list and the pictures and draws them
struct PcGame
{
	enum Place { HERE, CAN, STREAM };
	std::string id, title, here, step, why, update; // update: "new" there is one, "look" not known
	int appid = 0, played = 0, percent = -1;
	Place place = STREAM;
	bool homelab = false, files = false, staged = false;
	std::string state;      // of a Homelab game that isn't there yet: "downloading"
	double size = 0;
};

class PcShelf
{
public:
	PcShelf(Window* w);
	bool press(Page::Key k);   // false: Back was pressed and there is nothing to go back to
	void update(int ms);
	void draw();
	bool chosen() const;       // a game is selected, not a filter

private:
	void fill();
	void search();
	bool fits(const PcGame& g) const;
	int columns() const;
	std::string mSearch;       // over all of them, streaming or not

	Window* mWindow;
	std::vector<int> mShown;   // places in the whole list
	int mFilter, mCell;
	bool mTop;                 // on the filters
	float mScroll;
	unsigned mVersion, mLast;
};

class PcPage : public Page
{
public:
	PcPage(Window* w, const std::string& id);
	void render(const Transform4x4f& t) override;
	void update(int ms) override;

protected:
	void press(Key k) override;

private:
	struct Button { std::string label; std::function<void()> act; };
	std::vector<Button> buttons();
	void take(bool update = false);
	void busy();
	void play();
	void stream();

	std::string mId;
	int mAt;
};

// What is on its way to this console, what waits and what came of the last ones
class DownloadsPage : public Page
{
public:
	DownloadsPage(Window* w);
	static bool any();          // Homelab Retro is on this console
	void render(const Transform4x4f& t) override;
	void update(int ms) override;

protected:
	void press(Key k) override;

private:
	struct Line { enum Kind { NOW, WAITS, DONE, FAILED } kind; std::string id, title, text, right; int percent; };
	void read();
	std::vector<Line> mLines;
	std::string mRead;
	int mAt, mSince;
	float mScroll;
};

#endif
