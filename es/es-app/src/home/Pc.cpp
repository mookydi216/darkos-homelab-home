#include "home/Pc.h"
#include "home/Rows.h"

#include "Settings.h"
#include "utils/FileSystemUtil.h"
#include "utils/StringUtil.h"
#include "platform.h"
#include "Scripting.h"
#include "Window.h"
#include "guis/GuiTextEditPopupKeyboard.h"

#include <algorithm>
#include <cerrno>
#include <csignal>
#include <ctime>
#include <fstream>
#include <iterator>
#include <rapidjson/document.h>
#include <cmath>
#include <SDL_timer.h>
#include <set>
#include <unistd.h>

using namespace Paint;

static const Color GREEN = 0x56D38CFF, LIGHT = 0x58A6FFFF, RED = 0xFF8A80FF;
static const char* const FILTERS[] = { "All", "On this console", "Not here yet", "Stream" };

static std::string okName() { return Settings::getInstance()->getBool("InvertButtons") ? "B" : "A"; }
static std::string backName() { return okName() == "A" ? "B" : "A"; }

// --- what the Homelab said -------------------------------------------------------------------------------------------

namespace
{
	struct Store
	{
		std::vector<PcGame> games;
		std::string error, moonlight, busy, busyStep; // busy: the game that is on its way
		double room = 0;
		unsigned version = 0, asked = 0, startedAt = 0;
		bool waiting = false, known = false;
		std::string started;                          // chosen here a moment ago: nothing shows on the Homelab yet
		std::set<std::string> wanted;                 // pictures that were asked for
		unsigned picturesAt = 0;
		std::shared_ptr<int> alive = std::make_shared<int>(0);
	};

	Store& store()
	{
		static Store* s = new Store(); // the helper may still answer while the program ends
		return *s;
	}

	std::string folder() { return Utils::FileSystem::getHomePath() + "/.cache/homelab-pc"; }

	std::vector<std::string> cells(const std::string& l)
	{
		std::vector<std::string> o;
		size_t a = 0, b;
		while ((b = l.find('\t', a)) != std::string::npos) { o.push_back(l.substr(a, b - a)); a = b + 1; }
		o.push_back(l.substr(a));
		return o;
	}

	bool readGame(const std::vector<std::string>& c, PcGame& g)
	{
		if (c.size() < 14 || c[0] != "PC")
			return false;
		g.id = c[1]; g.title = c[2]; g.appid = atoi(c[3].c_str());
		g.place = c[4] == "here" ? PcGame::HERE : c[4] == "can" ? PcGame::CAN : PcGame::STREAM;
		g.homelab = c[5] == "homelab";
		g.files = c[6] == "ready"; g.state = c[6];
		g.staged = c[7] == "1"; g.size = atof(c[8].c_str()); g.played = atoi(c[9].c_str());
		g.here = c[10]; g.step = c[11]; g.percent = atoi(c[12].c_str()); g.why = c[13]; g.update = c.size() > 14 ? c[14] : "";
		if (!g.why.empty()) g.why[0] = (char)toupper((unsigned char)g.why[0]);
		return true;
	}

	void take(const std::vector<std::string>& lines, const std::string& only)
	{
		Store& s = store();
		std::vector<PcGame> all;
		bool ok = false;
		std::string no;
		for (auto& l : lines)
		{
			auto c = cells(l);
			PcGame g;
			if (c[0] == "PCOK" && c.size() > 4)
			{
				ok = true;
				s.room = atof(c[1].c_str());
				s.moonlight = c[2]; s.busy = c[3]; s.busyStep = c[4];
			}
			else if (c[0] == "PCNO" && c.size() > 1) no = c[1];
			else if (readGame(c, g)) all.push_back(g);
		}
		moving();
		if (!ok)
		{
			s.error = no.empty() ? "This page needs a newer Homelab Retro" : no;
			s.version++;
			return;
		}
		s.error.clear();
		s.known = true;
		if (!s.started.empty() && (!s.busy.empty() || SDL_GetTicks() - s.startedAt > 12000))
			s.started.clear();
		if (only.empty())
			s.games.swap(all);
		else
			for (auto& n : all)
				for (auto& g : s.games)
					if (g.id == n.id) g = n;
		for (auto& g : s.games)
			if (g.id == s.started && g.step.empty() && g.why.empty()) g.step = "Starting";
		s.version++;
	}

	void ask(const std::string& only = "")
	{
		Store& s = store();
		if (s.waiting)
			return;
		s.waiting = true;
		s.asked = SDL_GetTicks();
		Panel::ask({ "page", only.empty() ? "homelab/pc" : "homelab/pc:" + only }, "", s.alive, [only](const std::vector<std::string>& l) {
			store().waiting = false;
			take(l, only);
			if (only.empty() && store().error.empty())
			{
				std::string t;
				for (auto& x : l) t += x + "\n";
				Utils::FileSystem::createDirectory(folder());
				Utils::FileSystem::writeAllText(folder() + "/list", t);
			}
		});
	}

	void open()
	{
		Store& s = store();
		if (!s.known && s.games.empty()) // what it was the last time, until the Homelab has answered
		{
			std::vector<std::string> l;
			for (auto& x : Utils::String::split(Utils::FileSystem::readAllText(folder() + "/list"), '\n'))
				if (!x.empty()) l.push_back(x);
			if (!l.empty())
			{
				take(l, "");
				for (auto& g : s.games) { g.step.clear(); g.why.clear(); }
				s.busy.clear();
				s.known = false;
			}
		}
		if (!s.asked || SDL_GetTicks() - s.asked > 60000)
			ask();
	}

	// asks again while something is on its way
	void follow(const std::string& only)
	{
		Store& s = store();
		bool busy = !s.busy.empty() || !s.started.empty();
		for (auto& g : s.games)
			busy |= !g.step.empty() && (only.empty() || g.id == only);
		if (busy && s.error.empty() && SDL_GetTicks() - s.asked > 8000)  // the bar on top is quicker; asking costs the console a second of work
			ask(only);
	}

	PcGame* find(const std::string& id)
	{
		for (auto& g : store().games)
			if (g.id == id) return &g;
		return nullptr;
	}

	// "" while it is not on the card; then it is asked for with the next bundle
	std::string pictureOf(const PcGame& g, const char* kind)
	{
		if (!g.appid)
			return "";
		std::string n = std::string(kind) + "-" + std::to_string(g.appid), f = folder() + "/" + n + ".jpg";
		if (!access(f.c_str(), R_OK))
			return f;
		if (access((folder() + "/" + n + ".none").c_str(), F_OK))
			store().wanted.insert(std::string(kind) + ":" + std::to_string(g.appid));
		return "";
	}

	void fetchPictures()
	{
		Store& s = store();
		if (s.wanted.empty() || s.waiting || !s.known || !s.error.empty() || SDL_GetTicks() - s.picturesAt < 400)
			return;
		std::string l;
		int n = 0;
		for (auto& w : s.wanted)
			if (n++ < 8) l += (l.empty() ? "" : ",") + w;
		s.wanted.clear(); // what is still missing is wanted again with the next picture on the screen
		s.waiting = true;
		Panel::ask({ "set", "homelab/pc", "pictures", l }, "", s.alive, [](const std::vector<std::string>&) {
			store().waiting = false;
			store().picturesAt = SDL_GetTicks();
			moving();
		});
	}

	std::string bytes(double n)
	{
		char b[32];
		if (n >= 1e9) snprintf(b, sizeof b, n >= 1e10 ? "%.0f GB" : "%.1f GB", n / 1e9);
		else snprintf(b, sizeof b, "%.0f MB", std::max(1., n / 1e6));
		return b;
	}

	// how far the running copy is, straight from the program that copies: the list itself is only asked for now and then
	struct Live { std::string id, step, speed, left; int percent = -1; };
	const Live& live()
	{
		static Live l;
		static unsigned next = 0;
		unsigned now = SDL_GetTicks();
		if (next && now < next) return l;
		next = now + 700;
		l = Live();
		const char* own = getenv("HOMELAB_WORK");
		std::ifstream f(own ? own : "/dev/shm/homelab-pc.json");
		std::string j((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
		rapidjson::Document d;
		d.Parse(j.c_str());
		if (d.HasParseError() || !d.IsObject()) return l;
		auto str = [&d](const char* k) { return std::string(d.HasMember(k) && d[k].IsString() ? d[k].GetString() : ""); };
		int pid = d.HasMember("pid") && d["pid"].IsInt() ? d["pid"].GetInt() : 0;
		if (pid <= 0 || (kill(pid, 0) && errno != EPERM)) return l;
		l.id = str("id"); l.step = str("step"); l.speed = str("speed"); l.left = str("left");
		l.percent = d.HasMember("percent") && d["percent"].IsNumber() ? (int)d["percent"].GetDouble() : -1;
		return l;
	}
	bool isLive(const PcGame& g) { return !live().id.empty() && (live().id == g.id || live().id == "update:" + g.id); }
	int percentOf(const PcGame& g) { return isLive(g) ? live().percent : g.percent; }

	std::string placeName(const PcGame& g)
	{
		if (isLive(g) && live().percent >= 0)
			return std::to_string(live().percent) + " %" + (live().speed.empty() ? "" : "  ·  " + live().speed);
		if (isLive(g) && !live().step.empty()) return live().step;
		if (!g.step.empty()) return g.percent >= 0 ? "Copying " + std::to_string(g.percent) + " %" : g.step;
		if (g.place == PcGame::HERE && g.update == "new") return "Update available";
		return FILTERS[1 + g.place];
	}

	Color placeColor(const PcGame& g) { return !g.step.empty() ? LIGHT : g.place == PcGame::HERE ? GREEN : g.place == PcGame::CAN ? LIGHT : MUTE; }

	void drawPicture(const PcGame& g, const char* kind, float x, float y, float w, float h, float corner, float dark)
	{
		std::string f = pictureOf(g, kind);
		Picture* p = f.empty() ? nullptr : Games::file(f, w, h, corner);
		if (!p || !p->tex || p->shown < 1)
			round(x, y, w, h, corner, 0x1B212AFF);
		if (p)
			draw(p, x, y, w, h, 1, dark);
		else if (corner > 0)
		{
			auto l = wrap(g.title, 14, w - 16, 4, true);
			float ly = y + h / 2 - (l.size() - 1) * 8.5f;
			for (auto& s : l) { text(x + w / 2, ly, s, 14, 0xB9C0CAFF, true, MIDDLE); ly += 17; }
		}
	}
}

// --- the shelf ------------------------------------------------------------------------------------------------------

PcShelf::PcShelf(Window* w) : mWindow(w), mFilter(0), mCell(0), mTop(false), mScroll(0), mVersion(0), mLast(0)
{
	open();
	fill();
}

int PcShelf::columns() const { return std::max(4, (int)((W() - 28) / 155)); }
bool PcShelf::chosen() const { return !mTop && mCell < (int)mShown.size(); }

bool PcShelf::fits(const PcGame& g) const
{
	// every word that was typed is somewhere in the name; signs do not count
	auto plain = [](const std::string& s) {
		std::string o;
		for (char c : Utils::String::toLower(s)) if (isalnum((unsigned char)c) || (c & 0x80) || c == ' ') o += c;
		return o;
	};
	std::string name = plain(g.title), tight = Utils::String::replace(name, " ", "");
	for (auto& w : Utils::String::split(plain(mSearch), ' '))
		if (!w.empty() && name.find(w) == std::string::npos && tight.find(w) == std::string::npos) return false;
	return true;
}

void PcShelf::search()
{
	mWindow->pushGui(new GuiTextEditPopupKeyboard(mWindow, "Search the PC games", mSearch, [this](const std::string& t) {
		mSearch = Utils::String::trim(t);
		mFilter = 0;
		mCell = 0;
		mTop = false;
		mShown.clear();
		fill();
		if (mShown.empty() && !mSearch.empty()) Page::say("Nothing found for " + mSearch);
	}, false));
}

void PcShelf::fill()
{
	auto& all = store().games;
	std::string at = mCell < (int)mShown.size() && mShown[mCell] < (int)all.size() ? all[mShown[mCell]].id : "";
	mShown.clear();
	// first what can be played here; the Homelab sends them by name
	for (int place = 0; place < 3; place++)
		for (int i = 0; i < (int)all.size(); i++)
			if (all[i].place == place && (!mFilter || mFilter == 1 + place) && fits(all[i]))
				mShown.push_back(i);
	mCell = std::max(0, std::min(mCell, (int)mShown.size() - 1));
	for (int i = 0; i < (int)mShown.size(); i++)
		if (all[mShown[i]].id == at) mCell = i;
	mVersion = store().version;
}

bool PcShelf::press(Page::Key k)
{
	int n = (int)mShown.size(), cols = columns();
	if (k == Page::X && !store().games.empty()) search();
	else if (k == Page::Y && !store().games.empty())
	{
		mFilter = (mFilter + 1) % 4;
		mCell = 0;
		mShown.clear();
		fill();
	}
	else if (k == Page::Y) { store().error.clear(); ask(); }
	else if (k == Page::BACK)
	{
		if (!mFilter && mSearch.empty()) return false;
		if (mFilter) mFilter = 0;
		else mSearch.clear();
		fill();
	}
	else if (mTop)
	{
		if (k == Page::LEFT || k == Page::RIGHT)
		{
			mFilter = std::max(0, std::min(3, mFilter + (k == Page::LEFT ? -1 : 1)));
			mCell = 0;
			mShown.clear();
			fill();
		}
		else if (k == Page::DOWN || k == Page::OK) mTop = false;
	}
	else switch (k)
	{
	case Page::LEFT: if (mCell > 0) mCell--; break;
	case Page::RIGHT: if (mCell + 1 < n) mCell++; break;
	case Page::UP: if (mCell >= cols) mCell -= cols; else mTop = true; break;
	case Page::DOWN: if (mCell + cols < n) mCell += cols; else if (n && mCell / cols < (n - 1) / cols) mCell = n - 1; break;
	case Page::OK: if (mCell < n) mWindow->pushGui(new PcPage(mWindow, store().games[mShown[mCell]].id)); break;
	default: break;
	}
	return true;
}

void PcShelf::update(int)
{
	if (mVersion != store().version)
		fill();
	follow("");
	fetchPictures();
}

void PcShelf::draw()
{
	unsigned now = SDL_GetTicks();
	int ms = std::min(60, (int)(now - mLast));
	mLast = now;
	Store& s = store();
	if (mVersion != s.version)
		fill();
	if (s.games.empty())
	{
		if (!s.error.empty())
		{
			text(W() / 2, H() / 2 - 14, s.error, 17, WHITE, true, MIDDLE, W() - 60);
			text(W() / 2, H() / 2 + 14, "Y tries again", 13, MUTE, false, MIDDLE);
		}
		else if (s.known) text(W() / 2, H() / 2, "No PC games yet", 17, MUTE, true, MIDDLE);
		else { spinner(W() / 2, H() / 2, 14); moving(); }
		return;
	}
	int count[4] = { 0, 0, 0, 0 };
	for (auto& g : s.games) if (fits(g)) { count[0]++; count[1 + g.place]++; }

	const float gap = 12, y0 = 98;
	int cols = columns(), row = mCell / cols, rows = ((int)mShown.size() + cols - 1) / cols;
	float cw = (W() - 32 - gap * (cols - 1)) / cols, ch = 146, step = ch + 46, room = H() - y0 - 46;
	float to = std::max(0.f, std::min(row * step - (room - step) / 2, rows * step - room + 4));
	float was = mScroll;
	mScroll = Page::animated() ? mScroll + (to - mScroll) * std::min(1.f, ms / 1000.f * 15) : to;
	if (std::fabs(mScroll - to) < .3f) mScroll = to;
	if (mScroll != was) moving();
	clip(0, mScroll > 1 ? 88 : 60, W(), H());
	for (int i = 0; i < (int)mShown.size(); i++)
	{
		const PcGame& g = s.games[mShown[i]];
		float x = 16 + (i % cols) * (cw + gap), y = y0 + (i / cols) * step - mScroll;
		if (y > H() || y + step < 50)
			continue;
		bool on = i == mCell && !mTop;
		if (on)
		{
			round(x - 5, y - 5, cw + 10, ch + 44, 12, WHITE);
			round(x - 2.6f, y - 2.6f, cw + 5.2f, ch + 39.2f, 10, INK);
		}
		drawPicture(g, "cover", x, y, cw, ch, 8, on ? 0 : .06f);
		text(x + 2, y + ch + 12, g.title, 12.5f, WHITE, true, FROM, cw - 4);
		Color c = placeColor(g);
		round(x + 3, y + ch + 24.5f, 7, 7, 3.5f, c);
		text(x + 15, y + ch + 28, placeName(g), 11, c, false, FROM, cw - 18);
	}
	unclip();
	float x = 16;
	for (int i = 0; i < 4; i++)
	{
		std::string l = (i || mSearch.empty() ? std::string(FILTERS[i]) : "“" + mSearch.substr(0, 12) + "”") + "  " + std::to_string(count[i]);
		float w = width(l, 12.5f) + 24;
		bool on = i == mFilter;
		if (on && mTop) round(x, 58, w, 26, 13, WHITE);
		else
		{
			round(x, 58, w, 26, 13, on ? LIGHT : 0x2C3542FF);
			round(x + 1.2f, 59.2f, w - 2.4f, 23.6f, 11.8f, on ? 0x1A2330FF : INK);
		}
		text(x + w / 2, 71, l, 12.5f, on && mTop ? INK : on ? WHITE : MUTE, true, MIDDLE);
		x += w + 8;
	}
	if (!s.error.empty()) text(W() - 20, 71, "Offline", 12, RED, true, UNTIL);
	else if (s.waiting && !s.known) { spinner(W() - 28, 71, 7); moving(); }
	if (mShown.empty())
		text(W() / 2, H() / 2, !mSearch.empty() ? "Nothing found for “" + mSearch + "”" : mFilter == 1 ? "Nothing yet. Look under “Not here yet”" : "Nothing here", 15, MUTE, true, MIDDLE, W() - 40);
}

// --- one game -------------------------------------------------------------------------------------------------------

PcPage::PcPage(Window* w, const std::string& id) : Page(w), mId(id), mAt(0) {}

void PcPage::busy()
{
	std::string id = mId;
	bool on = downloadBarOn();
	mWindow->pushGui(new Sheet(mWindow, "Downloads", {
		Sheet::Item(find(id) && find(id)->place == PcGame::HERE ? "Stop the update" : "Stop this download", [id] {
			// both names: it may be the game or its update that waits
			for (auto& what : { id, "update:" + id })
				Panel::ask({ "set", "homelab/pc", "drop", what }, "", store().alive, [](const std::vector<std::string>&) { store().asked = 0; store().started.clear(); ask(); });
			if (PcGame* g = find(id)) g->step.clear();
			say("Stopped");
		}),
		Sheet::Item("See all downloads", [this] { mWindow->pushGui(new DownloadsPage(mWindow)); }),
		Sheet::Item(on ? "Hide the download card" : "Show the download card", [on] { downloadBarOn(!on); }),
		Sheet::Item("Go on", nullptr) }));
}

void PcPage::take(bool update)
{
	Store& s = store();
	bool others = !s.busy.empty() || !s.started.empty();
	s.started = mId;
	s.startedAt = SDL_GetTicks();
	if (PcGame* g = find(mId)) { g->step = "Starting"; g->why.clear(); }
	PcGame* t = find(mId);
	Panel::ask({ "set", "homelab/pc", "take", (update ? "update:" : "") + mId + "|" + (t ? t->title : "") }, "", s.alive, [](const std::vector<std::string>&) {});
	say(others ? "In the queue. It starts by itself after the others" : "You can go on playing. The bell tells you when it is ready");
}

void PcPage::play()
{
	PcGame* g = find(mId);
	if (!g) return;
	if (Games::Game* game = Games::find(g->here)) { HomeView::play(mWindow, game); return; }
	mWindow->pushGui(new Sheet(mWindow, "The menu has to look at the card again", {
		Sheet::Item("Restart the menu", [] { Scripting::fireEvent("quit"); quitES(QuitMode::RESTART); }, "A few seconds"),
		Sheet::Item("Later", nullptr) }));
}

void PcPage::stream()
{
	Window* w = mWindow;
	PcGame* g = find(mId);
	if (!g) return;
	if (store().moonlight.empty()) // it may have come since the list was asked for
		for (auto& f : { std::string("/roms/ports/Moonlight New.sh"), std::string("/roms2/ports/Moonlight New.sh") })
			if (!access(f.c_str(), R_OK) && access((Utils::FileSystem::getParent(f) + "/moonlightnew/.homelab-copying").c_str(), F_OK))
				store().moonlight = f;
	if (store().moonlight.empty())
	{
		w->pushGui(new Sheet(w, "Streaming needs Moonlight, which is not here yet", {
			Sheet::Item("Get Moonlight", [] {
				Panel::ask({ "set", "homelab/pc", "take", "moonlight|Moonlight" }, "", store().alive, [](const std::vector<std::string>&) {});
				say("Moonlight is on its way. The bell tells you when it is ready"); }, "Free, from PortMaster"),
			Sheet::Item("Not now", nullptr) }));
		return;
	}
	auto show = [w] {
		if (Games::Game* m = Games::find(store().moonlight)) HomeView::play(w, m);
		else w->pushGui(new Sheet(w, "Moonlight is here. The menu has to look at the card again first", {
			Sheet::Item("Restart the menu", [] { Scripting::fireEvent("quit"); quitES(QuitMode::RESTART); }, "A few seconds"),
			Sheet::Item("Later", nullptr) }));
	};
	if (!g->appid) { show(); return; }
	say("Starting it on the PC");
	Panel::ask({ "set", "homelab/pc", "play", std::to_string(g->appid) }, "", store().alive, [show](const std::vector<std::string>& l) {
		for (auto& x : l)
			if (x.compare(0, 5, "PCNO\t") == 0) { say(x.substr(5)); return; }
		show();
	});
}

std::vector<PcPage::Button> PcPage::buttons()
{
	std::vector<Button> b;
	PcGame* g = find(mId);
	if (!g) return b;
	bool busy = !g->step.empty();
	if (g->place == PcGame::HERE)
	{
		b.push_back({ "Play", [this] { play(); } });
		if (busy) b.push_back({ "Updating", [this] { this->busy(); } });
		else if (!g->update.empty()) b.push_back({ g->update == "new" ? "Update" : "Look for an update", [this] { take(true); } });
	}
	else if (g->place == PcGame::CAN && busy)
		b.push_back({ "On its way", [this] { this->busy(); } });
	else if (g->place == PcGame::CAN && (g->files || g->staged))
		b.push_back({ g->why.empty() ? "Get it on this console" : "Try again", [this] { take(); } });
	else if (g->place == PcGame::CAN && g->appid && !g->homelab)
		b.push_back({ "Install it on the PC", [this] {
			PcGame* g = find(mId);
			if (!g) return;
			say("Steam on the PC asks where to put it");
			Panel::ask({ "set", "homelab/pc", "install", std::to_string(g->appid) }, "", store().alive, [](const std::vector<std::string>& l) {
				for (auto& x : l) if (x.compare(0, 5, "PCNO\t") == 0) say(x.substr(5));
			});
		} });
	b.push_back({ "Stream from the PC", [this] { stream(); } });
	return b;
}

void PcPage::press(Key k)
{
	auto b = buttons();
	mAt = std::max(0, std::min(mAt, (int)b.size() - 1));
	PcGame* g = find(mId);
	switch (k)
	{
	case LEFT: if (mAt > 0) mAt--; break;
	case RIGHT: if (mAt + 1 < (int)b.size()) mAt++; break;
	case BACK: close(); break;
	case OK: if (!b.empty()) b[mAt].act(); break;
	case Y:
		if (g && g->appid)
		{
			say("Starting it on the PC");
			Panel::ask({ "set", "homelab/pc", "play", std::to_string(g->appid) }, "", store().alive, [](const std::vector<std::string>& l) {
				for (auto& x : l) if (x.compare(0, 5, "PCNO\t") == 0) say(x.substr(5));
			});
		}
		break;
	default: break;
	}
}

void PcPage::update(int ms)
{
	follow(mId);
	fetchPictures();
	Page::update(ms);
}

void PcPage::render(const Transform4x4f&)
{
	rect(0, 0, W(), H(), INK);
	PcGame* g = find(mId);
	if (!g)
	{
		text(W() / 2, H() / 2, "This game is not on the list any more", 16, MUTE, true, MIDDLE);
		footer({ { backName(), "Back" } });
		return;
	}
	const float hero = 230 + std::max(0.f, H() - 480) * .6f;
	drawPicture(*g, "wide", 0, 0, W(), hero, 0, 0);
	gradient(0, 0, W(), 60, fade(INK, .45f), fade(INK, 0));
	gradient(0, hero * .3f, W(), hero * .7f, fade(INK, 0), INK);
	rect(0, hero - 1, W(), 3, INK);

	float y = hero - 80;
	text(24, y, g->title, 27, WHITE, true, FROM, W() - 48);
	std::string l = g->homelab ? "Downloaded by the Homelab" : "In your Steam library";
	if (g->played >= 60) l += "  ·  played " + std::to_string(g->played / 60) + (g->played < 120 ? " hour" : " hours");
	else if (g->played > 0) l += "  ·  played " + std::to_string(g->played) + " min";
	if (g->size > 0) l += "  ·  " + bytes(g->size);
	text(24, y + 31, l, 12.5f, 0xC8CED6FF, false, FROM, W() - 48);

	auto b = buttons();
	mAt = std::max(0, std::min(mAt, (int)b.size() - 1));
	float x = 24;
	y = hero - 24;
	for (int i = 0; i < (int)b.size(); i++)
	{
		bool on = i == mAt;
		float w = std::max(120.f, width(b[i].label, 15) + 40);
		if (on) shadow(x, y + 3, w, 44, 22, 8, .5f);
		round(x, y, w, 44, 22, on ? WHITE : 0x343A44FF);
		text(x + w / 2, y + 22, b[i].label, 15, on ? INK : WHITE, true, MIDDLE);
		x += w + 12;
	}

	y = hero + 48;
	auto card = [&](const std::vector<std::string>& lines) {
		round(24, y + 16, W() - 48, 20.f + lines.size() * 19, 9, PANEL);
		for (size_t i = 0; i < lines.size(); i++)
			text(42, y + 36 + i * 19.f, lines[i], 12.5f, SOFT, false);
	};
	if (g->place == PcGame::STREAM)
	{
		text(24, y, "Only as a stream", 14, WHITE);
		card(wrap("PortMaster has no version of this game that runs on this console. The PC runs it and sends the picture here. Both have to be on your home Wi-Fi.", 12.5f, W() - 90, 4));
	}
	else if (!g->why.empty() && g->step.empty())
	{
		text(24, y, "It did not work", 14, RED);
		card(wrap(g->why, 12.5f, W() - 90, 6));
	}
	else
	{
		int done = percentOf(*g);
		std::string pace = isLive(*g) ? (live().speed.empty() ? "" : "  ·  " + live().speed) + (live().left.empty() ? "" : "  ·  " + live().left) : "";
		bool here = g->place == PcGame::HERE, copying = done >= 0, busy = !g->step.empty();
		text(24, y, here && busy ? "Update: " + g->step : here ? "It is on this console" : "How it gets here", 14, WHITE);
		struct Step { std::string what, how; Color c; } s[3] = {
			{ g->homelab ? "The Homelab has downloaded the game" : "The Homelab takes the files from Steam on your PC",
			  here || g->files || g->staged ? "Ready" : g->homelab ? "Downloading" : "Not installed on the PC", here || g->files || g->staged ? GREEN : MUTE },
			{ "PortMaster adds the part that makes it run here", here || g->staged || copying ? "Ready" : busy ? g->step : "", here || g->staged || copying ? GREEN : LIGHT },
			{ "Copied to the card, then it is under Ports", here ? "Done" : copying ? std::to_string(done) + " %" + pace : bytes(store().room) + " free",
			  here ? GREEN : copying ? LIGHT : g->size > store().room ? RED : MUTE } };
		for (int i = 0; i < 3; i++)
		{
			float ry = y + 16 + i * 41;
			round(24, ry, W() - 48, 35, 9, PANEL);
			if (i == 2 && copying)
				round(24, ry, std::max(18.f, (W() - 48) * std::min(100, done) / 100), 35, 9, 0x24405EFF);
			text(42, ry + 17.5f, std::to_string(i + 1), 13, LIGHT, true, MIDDLE);
			float r = s[i].how.empty() ? 0 : std::min(W() * .5f, width(s[i].how, 11.5f));
			text(58, ry + 17.5f, s[i].what, 12.5f, SOFT, false, FROM, W() - 48 - 60 - r);
			if (r > 0) text(W() - 38, ry + 17.5f, s[i].how, 11.5f, s[i].c, true, UNTIL, r);
		}
	}
	status(W() - 20);
	std::vector<std::pair<std::string, std::string>> f = { { okName(), "Choose" } };
	if (g->appid) f.push_back({ "Y", "Play on the PC" });
	f.push_back({ backName(), "Back" });
	footer(f, W() > 660);
	drawMessage();
}

// --- everything that is on its way ----------------------------------------------------------------------------------

static std::string retro()
{
	if (const char* own = getenv("HOMELAB_RETRO")) return own; // for tests
	for (auto& d : { std::string("/roms/homelab-retro"), std::string("/roms2/homelab-retro"), Utils::FileSystem::getHomePath() + "/homelab-retro" })
		if (Utils::FileSystem::exists(d + "/retro-sync-client.py")) return d;
	return "";
}

static std::string whole(const std::string& file)
{
	std::ifstream f(file);
	return std::string((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
}

static std::string word(const rapidjson::Value& v, const char* k)
{
	return v.IsObject() && v.HasMember(k) && v[k].IsString() ? v[k].GetString() : "";
}

static int number(const rapidjson::Value& v, const char* k, int none)
{
	return v.IsObject() && v.HasMember(k) && v[k].IsNumber() ? (int)v[k].GetDouble() : none;
}

bool DownloadsPage::any() { return !retro().empty(); }

DownloadsPage::DownloadsPage(Window* w) : Page(w), mAt(0), mSince(0), mScroll(0) { read(); }

void DownloadsPage::read()
{
	const char* own = getenv("HOMELAB_WORK");
	std::string work = whole(own ? own : "/dev/shm/homelab-pc.json"), queue = whole(retro() + "/.pc-queue.json");
	rapidjson::Document w, q;
	w.Parse(work.c_str());
	q.Parse(queue.c_str());
	int pid = !w.HasParseError() ? number(w, "pid", 0) : 0;
	bool alive = pid > 0 && (!kill(pid, 0) || errno == EPERM);
	std::string all = (alive ? work : "") + "\n" + queue + std::to_string(time(nullptr) / 60);
	if (all == mRead) return;
	mRead = all;
	std::string at = mAt < (int)mLines.size() ? mLines[mAt].id : "", now;
	mLines.clear();
	auto what = [](const std::string& id) { return std::string(id.compare(0, 7, "update:") ? "" : "Update"); };
	if (alive)
	{
		now = word(w, "id");
		std::string t = word(w, "step"), l = word(w, "left"), s = word(w, "speed");
		if (!s.empty()) t += "  ·  " + s;
		if (!l.empty()) t += "  ·  " + l + " left";
		std::string name = word(w, "title");
		mLines.push_back({ Line::NOW, now, name.empty() ? now : name, t, "", number(w, "percent", -1) });
	}
	if (!q.HasParseError() && q.IsObject())
	{
		if (q.HasMember("wait") && q["wait"].IsArray())
			for (auto& e : q["wait"].GetArray())
				if (word(e, "id") != now)
					mLines.push_back({ Line::WAITS, word(e, "id"), word(e, "title"), what(word(e, "id")), "Waiting", -1 });
		if (q.HasMember("recent") && q["recent"].IsArray())
			for (auto& e : q["recent"].GetArray())
			{
				bool ok = e.IsObject() && e.HasMember("ok") && e["ok"].IsBool() && e["ok"].GetBool();
				int m = std::max(0, (int)(time(nullptr) - number(e, "at", 0)) / 60);
				std::string ago = m < 1 ? "just now" : m < 60 ? std::to_string(m) + " min ago" : m < 2880 ? std::to_string(m / 60) + " h ago" : std::to_string(m / 1440) + " days ago";
				mLines.push_back({ ok ? Line::DONE : Line::FAILED, word(e, "id"), word(e, "title"), word(e, "text"), ago, -1 });
			}
	}
	mAt = std::max(0, std::min(mAt, (int)mLines.size() - 1));
	for (int i = 0; i < (int)mLines.size(); i++)
		if (mLines[i].id == at) { mAt = i; break; }
	moving();
}

void DownloadsPage::update(int ms)
{
	if ((mSince += ms) > 1000) { mSince = 0; read(); }
	Page::update(ms);
}

void DownloadsPage::press(Key k)
{
	if (k == BACK) { close(); return; }
	if (k == UP && mAt > 0) mAt--;
	else if (k == DOWN && mAt + 1 < (int)mLines.size()) mAt++;
	else if (k == X) { downloadBarOn(!downloadBarOn()); say(downloadBarOn() ? "The download card is shown" : "The download card is hidden"); }
	else if (k == OK && mAt < (int)mLines.size())
	{
		Line l = mLines[mAt];
		auto send = [l](const std::string& how) {
			Panel::ask({ "set", "homelab/pc", how, how == "take" ? l.id + "|" + l.title : l.id }, "", store().alive, [](const std::vector<std::string>&) { store().asked = 0; ask(); });
		};
		if (l.kind == Line::NOW || l.kind == Line::WAITS)
			mWindow->pushGui(new Sheet(mWindow, l.title, {
				Sheet::Item(l.kind == Line::NOW ? "Stop it" : "Take it out of the queue", [send] { send("drop"); say("Stopped. What was copied stays, so it can go on later"); }),
				Sheet::Item("Leave it", nullptr) }));
		else if (l.kind == Line::FAILED)
			mWindow->pushGui(new Sheet(mWindow, l.title, {
				Sheet::Item("Try again", [send] { send("take"); say("In the queue"); }),
				Sheet::Item("Not now", nullptr) }));
	}
}

void DownloadsPage::render(const Transform4x4f&)
{
	rect(0, 0, W(), H(), INK);
	const float y0 = 66, room = H() - y0 - 46;
	std::vector<float> at;
	float y = 0;
	int before = -1;
	auto head = [](int k) { return k == Line::NOW ? 0 : k == Line::WAITS ? 1 : 2; };
	for (auto& l : mLines)
	{
		if (head(l.kind) != before) { y += before < 0 ? 24 : 34; before = head(l.kind); }
		at.push_back(y);
		y += l.kind == Line::NOW ? 80 : 50;
	}
	float to = 0;
	if (mAt < (int)at.size()) to = std::max(0.f, std::min(at[mAt] - room / 2 + 30, y - room + 4));
	mScroll = glide(mScroll, to, 16, 15);
	clip(0, y0 - 10, W(), H() - y0 - 34);
	static const char* const HEADS[] = { "Now", "Waiting", "Finished" };
	before = -1;
	for (int i = 0; i < (int)mLines.size(); i++)
	{
		const Line& l = mLines[i];
		float ly = y0 + at[i] - mScroll, h = l.kind == Line::NOW ? 72 : 44;
		if (head(l.kind) != before) { before = head(l.kind); text(24, ly - 13, HEADS[before], 12.5f, MUTE); }
		if (i == mAt) { round(17, ly - 3, W() - 34, h + 6, 13, WHITE); round(19.4f, ly - .6f, W() - 38.8f, h + 1.2f, 11, INK); }
		round(20, ly, W() - 40, h, 10, PANEL);
		if (l.kind == Line::NOW)
		{
			std::string p = l.percent >= 0 ? std::to_string(l.percent) + " %" : "";
			float r = p.empty() ? 0 : text(W() - 36, ly + 20, p, 16, WHITE, true, UNTIL) + 14;
			text(36, ly + 20, l.title, 16, WHITE, true, FROM, W() - 72 - r);
			text(36, ly + 40, l.text, 12, MUTE, false, FROM, W() - 72);
			round(36, ly + 55, W() - 72, 6, 3, FIELD);
			if (l.percent >= 0) round(36, ly + 55, std::max(6.f, (W() - 72) * std::min(100, l.percent) / 100), 6, 3, LIGHT);
			continue;
		}
		Color c = l.kind == Line::DONE ? GREEN : l.kind == Line::FAILED ? RED : LIGHT;
		round(36, ly + h / 2 - 3.5f, 7, 7, 3.5f, c);
		float r = text(W() - 36, ly + h / 2, l.right, 11.5f, MUTE, false, UNTIL) + 14;
		text(54, ly + (l.text.empty() ? h / 2 : 15), l.title, 13.5f, WHITE, true, FROM, W() - 90 - r);
		if (!l.text.empty()) text(54, ly + 31, l.text, 11, l.kind == Line::FAILED ? RED : MUTE, false, FROM, W() - 90 - r);
	}
	unclip();
	if (mLines.empty())
	{
		text(W() / 2, H() / 2 - 12, "Nothing is on its way", 17, WHITE, true, MIDDLE);
		text(W() / 2, H() / 2 + 14, "Pick a game under PC to put it on this console", 13, MUTE, false, MIDDLE);
	}
	text(20, 27, "Downloads", 20, WHITE);
	status(W() - 20);
	std::vector<std::pair<std::string, std::string>> f;
	if (mAt < (int)mLines.size() && mLines[mAt].kind != Line::DONE) f.push_back({ okName(), "Choose" });
	f.push_back({ "X", downloadBarOn() ? "Hide the card" : "Show the card" });
	f.push_back({ backName(), "Back" });
	footer(f, W() > 660);
	drawMessage();
}
