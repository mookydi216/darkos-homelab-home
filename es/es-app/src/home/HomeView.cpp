#include "home/Pages.h"
#include "home/Rows.h"
#include "home/Pc.h"

#include "guis/GuiTextEditPopupKeyboard.h"
#include "Log.h"
#include "Settings.h"
#include "SystemData.h"
#include "utils/StringUtil.h"
#include "views/ViewController.h"
#include "Window.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <SDL_timer.h>

using namespace Paint;
using Games::Game;

static const float GAP = 14.75f, CARD = 108, TALL = 126, LEFT_EDGE = 20.5f;

HomeView* HomeView::sInstance = nullptr;

HomeView::HomeView(Window* w) : Page(w), mTab(HOME), mLab(false), mRow(0), mScroll(0), mConsole(nullptr), mShow("all"), mSort(Games::BY_NAME), mCell(0), mChip(-1),
	mGridScroll(0), mConsoleScroll(0), mConsoleAt(0), mLetter(0), mLetterFor(0), mLetterStep(0), mSettled(nullptr), mSoon(nullptr), mSettleFor(0),
	mContinue(false), mHeld(false), mBehind(nullptr), mBehindBefore(nullptr), mBehindShown(1)
{
	sInstance = this;
}

HomeView::~HomeView()
{
	stop();
	sInstance = nullptr;
}

bool HomeView::quiet(Window* w)
{
	GuiComponent* top = w->peekGui();
	return sInstance && still() && top && (top == ViewController::get() || dynamic_cast<Page*>(top));
}

void HomeView::begin()
{
	reload();
	std::string start = Conf::get("start", "home");
	Games::List l = Games::recent(1);
	if (start == "library") go(LIBRARY);
	else if (start == "consoles") go(CONSOLES);
	else if (start == "game" && !l.empty())
		mWindow->pushGui(new GamePage(mWindow, l[0]));
}

void HomeView::reload()
{
	std::string console = mConsole ? mConsole->id : "", at;
	if (mCell < (int)mGrid.size() && mCell >= 0 && Games::version())
		at = mGridPath;
	Games::read();
	mSettled = mSoon = mBehind = mBehindBefore = nullptr;
	mConsole = nullptr;
	for (auto c : Games::consoles())
		if (c->id == console) mConsole = c;
	mRows.clear();
	mGrid.clear();
	drop("console:");
	refresh();
	for (int i = 0; i < (int)mGrid.size(); i++)
		if (mGrid[i]->path() == at) mCell = i;
	moving();
}

void HomeView::refresh()
{
	mLab = Panel::homelab() && Panel::there();
	if ((mTab == HOMELAB || mTab == PC) && !mLab)
		mTab = HOME;
	rows();
	fillLibrary(true);
	mSoon = nullptr;
	mSettleFor = 0;
	moving();
}

void HomeView::rows()
{
	std::vector<Row> before;
	before.swap(mRows);
	auto add = [&](const std::string& t, const Games::List& l, bool big) {
		if (l.empty())
			return;
		Row r = { t, l, 0, 0, big };
		if (!big)
			for (auto& b : before)
				if (b.title == t) { r.at = std::min(b.at, (int)l.size() - 1); r.scroll = b.scroll; }
		mRows.push_back(r);
	};
	Games::List recent = Games::recent(20);
	if (recent.empty())
		recent = Games::neverPlayed(20);
	add("", recent, true);
	add("Favourites", Games::favourites(), false);
	for (auto& c : Games::collections())
		add(c, Games::inCollection(c), false);
	if (Conf::on("smart", true))
	{
		add("Never played", Games::neverPlayed(20), false);
		add("Not touched in a month", Games::longAgo(20), false);
		add("Short sessions", Games::shortOnes(20), false);
	}
	mRow = std::max(0, std::min(mRow, (int)mRows.size() - 1));
}

void HomeView::fillLibrary(bool keep)
{
	Games::List l = mConsole ? mConsole->games : Games::all();
	if (!mSearch.empty())
	{
		Games::List f;
		for (auto g : l) if (Games::matches(g, mSearch)) f.push_back(g);
		l.swap(f);
	}
	if (mShow.compare(0, 2, "c:") == 0)
	{
		Games::List in = Games::inCollection(mShow.substr(2)), f;
		for (auto g : l) if (std::find(in.begin(), in.end(), g) != in.end()) f.push_back(g);
		l.swap(f);
	}
	else if (mShow != "all")
	{
		Games::List f;
		for (auto g : l)
			if ((mShow == "fav" && g->favourite) || (mShow == "never" && g->played.empty()) || (mShow == "played" && !g->played.empty()))
				f.push_back(g);
		l.swap(f);
	}
	if (mSort != Games::BY_NAME)
		Games::sort(l, (Games::Sort)mSort);
	mGrid.swap(l);
	mCell = keep ? std::max(0, std::min(mCell, (int)mGrid.size() - 1)) : 0;
	if (!keep)
		mGridScroll = 0;
}

void HomeView::go(int tab)
{
	int last = mLab ? HOMELAB : CONSOLES;
	tab = std::max(0, std::min(last, tab));
	if (tab == mTab && !mConsole)
		return;
	mTab = tab;
	mConsole = nullptr;
	mChip = -1;
	mLetter = 0;
	mSearch.clear();
	mShow = "all";
	if (tab == LIBRARY)
		fillLibrary();
	if (tab == HOMELAB)
	{
		mLabRows.reset(new RowList(mWindow));
		mLabRows->openPanel("homelab", "Homelab");
	}
	else
		mLabRows.reset();
	if (tab == PC)
		mPc.reset(new PcShelf(mWindow));
	else
		mPc.reset();
	mTabShown = 0;
	moving();
}

void HomeView::side(int by)
{
	if (mTab == CONSOLES && mConsole)
	{
		auto& c = Games::consoles();
		int i = (int)(std::find(c.begin(), c.end(), mConsole) - c.begin()) + by;
		i = (i + (int)c.size()) % (int)c.size();
		mConsole = c[i];
		mConsoleAt = i;
		mSearch.clear();
		mChip = -1;
		mTabShown = 0;
		fillLibrary();
		return;
	}
	go(mTab + by);
}

Game* HomeView::current()
{
	if (mTab == HOME)
	{
		if (mRows.empty()) return nullptr;
		Row& r = mRows[mRow];
		return r.games[r.at];
	}
	if (mTab == LIBRARY || mConsole)
		return mChip < 0 && mCell < (int)mGrid.size() ? mGrid[mCell] : nullptr;
	return nullptr;
}

void HomeView::act(Game* g, bool fresh)
{
	if (!fresh)
	{
		auto s = Games::saves(g);
		if (const Games::Save* p = place(s, g))
		{
			play(mWindow, g, p);
			return;
		}
	}
	play(mWindow, g, nullptr, true);
}

void HomeView::search()
{
	mWindow->pushGui(new GuiTextEditPopupKeyboard(mWindow, "Search", mSearch, [this](const std::string& t) {
		mSearch = Utils::String::trim(t);
		mChip = -1;
		fillLibrary();
		if (mGrid.empty() && !mSearch.empty())
			say("Nothing found for " + mSearch);
	}, false));
}

static const char* sortName(int s) { return s == Games::BY_PLAYED ? "Last played" : s == Games::BY_COUNT ? "Most played" : "A to Z"; }

static std::string showName(const std::string& s)
{
	return s == "fav" ? "Favourites" : s == "never" ? "Never played" : s == "played" ? "Played" : s.compare(0, 2, "c:") == 0 ? s.substr(2) : "All games";
}

void HomeView::press(Key k)
{
	Window* w = mWindow;
	bool grid = mTab == LIBRARY || mConsole;
	if (k == L1) { side(-1); return; }
	if (k == R1) { side(1); return; }
	if (k == L2 || k == R2)
	{
		mOnGrid = grid;
		if (!grid) side(k == L2 ? -1 : 1); // in a library it may become a jump by letter: see hold() and release()
		return;
	}

	if (mTab == HOMELAB)
	{
		if (mLabRows && !mLabRows->press(k) && k == BACK)
			go(HOME);
		return;
	}

	if (mTab == PC)
	{
		if (mPc && !mPc->press(k))
			go(HOME);
		return;
	}

	if (mTab == HOME)
	{
		if (mRows.empty()) return;
		Row& r = mRows[mRow];
		switch (k)
		{
		case LEFT: if (r.at > 0) r.at--; break;
		case RIGHT: if (r.at + 1 < (int)r.games.size()) r.at++; break;
		case UP: if (mRow > 0) mRow--; break;
		case DOWN: if (mRow + 1 < (int)mRows.size()) mRow++; break;
		case BACK: if (mRow) mRow = 0; else r.at = 0; break;
		case Y: w->pushGui(new GamePage(w, current())); break;
		case X: go(LIBRARY); search(); break;
		default: break; // A: when it is let go, or after it was held
		}
		mHeld = false;
		return;
	}

	if (mTab == CONSOLES && !mConsole)
	{
		auto& c = Games::consoles();
		int n = (int)c.size();
		if (!n) return;
		switch (k)
		{
		case LEFT: if (mConsoleAt % 2) mConsoleAt--; break;
		case RIGHT: if (mConsoleAt % 2 == 0 && mConsoleAt + 1 < n) mConsoleAt++; break;
		case UP: if (mConsoleAt > 1) mConsoleAt -= 2; break;
		case DOWN: mConsoleAt = mConsoleAt + 2 < n ? mConsoleAt + 2 : mConsoleAt / 2 < (n - 1) / 2 ? n - 1 : mConsoleAt; break;
		case OK:
			mConsole = c[mConsoleAt];
			mChip = -1;
			mSearch.clear();
			mShow = "all";
			mTabShown = 0;
			mHeld = true; // this press is used up
			fillLibrary();
			break;
		case X: go(LIBRARY); search(); break;
		case BACK: go(HOME); break;
		default: break;
		}
		return;
	}

	// a library
	int n = (int)mGrid.size();
	int cols = std::max(5, (int)((W() - LEFT_EDGE * 2 + GAP) / (CARD + GAP)));
	if (mChip >= 0)
	{
		switch (k)
		{
		case LEFT: mChip = std::max(0, mChip - 1); break;
		case RIGHT: mChip = std::min(2, mChip + 1); break;
		case DOWN: case BACK: mChip = -1; break;
		case OK:
			mHeld = true;
			if (mChip == 0)
			{
				std::vector<Sheet::Item> i;
				for (int s = 0; s < 3; s++)
					i.push_back(Sheet::Item(sortName(s), [this, s] { mSort = s; fillLibrary(); }, "", s == mSort));
				w->pushGui(new Sheet(w, "Sort", i, mSort));
			}
			else if (mChip == 1)
			{
				std::vector<std::string> all = { "all", "fav", "played", "never" };
				for (auto& c : Games::collections()) all.push_back("c:" + c);
				std::vector<Sheet::Item> i;
				int at = 0;
				for (auto& s : all)
				{
					if (s == mShow) at = (int)i.size();
					i.push_back(Sheet::Item(showName(s), [this, s] { mShow = s; fillLibrary(); }, "", s == mShow));
				}
				bool hidden = Settings::getInstance()->getBool("ShowHiddenFiles");
				i.push_back(Sheet::Item(hidden ? "Leave hidden games out" : "Hidden games too", [this, hidden] {
					Settings::getInstance()->setBool("ShowHiddenFiles", !hidden);
					Settings::getInstance()->saveFile();
					reload();
				}));
				w->pushGui(new Sheet(w, "Show", i, at));
			}
			else
				surprise(w, mConsole);
			break;
		default: break;
		}
		return;
	}
	switch (k)
	{
	case LEFT: if (mCell > 0) mCell--; break;
	case RIGHT: if (mCell + 1 < n) mCell++; break;
	case UP:
		if (mCell >= cols) mCell -= cols;
		else if (mDown[UP] == 0) mChip = 0; // a new press, not one that is still held from below
		break;
	case DOWN: if (mCell + cols < n) mCell += cols; else if (mCell / cols < (n - 1) / cols) mCell = n - 1; break;
	case Y: if (current()) w->pushGui(new GamePage(w, current())); break;
	case X: search(); break;
	case BACK:
		if (!mSearch.empty() || mShow != "all") { mSearch.clear(); mShow = "all"; fillLibrary(); }
		else if (mConsole) { mConsole = nullptr; mTabShown = 0; }
		else go(HOME);
		break;
	case OK: mHeld = n == 0; break;
	default: break;
	}
}

void HomeView::release(Key k, int held)
{
	if (k == OK)
	{
		bool used = mHeld;
		mHeld = false;
		if (!used && held < 650)
			if (Game* g = current())
				act(g, false);
	}
	if ((k == L2 || k == R2) && mOnGrid)
	{
		mOnGrid = false;
		if (!mLetter) side(k == L2 ? -1 : 1);
		mLetterFor = 500; // the letter stays a moment
	}
}

void HomeView::hold(Key k, int held)
{
	if (k == OK && held >= 650 && !mHeld)
	{
		mHeld = true;
		if (Game* g = current())
			act(g, true);
		return;
	}
	if ((k == L2 || k == R2) && held > 320 && mOnGrid && !mGrid.empty() && mDown[k == L2 ? R2 : L2] < 0)
	{
		moving();
		if (held - mLetterStep < 0) mLetterStep = 0;
		if (mLetterStep == 0 || held - mLetterStep > (held > 2200 ? 110 : 190))
		{
			mLetterStep = held;
			letter(k == L2 ? -1 : 1);
		}
		mLetterFor = 500;
	}
}

void HomeView::letter(int by)
{
	if (mSort != Games::BY_NAME)
	{
		mSort = Games::BY_NAME;
		Game* g = current();
		fillLibrary(true);
		for (int i = 0; i < (int)mGrid.size(); i++)
			if (mGrid[i] == g) mCell = i;
	}
	mChip = -1;
	mCell = std::max(0, std::min(mCell, (int)mGrid.size() - 1));
	char now = mGrid[mCell]->letter();
	int i = mCell;
	if (by > 0)
	{
		while (i < (int)mGrid.size() && mGrid[i]->letter() == now) i++;
		if (i == (int)mGrid.size()) i = mCell;
	}
	else
	{
		while (i > 0 && mGrid[i - 1]->letter() == now) i--;
		if (i == mCell && i > 0) // already on its first game: to the letter before
		{
			now = mGrid[--i]->letter();
			while (i > 0 && mGrid[i - 1]->letter() == now) i--;
		}
	}
	mCell = i;
	mLetter = mGrid[mCell]->letter();
}

void HomeView::update(int ms)
{
	if (mLabRows)
		mLabRows->update(ms);
	if (mPc && mWindow->peekGui() && !dynamic_cast<PcPage*>(mWindow->peekGui()))
		mPc->update(ms);
	mTabShown = glide(mTabShown, 100, ms, 14);
	if (mLetterFor > 0 && mDown[L2] < 0 && mDown[R2] < 0)
	{
		moving();
		if ((mLetterFor -= ms) <= 0) { mLetter = 0; mLetterStep = 0; }
	}
	Game* g = current();
	mGridPath = g ? g->path() : "";
	if (g != mSoon)
	{
		mSoon = g;
		mSettleFor = 0;
		mContinue = false;
		moving();
	}
	else if (mSettleFor < 200)
	{
		moving();
		if ((mSettleFor += ms) >= 200 && g)
		{
			mSettled = g;
			auto s = Games::saves(g);
			mContinue = place(s, g) != nullptr;
			if (mBehind != g)
			{
				mBehindBefore = mBehind;
				mBehind = g;
				mBehindShown = 0;
			}
		}
	}
	if (mBehindShown < 1 && mBehind && Games::behind(mBehind))
	{
		mBehindShown = animated() ? std::min(1.f, mBehindShown + ms / 350.f) : 1.f;
		moving();
	}
	Page::update(ms);
}

// --- drawing --------------------------------------------------------------------------------------------------------

void HomeView::tile(Game* g, float x, float y, float w, float h, bool on, float dark)
{
	shadow(x, y + 5, w, h, 6, on ? 12 : 6, on ? .6f : .32f);
	if (on)
	{
		round(x - 4.5f, y - 4.5f, w + 9, h + 9, 10, WHITE);
		round(x - 2, y - 2, w + 4, h + 4, 8, INK);
	}
	bool wide = w > h * 1.2f;
	Picture* p = wide ? Games::wide(g, w, h) : Games::cover(g, w, h);
	if (!p || !p->tex || p->shown < 1)
		round(x, y, w, h, 6, 0x1B212AFF);
	draw(p, x, y, w, h, 1, dark);
	if (p && p->plain)
	{
		float px = w > 140 ? 14.5f : 12;
		auto l = wrap(g->title, px, w - 16, 3, true);
		float ly = p->tex ? y + h - 14 - (l.size() - 1) * (px + 2.5f) : y + h / 2 - (l.size() - 1) * (px + 2.5f) / 2;
		for (auto& s : l)
		{
			text(x + w / 2, ly, s, px, dark > .2f ? 0xB9C0CAFF : 0xF2F4F7FF, true, MIDDLE);
			ly += px + 2.5f;
		}
	}
	if (g->hidden)
		rect(x, y, w, h, fade(INK, .55f));
}

void HomeView::drawTabs()
{
	std::vector<std::string> names;
	int on = mTab;
	if (mConsole)
	{
		auto& c = Games::consoles();
		int n = (int)c.size(), i = (int)(std::find(c.begin(), c.end(), mConsole) - c.begin());
		if (n > 2) names = { c[(i + n - 1) % n]->name, c[i]->name, c[(i + 1) % n]->name };
		else for (auto x : c) names.push_back(x->name);
		on = n > 2 ? 1 : i;
	}
	else
	{
		names = { "Home", "Library", "Consoles" };
		if (mLab) { names.push_back("PC"); names.push_back("Homelab"); }
	}
	const float y = 25;
	float x = key(20, y, "L1"), room = mConsole ? (W() - 240) / 3 : 0;
	for (int i = 0; i < (int)names.size(); i++)
	{
		float w = text(x, y, names[i], 15, i == on ? WHITE : MUTE, true, FROM, mConsole ? (i == on ? room + 30 : room - 15) : 0);
		if (i == on)
		{
			float k = animated() ? std::min(1.f, mTabShown / 100) : 1;
			round(x + w * (1 - k) / 2, y + 13, std::max(3.f, w * k), 2.4f, 1.2f, WHITE);
		}
		x += w + 20;
	}
	key(x - 4, y, "R1");
	status(W() - 20);
}

void HomeView::drawHome()
{
	if (mRows.empty())
	{
		text(W() / 2, H() / 2 - 16, "No games yet", 20, WHITE, true, MIDDLE);
		text(W() / 2, H() / 2 + 14, "Put them on the card in the folder of their console", 13.5f, MUTE, false, MIDDLE);
		return;
	}
	const float BLOCK = 190;
	float to = mRow == 0 ? 0 : 338 + (mRow - 1) * BLOCK - (H() - 56 - BLOCK - 4);
	mScroll = glide(mScroll, to, mMs);
	clip(0, mScroll > 1 ? 48 : 0, W(), H());
	for (int pass = 0; pass < 2; pass++) // the selected one last, over its neighbours
		for (int i = 0; i < (int)mRows.size(); i++)
		{
			Row& r = mRows[i];
			if ((i == mRow) != (pass == 1))
				continue;
			bool here = i == mRow;
			if (r.big)
			{
				float y = 74 - mScroll, h = 196, w = 164, wideW = std::min(296.f, W() * .46f);
				// the first one is wide; further on the selected one stands a little in, so that you see what is left of it
				auto place = [&](int k) { return k == 0 ? 0.f : wideW + 14 + (k - 1) * (w + 14); };
				float go = r.at == 0 ? 0 : place(r.at) - 14;
				r.scroll = glide(r.scroll, go, mMs);
				if (y > -h - 80)
				{
					for (int k = 0; k <= (int)r.games.size(); k++)
					{
						int j = k == (int)r.games.size() ? r.at : k; // the selected one last
						if (k < (int)r.games.size() && k == r.at)
							continue;
						float x = 20 + place(j) - r.scroll, tw = j ? w : wideW;
						if (x > W() + 10 || x + tw < -10)
							continue;
						bool sel = here && j == r.at;
						tile(r.games[j], x, y, tw, h, sel, sel ? 0 : .18f);
					}
					Game* g = r.games[r.at];
					float x = 20 + place(r.at) - r.scroll, a = here ? 1 : .6f;
					text(x, y + h + 27, g->title, 19, fade(WHITE, a), true, FROM, W() - x - 20);
					text(x, y + h + 49, line(g), 13, fade(MUTE, a), false, FROM, W() - x - 20);
				}
				continue;
			}
			float y = 338 + (i - 1) * BLOCK - mScroll, h = 112, w = 96;
			if (y > H() || y < -BLOCK)
				continue;
			text(20, y + 14, r.title, 14.5f, SOFT);
			float step = w + 12, go = std::max(0.f, std::min(r.at * step - (W() - 40 - w) / 2, r.games.size() * step - 12 - (W() - 40)));
			r.scroll = glide(r.scroll, go, mMs);
			for (int k = 0; k <= (int)r.games.size(); k++)
			{
				int j = k == (int)r.games.size() ? r.at : k;
				if (k < (int)r.games.size() && k == r.at)
					continue;
				float x = 20 + j * step - r.scroll;
				if (x > W() + 10 || x + w < -10)
					continue;
				bool sel = here && j == r.at;
				tile(r.games[j], x, y + 34, w, h, sel, sel ? 0 : here ? .12f : .3f);
			}
			if (here)
			{
				Game* g = r.games[r.at];
				float n = text(20, y + 168, g->title, 15, WHITE, true, FROM, W() * .62f);
				text(20 + n + 12, y + 168.5f, g->console->name, 12.5f, MUTE, false, FROM, W() - n - 52);
			}
		}
	unclip();
}

void HomeView::drawGrid()
{
	int cols = std::max(5, (int)((W() - LEFT_EDGE * 2 + GAP) / (CARD + GAP)));
	float gap = (W() - LEFT_EDGE * 2 - cols * CARD) / (cols - 1), y0 = 98, step = TALL + 18;
	int rows_ = ((int)mGrid.size() + cols - 1) / cols, row = mCell / cols;
	float all = rows_ * step, room = H() - y0 - 46, to = std::max(0.f, std::min(row * step - (row ? step : 0), std::max(0.f, all - room + 6)));
	mGridScroll = glide(mGridScroll, to, mMs, 15);
	bool scrolled = mGridScroll > 1;
	clip(0, scrolled ? 88 : 60, W(), H());
	for (int pass = 0; pass < 2; pass++)
	{
		int first = std::max(0, (int)(mGridScroll / step) - 1) * cols, last = std::min((int)mGrid.size(), first + cols * ((int)(H() / step) + 4));
		for (int i = first; i < last; i++)
		{
			bool sel = i == mCell && mChip < 0;
			if (sel != (pass == 1))
				continue;
			float x = LEFT_EDGE + (i % cols) * (CARD + gap), y = y0 + (i / cols) * step - mGridScroll;
			if (y > H() || y + TALL < 50)
				continue;
			if (sel) tile(mGrid[i], x - 4, y - 5, CARD + 8, TALL + 10, true, 0);
			else tile(mGrid[i], x, y, CARD, TALL, false, .08f);
		}
	}
	unclip();
	std::string title = !mSearch.empty() ? "“" + mSearch + "”" : mShow != "all" ? showName(mShow) : mConsole ? mConsole->name : "All games";
	if (mChip >= 0)
	{
		text(20, 71, title, 19, WHITE, true, FROM, 220);
		const std::string l[3] = { sortName(mSort), showName(mShow), "Surprise me" };
		float x = W() - 20;
		for (int i = 2; i >= 0; i--)
		{
			float w = std::min(150.f, width(l[i], 12.5f) + (i == 2 ? 44 : 24));
			x -= w;
			round(x, 58, w, 26, 13, i == mChip ? WHITE : FIELD);
			Color c = i == mChip ? INK : SOFT;
			if (i == 2) dice(x + 20, 71, 14, c);
			text(x + (i == 2 ? 32 : 12), 71, l[i], 12.5f, c, true, FROM, w - 24);
			x -= 8;
		}
	}
	else
	{
		float n = text(20, 71, title, 19, WHITE, true, FROM, W() * .5f);
		if (Game* g = current())
			text(W() - 20, 71, g->title, 14, SOFT, true, UNTIL, W() - n - 70);
	}
	if (mGrid.empty())
		text(W() / 2, H() / 2, mSearch.empty() ? "Nothing here" : "Nothing found", 16, MUTE, true, MIDDLE);
	if (rows_ > 3)
	{
		float bar = std::max(20.f, room * room / all), y = y0 + (room - 12 - bar) * mGridScroll / std::max(1.f, all - room + 6);
		round(W() - 8, y, 3, bar, 1.5f, 0x4B5361FF);
	}
	if (mLetter)
	{
		float a = mLetterFor > 0 ? std::min(1.f, mLetterFor / 200.f) : 1;
		shadow(W() / 2 - 56, H() / 2 - 50, 112, 112, 20, 16, .6f * a);
		round(W() / 2 - 56, H() / 2 - 56, 112, 112, 20, fade(0x1A2029FF, .94f * a));
		text(W() / 2, H() / 2, std::string(1, mLetter), 64, fade(WHITE, a), true, MIDDLE);
	}
}

void HomeView::drawConsoles()
{
	auto& c = Games::consoles();
	mConsoleAt = std::max(0, std::min(mConsoleAt, (int)c.size() - 1));
	float w = (W() - 54) / 2, h = 112, step = h + 14, y0 = 66, all = ((c.size() + 1) / 2) * step, room = H() - y0 - 46;
	int row = mConsoleAt / 2;
	mConsoleScroll = glide(mConsoleScroll, std::max(0.f, std::min(row * step - (row ? step : 0), std::max(0.f, all - room))), mMs);
	clip(0, 50, W(), H());
	for (int pass = 0; pass < 2; pass++)
		for (int i = 0; i < (int)c.size(); i++)
		{
			bool sel = i == mConsoleAt;
			float x = 20 + (i % 2) * (w + 14), y = y0 + (i / 2) * step - mConsoleScroll;
			if (sel != (pass == 1) || y > H() || y + h < 40)
				continue;
			shadow(x, y + 5, w, h, 6, sel ? 12 : 6, sel ? .6f : .32f);
			if (sel)
			{
				round(x - 4.5f, y - 4.5f, w + 9, h + 9, 10, WHITE);
				round(x - 2, y - 2, w + 4, h + 4, 8, INK);
			}
			Picture* p = Games::banner(c[i], w, h);
			if (!p || !p->tex || p->shown < 1)
				round(x, y, w, h, 6, 0x181D25FF);
			draw(p, x, y, w, h, 1, sel ? 0 : .12f);
			text(x + 18, y + h / 2, c[i]->name, 18, WHITE, true, FROM, w - 36);
			if (sel)
				text(x + 18, y + h / 2 + 21, std::to_string(c[i]->games.size()) + (c[i]->games.size() == 1 ? " game" : " games"), 12, 0xC8CED6FF, false);
		}
	unclip();
}

void HomeView::render(const Transform4x4f&)
{
	unsigned now = SDL_GetTicks();
	mMs = std::min(60, (int)(now - mLast));
	mLast = now;
	rect(0, 0, W(), H(), INK);
	bool grid = mTab == LIBRARY || mConsole;
	if ((mTab == HOME || grid) && Conf::on("behind", true))
	{
		if (mBehindShown < 1)
			backdrop(mBehindBefore, 1);
		backdrop(mBehind, mBehindShown);
		if (grid)
			rect(0, 0, W(), H(), fade(INK, .84f));
		else
		{
			gradient(0, 0, W(), H() * .8f, fade(INK, .5f), INK);
			rect(0, H() * .8f, W(), H() * .2f + 1, INK);
		}
	}
	if (mTab == HOME) drawHome();
	else if (grid) drawGrid();
	else if (mTab == CONSOLES) drawConsoles();
	else if (mTab == PC && mPc) mPc->draw();
	else if (mLabRows) mLabRows->draw(20, 62, W() - 40, H() - 62 - 50, true);

	float b = H() - 50;
	gradient(0, b - 24, W(), 24, fade(INK, 0), INK);
	rect(0, b, W(), 50, INK);
	drawTabs();

	std::vector<std::pair<std::string, std::string>> f;
	std::string ok = Settings::getInstance()->getBool("InvertButtons") ? "B" : "A", back = ok == "A" ? "B" : "A";
	if (mTab == HOMELAB)
	{
		if (mLabRows && !mLabRows->okText().empty()) f.push_back({ ok, mLabRows->okText() });
		f.push_back({ back, "Back" });
	}
	else if (mTab == PC)
	{
		if (mPc && mPc->chosen()) f.push_back({ ok, "Open" });
		f.push_back({ "X", "Search" });
		f.push_back({ "Y", "Filter" });
	}
	else if (mTab == CONSOLES && !mConsole) f.push_back({ ok, "Open" });
	else if (mChip >= 0) f = { { ok, "Select" }, { back, "Back" } };
	else if (current())
	{
		f.push_back({ ok, mContinue ? "Continue" : "Play" });
		if (grid && !mConsole) f.push_back({ "X", "Search" });
		if (mConsole) f.push_back({ back, "Back" });
		f.push_back({ "Y", "More" });
	}
	else if (grid) f.push_back({ back, "Back" });
	footer(f);
	if (mWindow->peekGui() == this || !dynamic_cast<Page*>(mWindow->peekGui()))
		drawMessage();
}
