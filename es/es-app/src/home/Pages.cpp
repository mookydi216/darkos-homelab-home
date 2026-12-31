#include "home/Pages.h"
#include "home/Rows.h"

#include "components/VideoVlcComponent.h"
#include "FileData.h"
#include "guis/GuiMetaDataEd.h"
#include "guis/GuiMsgBox.h"
#include "guis/GuiTextEditPopupKeyboard.h"
#include "Log.h"
#include "platform.h"
#include "renderers/Renderer.h"
#include "scrapers/ThreadedScraper.h"
#include "Settings.h"
#include "SystemData.h"
#include "utils/FileSystemUtil.h"
#include "utils/StringUtil.h"
#include "VolumeControl.h"
#include "Window.h"

#include <sys/stat.h>
#include <SDL_timer.h>
#include <algorithm>
#include <cerrno>
#include <cmath>
#include <csignal>
#include <cstring>
#include <ctime>
#include <dirent.h>
#include <fstream>
#include <unistd.h>

using namespace Paint;
using Games::Game;

static const char DOT[] = "  ·  ";

// --- what all pages share -------------------------------------------------------------------------------------------

static std::string sMessage;
static unsigned sMessageUntil = 0;

Page::Page(Window* w) : GuiComponent(w), mStartAlone(false), mIgnoreStart(0)
{
	setSize((float)Renderer::getScreenWidth(), (float)Renderer::getScreenHeight());
	for (int i = 0; i < KEYS; i++)
	{
		mDown[i] = -1;
		mAgain[i] = 0;
	}
}

void Page::close() { delete this; }
void Page::onHide() { forget(); GuiComponent::onHide(); }
void Page::topWindow(bool)
{
	// the button that opened or closed the other page was let go there
	for (int& d : mDown)
		d = -1;
	mIgnoreStart = 0;
	moving();
}

bool Page::animated() { return Conf::on("animations", true); }

void Page::say(const std::string& t, int ms)
{
	sMessage = t;
	sMessageUntil = SDL_GetTicks() + (ms > 0 ? (unsigned)ms : 2600 + (unsigned)t.size() * 25);
	moving();
}

void Page::song(const std::string& name)
{
	static bool first = true; // the one that starts with the menu is not announced
	int s = atoi(Conf::get("song", "3").c_str());
	if (!first && s > 0 && sMessage.empty()) say("♪  " + name, s * 1000);
	first = false;
}

// --- the bar on top while something downloads: Homelab Retro writes how far it is ---------------------------------------
namespace
{
	const char* const WORK = "/dev/shm/homelab-pc.json";
	std::string sGoing, sGoingName, sGoingAtText;
	int sGoingAt = -1, sGoingMore = 0;

	std::string barOff() { return Utils::FileSystem::getHomePath() + "/.config/homelab-home/no-download-bar"; }

	std::string word(const std::string& j, const std::string& key)
	{
		size_t a = j.find("\"" + key + "\": ");
		if (a == std::string::npos) return "";
		a += key.size() + 4;
		if (j[a] != '"') return j.substr(a, j.find_first_of(",}", a) - a);
		std::string o;
		for (a++; a < j.size() && j[a] != '"'; a++)
		{
			if (j[a] == '\\' && a + 1 < j.size()) a++;
			o += j[a];
		}
		return o;
	}

	// once a second; true when the line changed
	bool readWork()
	{
		static unsigned next = 0;
		unsigned now = SDL_GetTicks();
		if (next && now < next) return false;
		next = now + 1000;
		static std::string wasAt;
		std::string t, was = sGoing;
		sGoingName.clear();
		sGoingAtText.clear();
		const char* own = getenv("HOMELAB_WORK"); // for tests
		std::ifstream f(own ? own : WORK);
		std::string j((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
		int pid = atoi(word(j, "pid").c_str());
		sGoingAt = -1;
		sGoingMore = 0;
		if (pid > 0 && (!kill(pid, 0) || errno == EPERM) && access(barOff().c_str(), F_OK))
		{
			int at = atoi(word(j, "percent").c_str()), more = atoi(word(j, "waiting").c_str());
			auto add = [&t](const std::string& s) { if (!s.empty()) t += (t.empty() ? "" : "  ·  ") + s; };
			sGoingName = word(j, "title");
			sGoingAtText = at >= 0 ? std::to_string(std::min(100, at)) + " %" : "";
			if (at >= 0) sGoingAt = std::min(100, at);
			else add(word(j, "step"));
			add(word(j, "speed"));
			if (!word(j, "left").empty()) add(word(j, "left") + " left");
			sGoingMore = std::min(99, std::max(0, more));
		}
		sGoing = pid > 0 && !sGoingName.empty() && (!t.empty() || !sGoingAtText.empty()) ? sGoingName + "\n" + t : "";
		if (sGoingAtText != wasAt) { wasAt = sGoingAtText; return true; }
		return sGoing != was;
	}
}

bool Page::downloadBarOn() { return access(barOff().c_str(), F_OK) != 0; }

void Page::downloadBarOn(bool on)
{
	Utils::FileSystem::createDirectory(Utils::FileSystem::getParent(barOff()));
	if (on) unlink(barOff().c_str());
	else Utils::FileSystem::writeAllText(barOff(), "1");
}

// What is being fetched, as a small card at the bottom left; "room" is what the buttons on the right leave free.
void Page::downloadCard(float room)
{
	const Color BLUE = 0x5AA9FFFF;
	const float x = 14, y = H() - 43, h = 37;
	size_t nl = sGoing.find('\n');
	std::string line = nl == std::string::npos ? "" : sGoing.substr(nl + 1);
	if (room < 60) return;
	float inner = std::max(width(sGoingName, 13) + (sGoingMore > 0 ? 32 : 0), width(line, 10.5f, false));
	float w = std::min(room, 46 + inner + 16);
	bool words = room > 130;
	if (!words) w = h;
	shadow(x, y + 2, w, h, h / 2, 7, .45f);
	round(x, y, w, h, h / 2, 0x2A3442FF);
	round(x + 1, y + 1, w - 2, h - 2, h / 2 - 1, 0x182029FF);
	ring(x + h / 2, y + h / 2, 29, sGoingAt, BLUE);
	if (sGoingAt >= 0)
		text(x + h / 2, y + h / 2, std::to_string(sGoingAt), 10.5f, WHITE, true, MIDDLE);
	else
	{	// nothing to count yet: a small arrow down
		rect(x + h / 2 - 1, y + h / 2 - 6, 2, 7, BLUE);
		for (int i = 0; i < 5; i++) rect(x + h / 2 - 5 + i, y + h / 2 + i, 10 - 2 * i, 1, BLUE);
	}
	if (!words) return;
	float t = text(x + 43, y + 12, sGoingName, 13, WHITE, true, FROM, w - 59 - (sGoingMore > 0 ? 32 : 0));
	if (sGoingMore > 0)
	{
		round(x + 43 + t + 7, y + 5, 24, 14, 7, 0x5AA9FF33);
		text(x + 43 + t + 19, y + 12, "+" + std::to_string(sGoingMore), 10, BLUE, true, MIDDLE);
	}
	text(x + 43, y + 26, line, 10.5f, MUTE, false, FROM, w - 57);
}

void Page::drawMessage()
{
	if (sMessage.empty())
		return;
	int left = (int)(sMessageUntil - SDL_GetTicks());
	if (left <= 0)
	{
		sMessage.clear();
		moving();
		return;
	}
	moving();
	float a = std::min(1.f, left / 250.f), w = std::min(W() - 60, width(sMessage, 13.5f) + 32), x = (W() - w) / 2, y = H() - 86;
	shadow(x, y + 3, w, 36, 18, 8, .5f * a);
	round(x, y, w, 36, 18, fade(0x3A424FFF, a));
	text(W() / 2, y + 18, sMessage, 13.5f, fade(WHITE, a), true, MIDDLE, w - 28);
}

bool Page::input(InputConfig* config, Input in)
{
	moving();
	bool on = in.value != 0;
	for (int k = 0; k < KEYS; k++)
	{
		bool mine = false;
		switch (k)
		{
		case UP: mine = config->isMappedLike("up", in); break;
		case DOWN: mine = config->isMappedLike("down", in); break;
		case LEFT: mine = config->isMappedLike("left", in); break;
		case RIGHT: mine = config->isMappedLike("right", in); break;
		case OK: mine = config->isMappedTo(BUTTON_OK, in); break;
		case BACK: mine = config->isMappedTo(BUTTON_BACK, in); break;
		case X: mine = config->isMappedTo("x", in); break;
		case Y: mine = config->isMappedTo("y", in); break;
		case L1: mine = config->isMappedTo("leftshoulder", in) || config->isMappedTo("pageup", in); break;
		case R1: mine = config->isMappedTo("rightshoulder", in) || config->isMappedTo("pagedown", in); break;
		case L2: mine = config->isMappedTo("lefttrigger", in) || config->isMappedTo("l2", in); break;
		case R2: mine = config->isMappedTo("righttrigger", in) || config->isMappedTo("r2", in); break;
		case START: mine = config->isMappedTo("start", in); break;
		case SELECT: mine = config->isMappedTo("select", in); break;
		}
		if (!mine)
			continue;
		if (!on)
		{
			int held = mDown[k];
			if (held < 0)
				continue; // pressed on the page before this one
			mDown[k] = -1;
			if (k == START)
			{
				if (!mStartAlone || mIgnoreStart > 0 || held > 900)
					return true;
				start();
			}
			else
				release((Key)k, held);
			return true;
		}
		if (mDown[k] >= 0)
			return true;
		mDown[k] = 0;
		mAgain[k] = 380;
		if (k == START)
		{
			mStartAlone = true;
			return true;
		}
		if (mDown[START] >= 0) // Start + X belongs to the quick panel, which presses Start once more to be out of the way
		{
			mStartAlone = false;
			mIgnoreStart = 600;
			mDown[k] = -1;
			return true;
		}
		if (k == SELECT) select();
		else press((Key)k);
		return true; // the page may be gone now
	}
	return true;
}

void Page::update(int ms)
{
	Panel::deliver();
	if (readWork())
		moving();
	if (mIgnoreStart > 0)
		mIgnoreStart -= ms;
	for (int k = 0; k < KEYS; k++)
	{
		if (mDown[k] < 0)
			continue;
		mDown[k] += ms;
		if (k > RIGHT)
		{
			hold((Key)k, mDown[k]);
			continue;
		}
		moving();
		if ((mAgain[k] -= ms) <= 0)
		{
			mAgain[k] = mDown[k] > 1600 ? 55 : 95;
			press((Key)k);
			return;
		}
	}
}

void Page::start()
{
	if (Panel::there()) Panel::open();
	else select();
}

void Page::select() { HomeView::settings(mWindow); }

float Page::glide(float now, float to, int ms, float speed)
{
	if (!animated() || std::fabs(to - now) < .4f)
		return to;
	moving();
	return now + (to - now) * (1 - std::exp(-speed * ms / 1000.f));
}

static std::string firstLine(const std::string& path)
{
	std::ifstream f(path);
	std::string l;
	std::getline(f, l);
	return l;
}

struct Status { int bars, percent; bool charging, battery; };

static const Status& readStatus()
{
	static Status s = { -1, 0, false, false };
	static unsigned next = 0;
	static std::string pack;
	unsigned now = SDL_GetTicks();
	if (next && now < next)
		return s;
	next = now + 5000;
	s.bars = -1;
	std::ifstream w("/proc/net/wireless");
	std::string l;
	std::getline(w, l);
	std::getline(w, l);
	while (std::getline(w, l))
	{
		std::string dev = Utils::String::trim(l.substr(0, l.find(':')));
		int link = atoi(l.substr(std::min(l.size(), l.find(':') + 1)).c_str() + 5), dbm = 0;
		float a, b;
		if (sscanf(l.c_str() + l.find(':') + 1, " %*s %f %f", &a, &b) == 2) { link = (int)a; dbm = (int)b; }
		if (firstLine("/sys/class/net/" + dev + "/operstate") == "up")
			s.bars = dbm < 0 ? (dbm > -60 ? 3 : dbm > -72 ? 2 : 1) : link > 45 ? 3 : link > 25 ? 2 : 1;
	}
	if (pack.empty())
		if (DIR* d = opendir("/sys/class/power_supply"))
		{
			while (dirent* e = readdir(d))
				if (e->d_name[0] != '.' && firstLine(std::string("/sys/class/power_supply/") + e->d_name + "/type") == "Battery")
					pack = std::string("/sys/class/power_supply/") + e->d_name;
			closedir(d);
		}
	s.battery = !pack.empty();
	if (s.battery)
	{
		s.percent = atoi(firstLine(pack + "/capacity").c_str());
		std::string st = firstLine(pack + "/status");
		s.charging = st == "Charging" || st == "Full";
	}
	// the quick panel keeps one number for both, made from what really went in and out; the chip's own jumps with the charger
	struct stat st;
	int pc = 0, up = 0;
	const char* shared = "/dev/shm/quickpanel.battery";
	if (!stat(shared, &st) && std::abs((long)(time(nullptr) - st.st_mtime)) < 30 && sscanf(firstLine(shared).c_str(), "%d %d", &pc, &up) == 2 && pc >= 0 && pc <= 100)
	{
		s.battery = true;
		s.percent = pc;
		s.charging = up != 0;
	}
	return s;
}

void Page::status(float right)
{
	const Status& s = readStatus();
	const float y = 25;
	time_t t = time(nullptr);
	struct tm m;
	tzset(); // the time zone may have been put right meanwhile
	localtime_r(&t, &m);
	char c[16];
	strftime(c, sizeof c, Settings::getInstance()->getBool("ClockMode12") ? "%I:%M" : "%H:%M", &m);
	const char* clock = Settings::getInstance()->getBool("ClockMode12") && c[0] == '0' ? c + 1 : c;
	if (m.tm_year > 100)
		right -= text(right, y, clock, 14, WHITE, true, UNTIL) + 14;
	if (s.battery)
	{
		battery(right - 23, y, s.percent, s.charging);
		right -= 33;
	}
	if (s.bars >= 0)
		wifi(right - 9, y - 1, WHITE, s.bars);
}

float Page::key(float x, float y, const std::string& n)
{
	round(x, y - 9, 22, 18, 4, 0x788090FF);
	round(x + 1, y - 8, 20, 16, 3, 0x12161DFF);
	text(x + 11, y, n, 10, MUTE, true, MIDDLE);
	return x + 36;
}

void Page::footer(const std::vector<std::pair<std::string, std::string>>& r, bool left)
{
	float y = H() - 22, x = W() - 4;
	for (auto& k : r)
		x -= (k.first.size() == 1 ? 18 : width(k.first, 9.5f) + 12) + 6 + width(k.second, 12, false) + 16;
	if (!sGoing.empty())
		downloadCard(x - 14 - 12);
	else if (left)
	{
		float l = button(20, y, "START", Panel::there() ? "Quick panel" : "Settings");
		if (Panel::there())
			button(l, y, "SELECT", "Settings");
	}
	for (auto& k : r)
		x = button(x, y, k.first, k.second);
}

void Page::backdrop(Game* g, float strength)
{
	if (!g || strength <= 0)
		return;
	draw(Games::behind(g), 0, 0, W(), H(), strength);
}

// The buttons keep their place when A and B are swapped in the settings
static std::string okName() { return Settings::getInstance()->getBool("InvertButtons") ? "B" : "A"; }
static std::string backName() { return Settings::getInstance()->getBool("InvertButtons") ? "A" : "B"; }

// --- a list over the page -------------------------------------------------------------------------------------------

Sheet::Sheet(Window* w, const std::string& title, const std::vector<Item>& items, int at) : Page(w), mTitle(title), mItems(items), mAt(std::max(0, std::min(at, (int)items.size() - 1))), mScroll(-1), mShown(animated() ? 0.f : 1.f) { moving(); }

void Sheet::press(Key k)
{
	int n = (int)mItems.size();
	switch (k)
	{
	case UP: if (n) mAt = mAt > 0 ? mAt - 1 : mDown[UP] > 0 ? 0 : n - 1; break;
	case DOWN: if (n) mAt = mAt < n - 1 ? mAt + 1 : mDown[DOWN] > 0 ? n - 1 : 0; break;
	case L1: case L2: mAt = std::max(0, mAt - 6); break;
	case R1: case R2: mAt = std::max(0, std::min(n - 1, mAt + 6)); break;
	case BACK: close(); break;
	case OK:
	{
		if (!n) { close(); break; }
		Item i = mItems[mAt];
		if (i.stay)
		{
			if (i.act) i.act();
			if (again) setItems(again());
			break;
		}
		Window* w = mWindow;
		(void)w;
		close();
		if (i.act) i.act();
		break;
	}
	default: break;
	}
}

void Sheet::update(int ms)
{
	if (mShown < 1)
	{
		mShown = std::min(1.f, mShown + ms / 140.f);
		moving();
	}
	Page::update(ms);
}

void Sheet::render(const Transform4x4f&)
{
	bool pics = false;
	for (auto& i : mItems) pics |= !i.picture.empty();
	auto title = wrap(mTitle, 16, 336, 3, true);
	float rh = pics ? 74 : 44, w = 380, top = mTitle.empty() ? 12 : 30 + 22 * title.size(), all = mItems.size() * rh, room = std::min(all, H() - 120 - top), h = top + room + 12;
	float a = 1 - (1 - mShown) * (1 - mShown), x = (W() - w) / 2, y = (H() - h) / 2 + (1 - a) * 18;
	rect(0, 0, W(), H(), fade(0x05070AFF, .62f * a));
	shadow(x, y + 6, w, h, 14, 16, .6f * a);
	round(x, y, w, h, 14, fade(PANEL, a));
	for (size_t i = 0; i < title.size(); i++)
		text(x + 22, y + 28 + 22 * i, title[i], 16, fade(WHITE, a), true);
	float to = std::max(0.f, std::min(mAt * rh - (room - rh) / 2, all - room));
	mScroll = mScroll < 0 || !animated() ? to : mScroll + (to - mScroll) * .28f;
	if (std::fabs(mScroll - to) > .4f) moving();
	clip(x, y + top, w, room);
	for (int i = 0; i < (int)mItems.size(); i++)
	{
		float ry = y + top + i * rh - mScroll;
		if (ry + rh < y + top || ry > y + top + room)
			continue;
		const Item& it = mItems[i];
		if (i == mAt)
			round(x + 10, ry + 1, w - 20, rh - 2, 8, fade(FIELD, a));
		float tx = x + 24, right = x + w - 24;
		if (!it.picture.empty())
		{
			round(x + 18, ry + 7, 80, rh - 14, 6, fade(FIELD, a));
			draw(Games::file(it.picture, 80, rh - 14, 6), x + 18, ry + 7, 80, rh - 14, a);
			tx = x + 112;
		}
		if (it.marked)
		{
			round(right - 10, ry + rh / 2 - 5, 10, 10, 5, fade(BLUE, a));
			right -= 20;
		}
		if (!it.right.empty())
			right -= text(right, ry + rh / 2, it.right, 13, fade(MUTE, a), false, UNTIL) + 10;
		text(tx, ry + rh / 2, it.label, 14.5f, fade(i == mAt ? WHITE : SOFT, a), true, FROM, right - tx);
	}
	unclip();
	if (all > room + 1)
	{
		float bar = std::max(24.f, room * room / all);
		round(x + w - 6, y + top + (room - bar) * mScroll / (all - room), 3, bar, 1.5f, fade(0x596272FF, a));
	}
}

// --- starting a game ------------------------------------------------------------------------------------------------

namespace
{
	class Starting : public Page
	{
	public:
		Starting(Window* w, Game* g, const std::string& state, bool fresh) : Page(w), mGame(g), mFile(g->file), mPath(g->path()), mState(state), mFresh(fresh), mAge(0), mDone(false) {}

		void render(const Transform4x4f&) override
		{
			rect(0, 0, W(), H(), INK);
			backdrop(mGame, 1);
			rect(0, 0, W(), H(), fade(INK, .62f));
			Picture* l = Games::logo(mGame, 300, 150);
			if (l && l->tex)
				draw(l, W() / 2 - l->w / scale() / 2, H() * .43f - l->h / scale() / 2, l->w / scale(), l->h / scale());
			else if (l)
				text(W() / 2, H() * .43f, mGame->title, 30, WHITE, true, MIDDLE, W() - 80);
			float k = std::min(1.f, mAge / 650.f);
			round(W() / 2 - 60, H() * .7f, 120, 3, 1.5f, 0x464C56FF);
			round(W() / 2 - 60, H() * .7f, std::max(3.f, 120 * k), 3, 1.5f, WHITE);
			mSeen = true;
		}

		void update(int ms) override
		{
			moving();
			if (mDone)
				return;
			mAge += std::min(ms, 50);
			if (mAge < 700 || !mSeen)
				return;
			mDone = true;
			std::string entry, kept;
			std::string arg;
			struct stat lent;
			memset(&lent, 0, sizeof lent);
			if (!mState.empty())
			{
				// RetroArch starts from a copy of the saved place, so the saves themselves stay as they are
				std::string base = mState.substr(0, mState.rfind(".state") + 6);
				if (Games::savesByItself(mGame))
				{
					// "-e" would also turn off the state it makes at the end, so the place goes where it looks by itself
					if (mState != base + ".auto")
					{
						kept = base + ".auto";
						if (rename(kept.c_str(), (kept + ".wait").c_str())) {}
						if (!Utils::FileSystem::copyFile(mState, kept)) { if (rename((kept + ".wait").c_str(), kept.c_str())) {} kept.clear(); }
						else stat(kept.c_str(), &lent);
					}
				}
				else
				{
					entry = base + "99.entry";
					if (Utils::FileSystem::copyFile(mState, entry))
						arg = "-e 99 ";
					else
						entry.clear();
				}
				keepBattery();
			}
			else if (mFresh)
				for (auto& s : Games::saves(mGame))
					if (s.slot < 0) // would be loaded by itself
					{
						kept = s.file;
						if (rename(kept.c_str(), (kept + ".wait").c_str())) kept.clear();
					}
			Window* w = mWindow;
			FileData::sStartWith = arg;
			Games::rememberOwn(mGame);
			mFile->launchGame(w);
			Games::rememberOwn(mGame);
			FileData::sStartWith.clear();
			if (!entry.empty()) unlink(entry.c_str());
			if (!kept.empty())
			{
				struct stat st;
				if (lent.st_size && !stat(kept.c_str(), &st) && st.st_mtime == lent.st_mtime && st.st_size == lent.st_size)
					unlink(kept.c_str()); // closed without a new one: only our copy
				if (access(kept.c_str(), F_OK)) { if (rename((kept + ".wait").c_str(), kept.c_str())) {} }
				else unlink((kept + ".wait").c_str()); // a newer one was made
			}
			Games::played(mGame);
			close();
			if (HomeView::get())
				HomeView::get()->refresh();
		}

	protected:
		void press(Key) override {}
		void start() override {}
		void select() override {}

	private:
		// going on from a saved place also takes the game's own save back to that moment: keep the last one
		void keepBattery()
		{
			std::string stem = Games::saveFolder(mGame, "savefile") + "/" + Utils::FileSystem::getStem(mPath);
			for (const char* e : { ".srm", ".sav" })
				if (Utils::FileSystem::exists(stem + e))
				{
					std::string d = Conf::folder() + "/before";
					Utils::FileSystem::createDirectory(Conf::folder());
					Utils::FileSystem::createDirectory(d);
					Utils::FileSystem::copyFile(stem + e, d + "/" + mGame->console->id + "-" + Utils::FileSystem::getStem(mPath) + e);
				}
		}

		Game* mGame;
		FileData* mFile;
		std::string mPath, mState;
		bool mFresh;
		int mAge;
		bool mDone, mSeen = false;
	};
}

void HomeView::play(Window* w, Game* g, const Games::Save* save, bool fresh)
{
	if (dynamic_cast<Starting*>(w->peekGui()))
		return;
	// Continue, but the game was also saved in the game itself after that: going back would lose it, so ask
	long long own = save && save->slot != Games::Save::CHOSEN ? Games::savedLater(g, save->time) : 0;
	if (own)
	{
		std::string path = g->path();
		Games::Save s = *save;
		s.slot = Games::Save::CHOSEN;
		std::vector<Sheet::Item> i;
		i.push_back(Sheet::Item("The game's own save", [w, path] { if (Game* g = Games::find(path)) play(w, g, nullptr, true); }, Games::ago(own)));
		i.push_back(Sheet::Item("The save state", [w, path, s] { if (Game* g = Games::find(path)) play(w, g, &s); }, Games::ago(s.time)));
		w->pushGui(new Sheet(w, "Where do you want to go on?", i));
		return;
	}
	w->pushGui(new Starting(w, g, save ? save->file : "", fresh));
}

const Games::Save* HomeView::place(const std::vector<Games::Save>& all, const Game* g)
{
	if (all.empty() || !Conf::on("continue", true))
		return nullptr;
	return Games::retroarch(g) ? &all.front() : nullptr;
}

std::string HomeView::line(const Game* g)
{
	std::string s = g->console->name, p = Games::ago(g->played);
	if (!p.empty())
	{
		if (isupper((unsigned char)p[0]) && (p == "Today" || p == "Yesterday")) p[0] = (char)tolower(p[0]);
		else p = "on " + p;
		s += DOT + ("Played " + p);
	}
	return s;
}

// --- a random game --------------------------------------------------------------------------------------------------

static void surpriseFrom(Window* w, Games::List l, Game* notThis = nullptr)
{
	if (l.size() > 1)
		l.erase(std::remove(l.begin(), l.end(), notThis), l.end());
	if (l.empty())
	{
		Page::say("No game fits that");
		return;
	}
	Game* g = l[(size_t)rand() % l.size()];
	std::vector<std::string> paths;
	for (auto x : l) paths.push_back(x->path());
	w->pushGui(new GamePage(w, g, [w, paths, g] {
		Games::List again;
		for (auto& p : paths)
			if (Game* x = Games::find(p)) again.push_back(x);
		surpriseFrom(w, again);
	}));
}

void HomeView::surprise(Window* w, Games::Console* only)
{
	std::vector<Sheet::Item> i;
	const Games::List& from = only ? only->games : Games::all();
	auto pick = [&](const std::string& n, const std::function<bool(const Game*)>& f) {
		Games::List l;
		for (auto g : from) if (f(g)) l.push_back(g);
		if (!l.empty())
			i.push_back(Sheet::Item(n, [w, l] { surpriseFrom(w, l); }, std::to_string(l.size())));
	};
	pick("Any game", [](const Game*) { return true; });
	pick("Never played", [](const Game* g) { return g->played.empty(); });
	pick("Played before", [](const Game* g) { return !g->played.empty(); });
	pick("A favourite", [](const Game* g) { return g->favourite; });
	if (!only)
		i.push_back(Sheet::Item("From one console", [w] {
			std::vector<Sheet::Item> c;
			for (auto x : Games::consoles())
				c.push_back(Sheet::Item(x->name, [w, x] { surpriseFrom(w, x->games); }, std::to_string(x->games.size())));
			w->pushGui(new Sheet(w, "From which console?", c));
		}));
	w->pushGui(new Sheet(w, "Surprise me", i));
}

// --- the page of a game ---------------------------------------------------------------------------------------------

GamePage::GamePage(Window* w, Game* g, const std::function<void()>& another) : Page(w), mGame(g), mPath(g->path()), mAnother(another), mRow(0), mAt(0), mSave(0), mAge(0), mScroll(0), mVideoShown(0), mContinue(false), mCovered(false), mVersion(Games::version())
{
	look();
}

GamePage::~GamePage() { video(false); }

void GamePage::look()
{
	mSaves = Games::saves(mGame);
	if (mSaves.size() > 12)
		mSaves.resize(12);
	mSave = std::max(0, std::min(mSave, (int)mSaves.size() - 1));
	mAbout = wrap(Games::about(mGame), 13, W() - 44, 40);
	mVideoFile = Conf::on("video", true) ? Games::video(mGame) : "";
	const Games::Save* p = HomeView::place(mSaves, mGame);
	mContinue = p != nullptr;
	Window* w = mWindow;
	Game* g = mGame;
	Games::Save at = p ? *p : Games::Save();
	mButtons.clear();
	if (mContinue)
	{
		mButtons.push_back({ "Continue", 1, [w, g, at] { HomeView::play(w, g, &at); } });
		mButtons.push_back({ "Start over", 0, [w, g] { HomeView::play(w, g, nullptr, true); } });
	}
	else
		mButtons.push_back({ "Play", 1, [w, g] { HomeView::play(w, g, nullptr, true); } });
	mButtons.push_back({ "", 2, [this] {
		Games::set(mGame, "favorite", !mGame->favourite);
		if (HomeView::get()) HomeView::get()->refresh();
	} });
	mButtons.push_back({ "", 3, [this] { more(); } });
	mAt = std::min(mAt, (int)mButtons.size() - 1);
}

void GamePage::video(bool on)
{
	if (!on)
	{
		if (mVideo) mVideo->onHide();
		mVideo.reset();
		mVideoShown = 0;
		return;
	}
	if (mVideo || mVideoFile.empty())
		return;
	mVideo.reset(new VideoVlcComponent(mWindow));
	mVideo->setStartDelay(0);
	mVideo->setOrigin(.5f, .5f);
	mVideo->setPosition(W() * scale() / 2, 146 * scale());
	mVideo->setMinSize(W() * scale(), 292 * scale());
	mVideo->topWindow(true); // it takes a page over another one for a covered one
	mVideo->setVideo(mVideoFile);
	mVideo->onShow();
}

void GamePage::onHide()
{
	video(false);
	mAge = 0;
	Page::onHide();
}

void GamePage::topWindow(bool top)
{
	Page::topWindow(top);
	mCovered = !top;
	mAge = 0;
	if (!top)
		video(false);
}

void GamePage::update(int ms)
{
	if (mVersion != Games::version()) // the lists were read again
	{
		mVersion = Games::version();
		mGame = Games::find(mPath);
		if (!mGame) { close(); return; }
		look();
	}
	mAge += ms;
	if (mAge > 900 && !mCovered)
		video(true);
	if (mVideo)
	{
		mVideo->update(ms);
		if (mVideo->isPlaying())
		{
			moving();
			mVideoShown = std::min(1.f, mVideoShown + ms / 500.f);
		}
	}
	float to = mRow < 2 ? 0 : 130 + (mRow - 2) * 17.f;
	mScroll = glide(mScroll, to, ms);
	Page::update(ms);
}

void GamePage::press(Key k)
{
	Game* g = mGame;
	Window* w = mWindow;
	int aboutLines = std::max(0, (int)mAbout.size() - 9);
	int last = mAbout.empty() ? (mSaves.empty() ? 0 : 1) : 2 + aboutLines;
	switch (k)
	{
	case UP:
		if (mRow > 0) mRow--;
		if (mRow == 1 && mSaves.empty()) mRow = 0;
		break;
	case DOWN:
		if (mRow < last) mRow++;
		if (mRow == 1 && mSaves.empty()) mRow = last >= 2 ? 2 : 0;
		if (mRow == 2 && mSaves.empty() && (int)mAbout.size() <= 7) mRow = 0; // all of it is on the screen already
		break;
	case LEFT:
		if (mRow == 0) mAt = std::max(0, mAt - 1);
		if (mRow == 1) mSave = std::max(0, mSave - 1);
		break;
	case RIGHT:
		if (mRow == 0) mAt = std::min((int)mButtons.size() - 1, mAt + 1);
		if (mRow == 1) mSave = std::min((int)mSaves.size() - 1, mSave + 1);
		break;
	case OK:
		if (mRow == 1 && !mSaves.empty())
		{
			Games::Save s = mSaves[mSave];
			s.slot = Games::Save::CHOSEN;
			HomeView::play(w, g, &s);
		}
		else if (mRow == 0)
		{
			auto f = mButtons[mAt].act;
			f();
		}
		break;
	case Y: more(); break;
	case X:
		if (mAnother)
		{
			auto f = mAnother;
			close();
			f();
		}
		break;
	case BACK: close(); break;
	default: break;
	}
}

static const char* ordinal(int slot) { return slot < 0 ? "Saved by itself" : ""; }

void GamePage::render(const Transform4x4f& t)
{
	rect(0, 0, W(), H(), INK);
	float hero = 292, up = mScroll;
	draw(Games::shot(mGame, W(), hero), 0, -up * .4f, W(), hero, 1 - std::min(1.f, mVideoShown) * (mVideo ? 1 : 0));
	if (mVideo && mVideoShown > 0)
	{
		clip(0, 0, W(), hero);
		mVideo->setPosition(W() * scale() / 2, (hero / 2 - up * .4f) * scale());
		mVideo->render(t);
		unclip();
	}
	gradient(0, 0, W(), 60, fade(INK, .45f), fade(INK, 0));
	gradient(0, 90, W(), hero - 90, fade(INK, 0), INK);
	rect(0, hero - 1, W(), H() - hero + 1, INK);
	if (up > 1)
		rect(0, 0, W(), hero, fade(INK, std::min(.86f, up / 130)));

	Picture* l = Games::logo(mGame, 270, 92);
	if (l && l->tex)
		draw(l, 20, 104 - up + (92 - l->h / scale()) / 2, l->w / scale(), l->h / scale());
	else if (l)
	{
		auto lines = wrap(mGame->title, 28, W() - 60, 2, true);
		for (size_t i = 0; i < lines.size(); i++)
			text(24, 170 - up - (lines.size() - 1 - i) * 34.f, lines[i], 28, WHITE);
	}

	float x = 20, y = 226 - up;
	for (int i = 0; i < (int)mButtons.size(); i++)
	{
		const Button& b = mButtons[i];
		bool on = mRow == 0 && i == mAt;
		float w = b.label.empty() ? 44 : width(b.label, 17) + (b.icon == 1 ? 68 : 44);
		if (b.icon == 1 && !mContinue) w = 150;
		if (on)
			shadow(x, y + 3, w, 44, 22, 8, .5f);
		round(x, y, w, 44, 22, on ? WHITE : 0x343A44FF);
		Color c = on ? INK : WHITE;
		if (b.icon == 1)
		{
			float in = width(b.label, 17) + 21;
			triangle(x + (w - in) / 2, y + 22, 15, c);
			text(x + (w - in) / 2 + 21, y + 22, b.label, 17, c);
		}
		else if (b.icon == 2)
			star(x + 22, y + 22, 11, mGame->favourite ? 0xFFC83DFF : c);
		else if (b.icon == 3)
			for (int d = -1; d <= 1; d++)
				round(x + 19.5f + d * 9, y + 19.5f, 5, 5, 2.5f, c);
		else
			text(x + w / 2, y + 22, b.label, 15.5f, c, true, MIDDLE);
		x += w + 12;
	}
	std::string l2 = HomeView::line(mGame);
	if (width(l2, 13, false) > W() - x - 20 && l2.find(DOT) != std::string::npos)
		l2 = l2.substr(l2.find(DOT) + strlen(DOT));
	text(x + 4, y + 22, l2, 13, 0xC8CED6FF, false, FROM, W() - x - 20);

	y = 300 - up;
	if (!mSaves.empty())
	{
		text(20, y, "Saves", 14.5f, SOFT);
		float from = std::max(0, mSave - 2) * 205.f;
		for (int i = 0; i < (int)mSaves.size(); i++)
		{
			const Games::Save& s = mSaves[i];
			float sx = 20 + i * 205.f - from;
			if (sx > W() || sx < -200)
				continue;
			bool on = mRow == 1 && i == mSave;
			if (on)
			{
				round(sx - 4.5f, y + 13.5f, 199, 105, 10, WHITE);
				round(sx - 2, y + 16, 194, 100, 8, INK);
			}
			round(sx, y + 18, 190, 96, 6, 0x181D25FF);
			if (!s.picture.empty())
				draw(Games::file("shot:" + s.picture, 190, 96, 6), sx, y + 18, 190, 96, 1, on ? 0 : .12f);
			else
				text(sx + 95, y + 66, "No picture", 12.5f, FAINT, false, MIDDLE);
			text(sx, y + 126, s.when, 12, on ? WHITE : MUTE, false);
			if (s.slot < 0 && s.when.size() < 18)
				text(sx + 190, y + 126, ordinal(s.slot), 11, FAINT, false, UNTIL);
		}
		y += 156;
	}
	for (auto& a : mAbout)
	{
		if (y > 30 && y < H() + 10)
			text(20, y, a, 13, 0xB9C0CAFF, false);
		y += 18;
	}
	if (up > 1)
		gradient(0, 0, W(), 56, INK, fade(INK, 0));
	gradient(0, H() - 46, W(), 6, fade(INK, 0), INK);
	rect(0, H() - 40, W(), 40, INK);
	status(W() - 20);

	std::vector<std::pair<std::string, std::string>> f;
	f.push_back({ okName(), mRow == 1 ? "Go on from here" : mAt == 0 ? (mContinue ? "Continue" : "Play") : "Select" });
	if (mAnother) f.push_back({ "X", "Another one" });
	f.push_back({ backName(), "Back" });
	footer(f, !mAnother || W() > 660);
	drawMessage();
}

void GamePage::more()
{
	std::vector<Sheet::Item> i;
	Window* w = mWindow;
	i.push_back(Sheet::Item("Collections", [this] { collections(); }));
	i.push_back(Sheet::Item("Change picture", [this] { picture(); }));
	if (mGame->versions.size() > 1)
		i.push_back(Sheet::Item("Versions and discs", [this] { versions(); }, std::to_string(mGame->versions.size())));
	i.push_back(Sheet::Item(mGame->hidden ? "Show this game again" : "Hide this game", [this, w] {
		bool to = !mGame->hidden;
		Games::set(mGame, "hidden", to);
		say(to ? "Hidden. Library, Up, Show, Hidden games brings it back" : "It is back in the library");
		close();
		w->postToUiThread([](Window*) { if (HomeView::get()) HomeView::get()->reload(); });
	}));
	i.push_back(Sheet::Item("Name, emulator and details", [this, w] {
		if (ThreadedScraper::isRunning())
		{
			say("Pictures are being downloaded. Try again when that is done");
			return;
		}
		FileData* f = mGame->file;
		ScraperSearchParams p;
		p.game = f;
		p.system = f->getSystem();
		auto changed = [w] { w->postToUiThread([](Window*) { if (HomeView::get()) HomeView::get()->reload(); }); };
		w->pushGui(new GuiMetaDataEd(w, &f->getMetadata(), f->getMetadata().getMDD(), p, Utils::FileSystem::getFileName(f->getPath()), changed, [w, f, changed] {
			// "Delete" there: the game's file itself
			if (Utils::FileSystem::exists(f->getPath()))
				Utils::FileSystem::removeFile(f->getPath());
			delete f;
			changed();
		}, f));
	}));
	w->pushGui(new Sheet(w, mGame->title, i));
}

void GamePage::collections()
{
	Window* w = mWindow;
	std::string path = mPath;
	auto make = [w, path] {
		std::vector<Sheet::Item> i;
		Game* g = Games::find(path);
		if (g)
			for (auto& c : Games::collections())
			{
				bool in = Games::isIn(c, g);
				Sheet::Item t(c, [path, c, in] {
					if (Game* x = Games::find(path)) Games::put(c, x, !in);
					if (HomeView::get()) HomeView::get()->refresh();
				}, "", in);
				t.stay = true;
				i.push_back(t);
			}
		i.push_back(Sheet::Item("New collection", [w, path] {
			w->pushGui(new GuiTextEditPopupKeyboard(w, "Name of the collection", "", [path](const std::string& n) {
				std::string name = n;
				if (!Games::make(name)) { say("That name does not work"); return; }
				if (Game* x = Games::find(path)) Games::put(name, x, true);
				if (HomeView::get()) HomeView::get()->refresh();
				say("Added to " + name);
			}, false));
		}));
		return i;
	};
	Sheet* s = new Sheet(w, "Collections", make());
	s->again = make;
	w->pushGui(s);
}

void GamePage::picture()
{
	std::vector<Sheet::Item> i;
	std::string now = Conf::get("picture:" + mPath), path = mPath;
	auto pick = [path](const std::string& p) {
		if (Game* g = Games::find(path)) Games::choose(g, p);
	};
	i.push_back(Sheet::Item("Automatic", [pick] { pick(""); }, "", now.empty()));
	int at = 0;
	for (auto& c : Games::choices(mGame))
	{
		if (c.second == now) at = (int)i.size();
		std::string p = c.second;
		i.push_back(Sheet::Item(c.first, [pick, p] { pick(p); }, "", p == now, p));
	}
	if (i.size() == 1)
		i.push_back(Sheet::Item("Take a screenshot in the game to have one here", nullptr));
	mWindow->pushGui(new Sheet(mWindow, "Picture in the library", i, at));
}

void GamePage::versions()
{
	std::vector<Sheet::Item> i;
	std::string path = mPath;
	int at = 0;
	for (auto f : mGame->versions)
	{
		if (f == mGame->file) at = (int)i.size();
		i.push_back(Sheet::Item(Utils::FileSystem::getStem(f->getPath()), [this, f] {
			mGame->file = f;
			mPath = mGame->path();
			Conf::set("version:" + mGame->console->id + ":" + mGame->sort, Utils::FileSystem::getFileName(f->getPath()));
			look();
		}, "", f == mGame->file));
	}
	mWindow->pushGui(new Sheet(mWindow, "Which one starts?", i, at));
}
